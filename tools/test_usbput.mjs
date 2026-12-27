// Node 22+，运行 node --test tools/test_usbput.mjs。直接测试单文件网页里的串口协议。
import {strict as assert} from 'node:assert';
import {readFileSync} from 'node:fs';
import {test} from 'node:test';
import {runInNewContext} from 'node:vm';
import {crc32} from 'node:zlib';

const html = readFileSync(new URL('usbput_page.html', import.meta.url), 'utf8');
const source = html.match(/<script id="web-serial">([\s\S]+?)<\/script>/)[1];
const {MoxinSerial, LinkError} = runInNewContext(source + '\n({MoxinSerial, LinkError})', {
  TextEncoder, TextDecoder, performance, setTimeout, clearTimeout
});

async function connect(t, onWrite) {
  let input;
  const reply = data => input.enqueue(Buffer.from(data));
  const port = {
    readable: new ReadableStream({start(controller) { input = controller; }}),
    writable: new WritableStream({write(bytes) {
      const data = Buffer.from(bytes);
      if (!data.equals(Buffer.from('\r\n'))) onWrite(data, reply);
    }}),
    async open({baudRate}) { assert.equal(baudRate, 115200); },
    async setSignals({dataTerminalReady, requestToSend}) {
      assert.equal(dataTerminalReady, false);
      assert.equal(requestToSend, false);
    },
    getInfo: () => ({usbVendorId: 0x303a, usbProductId: 0x1001}),
    async close() {}
  };
  const serial = new MoxinSerial(port);
  t.after(async () => {
    await serial.close();
    assert.equal(port.readable.locked, false);
    assert.equal(port.writable.locked, false);
  });
  await serial.open();
  return serial;
}

test('读取容量、分段中文、缺失目录的 ERR 和 END、删除确认', async t => {
  const replies = new Map([
    ['fdf', '启动日志\r\nOK 容量 29895 MB，已用 86 MB，剩余 29808 MB\n'],
    ['fls /fonts', 'ERR 不是目录\r\nEND\r\n'],
    ['fls /books', 'D\t目录\t0\nF\t有 空格.txt\t9\nEND\r\n'],
    ['frm /books/有 空格.txt', 'OK\r\n']
  ]);
  const serial = await connect(t, (cmd, reply) => {
    for (const b of Buffer.from(replies.get(cmd.toString().trim()))) reply([b]);
  });
  const info = await serial.info();
  assert.equal(info.total, 29895);
  assert.equal(info.used, 86);
  assert.equal((await serial.list('/fonts')).length, 0);
  const [book] = await serial.list('/books');
  assert.equal(book.name, '有 空格.txt');
  assert.equal(book.size, 9);
  await serial.remove('/books', book.name);
});

test('跨 1 MiB、16 KiB 分块、末块 ACK 与 OK 合包，CRC 与 zlib 一致', async t => {
  const bytes = Buffer.alloc(1024 * 1024 + 23, '墨芯测试\n\x06');
  const crc = crc32(bytes).toString(16).padStart(8, '0');
  const file = new File([bytes], '离线 01.epub');
  let started = false, sent = 0;
  const serial = await connect(t, (data, reply) => {
    if (!started) {
      assert.equal(data.toString(), 'fput /books/离线 01.epub ' + bytes.length + ' ' + crc + '\r\n');
      started = true;
      reply('REA');
      reply('DY\r\n');
      return;
    }
    assert.deepEqual(data, bytes.subarray(sent, sent + 16384));
    sent += data.length;
    reply(sent === bytes.length ? '\x06OK ' + crc + ' 2500 ms\n' : '\x06');
  });
  const progress = [];
  await serial.upload(file, '/books', n => progress.push(n));
  assert.equal(progress.length, 65);
  assert.equal(progress.at(-1), bytes.length);
});

test('拒绝非法路径和过长命令，不把写卡失败或错误 CRC 显示成成功', async t => {
  const serial = await connect(t, (data, reply) => {
    if (data.toString().startsWith('fput ')) reply('READY\r\n');
    else if (data.toString() === 'A') reply('ERR 写卡失败\n');
    else reply('\x06OK deadbeef 100 ms\n');
  });
  const send = (name, content = 'A') => serial.upload(new File([content], name), '/books', () => {});
  await assert.rejects(send('../x.txt'), /文件名/);
  await assert.rejects(send('x\nfrm x.txt'), /文件名/);
  await assert.rejects(send('墨'.repeat(130) + '.txt'), /过长/);
  await assert.rejects(send('empty.txt', ''), /空文件/);
  await assert.rejects(send('full.txt'), /写卡失败/);
  await assert.rejects(send('crc.txt', 'B'), /CRC/);
});

test('串口没有应答时超时并能释放挂起的读取', async t => {
  const serial = await connect(t, () => {});
  await assert.rejects(serial.wait(/^OK$/, 10), LinkError);
});
