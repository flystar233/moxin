"""生成仅用于空板的 SPIFFS v1 镜像，已有设备通过 fontinstall 安装。"""
import argparse
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

SIZE = 0x360000
NAME = "wenkai28-v1.efnt"


def verify_image(image, data):
    """按 Arduino SPIFFS 的 4096/256 布局读回文件，避开 Windows mkspiffs -u 的大文件栈溢出。"""
    if len(image) != SIZE:
        raise ValueError("SPIFFS 分区尺寸不符")
    # 每块 16 页，首页为对象查找表。只跟随有效索引，跳过垃圾回收留下的旧页。
    indices = {}
    for page in range(SIZE // 256):
        slot = page % 16
        if not slot:
            continue
        obj, = struct.unpack_from("<H", image, (page // 16) * 4096 + 2 * (slot - 1))
        if obj in (0, 0xffff) or not obj & 0x8000:
            continue
        pos = page * 256
        ref, seq, flags = struct.unpack_from("<HHB", image, pos)
        if ref != obj or flags != 0xf8 or seq in indices:
            raise ValueError("SPIFFS 索引页异常")
        indices[seq] = image[pos:pos+256]
    head = indices.get(0, b"")
    if (len(head) != 256 or head[13:45].split(b"\0", 1)[0] != ("/" + NAME).encode()
            or struct.unpack_from("<I", head, 8)[0] != len(data)):
        raise ValueError("SPIFFS 文件头不符")
    obj = struct.unpack_from("<H", head)[0] & 0x7fff
    # 首页还包含长度、文件名和 4 字节元数据。后续索引页仅有 8 字节页头。
    for seq, off in enumerate(range(0, len(data), 251)):
        group, entry = (0, 49 + seq * 2) if seq < 103 else (1 + (seq - 103) // 124, 8 + (seq - 103) % 124 * 2)
        if group not in indices:
            raise ValueError("SPIFFS 索引不完整")
        page, = struct.unpack_from("<H", indices[group], entry)
        pos = page * 256
        chunk = data[off:off+251]
        if (pos >= SIZE or struct.unpack_from("<HHB", image, pos) != (obj, seq, 0xfc)
                or image[pos+5:pos+5+len(chunk)] != chunk):
            raise ValueError(f"SPIFFS 数据页 {seq} 回读不一致")


def pack(source, output, mkspiffs):
    data = source.read_bytes()
    if len(data) < 32 or data[:6] != b"EFNT\x01\x1c":
        raise ValueError("需要 28 号 EFNT v1 字库")
    count, index, bitmap = struct.unpack_from("<III", data, 12)
    if not (32 <= index <= index + 16 * count <= bitmap <= len(data)):
        raise ValueError("字库索引越界")
    if not any(struct.unpack_from("<I", data, index + i * 16)[0] == ord("中")
               for i in range(count)):
        raise ValueError("缺少中文字形")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        src = root / "input"
        src.mkdir()
        (src / NAME).write_bytes(data)
        image = root / "font.bin"
        args = [str(mkspiffs), "-b", "4096", "-p", "256", "-s", str(SIZE)]
        subprocess.run(args + ["-c", str(src), str(image)], check=True)
        subprocess.run(args + ["-l", str(image)], check=True)
        verify_image(image.read_bytes(), data)
        shutil.copyfile(image, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("font", type=Path, help="wenkai_28.efnt")
    parser.add_argument("--mkspiffs", default="mkspiffs_espressif32_arduino")
    parser.add_argument("--out", type=Path, default=Path("dist/boardfont-v1.bin"))
    args = parser.parse_args()
    pack(args.font, args.out, args.mkspiffs)
    print(f"{args.out}  {SIZE} 字节，空板地址 0xC90000")
