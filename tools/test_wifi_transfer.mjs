// node --test tools/test_wifi_transfer.mjs。执行固件内嵌的原始脚本，不连接设备。
import {strict as assert} from 'node:assert';
import {readFileSync} from 'node:fs';
import {test} from 'node:test';
import {runInNewContext} from 'node:vm';

const cpp = readFileSync(new URL('../src/net/transfer.cpp', import.meta.url), 'utf8');
const html = cpp.match(/R"HTML\(([\s\S]*?)\)HTML"/)[1];
const script = html.match(/<script>([\s\S]*?)<\/script>/)[1];

function page() {
  const requests = [], reads = [], events = {};
  const element = () => ({
    children: [], style: {}, classList: {remove() {}},
    append(...els) { this.children.push(...els); },
    prepend(el) { this.children.unshift(el); },
    after(el) { this.message = el.textContent; }
  });
  const ids = new Map([...html.matchAll(/ id="(\w+)"/g)].map(m => [m[1], element()]));
  const get = id => ids.get(id);
  const document = {
    getElementById: get, createElement: element,
    addEventListener(name, fn) { events[name] = fn; }
  };
  class Request {
    upload = {};
    open(method, url) { this.method = method; this.url = decodeURIComponent(url); }
    send(body) { this.file = body.get('f'); requests.push(this); }
    reply(ok, msg) {
      this.status = 200;
      this.responseText = JSON.stringify({ok, msg});
      this.onload();
    }
  }
  runInNewContext(script, {
    document, FormData, XMLHttpRequest: Request, setTimeout() {},
    fetch(url) { reads.push(url); return new Promise(() => {}); }
  });
  reads.length = 0;
  return {requests, reads, get, events};
}

test('选择两本书后逐个上传，收到保存确认才显示成功并刷新书库', () => {
  const {get, requests, reads} = page();
  const input = get('fB');
  input.files = [new File(['abc'], '中文 标题.txt'), new File(['12345'], 'test.epub')];
  input.onchange({target: input});
  assert.equal(input.value, '');
  assert.equal(requests.length, 1);
  assert.equal(requests[0].method, 'POST');
  assert.equal(requests[0].url, '/upload?dir=/books&size=3');
  assert.equal(requests[0].file.name, '中文 标题.txt');
  const pct = get('upBooks').children[0].children[2];
  assert.notEqual(pct.textContent, '已保存');
  requests[0].reply(true);
  assert.equal(pct.textContent, '已保存');
  assert.equal(requests.length, 2);
  assert.equal(requests[1].url, '/upload?dir=/books&size=5');
  requests[1].reply(true);
  assert.deepEqual(reads, ['/api/list?dir=/books', '/api/info']);
});

test('设备拒绝字库时保留具体原因', () => {
  const {get, requests} = page();
  get('fF').onchange({target: {files: [new File(['x'], 'a.efnt')]}});
  assert.equal(requests[0].url, '/upload?dir=/fonts&size=1');
  requests[0].reply(false, '没有 TF 卡');
  assert.equal(get('upFonts').children[0].message, '没有 TF 卡');
});

test('在书籍区域和页面空白处拖入文件，每次只提交一份并刷新列表', () => {
  const {get, requests, events} = page();
  const event = {
    dataTransfer: {files: [new File(['test'], 'test.txt')]},
    preventDefault() {}, stopPropagation() { this.stopped = true; }
  };
  get('dropBooks').ondrop(event);
  if (!event.stopped) events.drop(event);
  assert.equal(requests.length, 1);
  requests[0].reply(true);
  events.drop(event);
  assert.equal(requests.length, 2);
  requests[1].reply(true);
});
