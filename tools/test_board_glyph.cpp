// Simulate random-access SPIFFS reads, including truncated indexes and invalid offsets.
#include "text/board_glyph.h"
#include <cassert>
#include <cstdio>
#include <cstring>

int main() {
  uint8_t file[66] = {'E','F','N','T',1,28,26,4,0,0,0,0,2,0,0,0,32,0,0,0,64};
  for (int i = 0; i < 2; ++i) {
    uint8_t *e = file + 32 + i * 16;
    e[0] = i + 1; e[1] = 0x4e; e[4] = i;
    e[8] = 8; e[9] = 1; e[10] = 255; e[11] = 10; e[12] = 28;
    file[64+i] = 0x81 + i;
  }
  int reads = 0;
  bool failed = false;
  auto read = [&](uint32_t pos, uint8_t *p, uint32_t n) {
    ++reads;
    assert(pos <= sizeof(file) && n <= sizeof(file) - pos);
    if (failed) return false;
    memcpy(p, file + pos, n);
    return true;
  };
  assert(validBoardData(file, sizeof(file)));
  assert(!validBoardData(file, sizeof(file) - 1));
  file[48] = 1;
  assert(!validBoardData(file, sizeof(file)));
  file[48] = 2;
  BoardGlyphs cache{};
  Glyph glyph{};
  assert(!cache.begin(file, 31));
  assert(!cache.begin(file, 63));
  assert(cache.begin(file, sizeof(file)));
  assert(cache.size() == 28);
  file[5] = 26;
  assert(!cache.begin(file, sizeof(file)));
  file[5] = 24;
  assert(!validBoardData(file, sizeof(file)));
  assert(cache.begin(file, sizeof(file)) && cache.size() == 24);
  file[5] = 28;
  assert(cache.begin(file, sizeof(file)) && cache.size() == 28);
  assert(cache.lookup(0x4e02, glyph, read) && glyph.bits[0] == 0x82 && glyph.xo == -1 && glyph.adv == 28);
  int before = reads;
  assert(cache.lookup(0x4e02, glyph, read) && before == reads);
  assert(!cache.lookup(0x4e03, glyph, read));
  before = reads;
  assert(!cache.lookup(0x4e03, glyph, read) && before == reads);
  failed = true;
  assert(!cache.lookup(0x4e01, glyph, read));
  failed = false;
  file[36] = 255;
  assert(!cache.lookup(0x4e01, glyph, read));
  file[36] = 0;
  assert(cache.lookup(0x4e01, glyph, read) && glyph.bits[0] == 0x81);
  for (int i = 0; i < 200; ++i) assert(!cache.lookup(0x6000+i, glyph, read));
  assert(cache.lookup(0x4e02, glyph, read) && glyph.bits[0] == 0x82);
  BoardGlyphs indexed{};
  assert(indexed.begin(file, sizeof(file)) && indexed.indexBytes() == 32);
  before = reads;
  assert(indexed.lookup(0x4e01, glyph, read, file + indexed.indexOffset()));
  assert(reads == before + 1);
  GlyphCache<32> retained{};
  retained.put(0x4e01, glyph);
  auto old = glyph.bits;
  assert(retained.find(0x4e01, glyph) && glyph.bits != old && glyph.bits[0] == 0x81);
  puts("Board glyph read, cache hit, eviction, missing glyph, malformed font and I/O recovery passed.");
}
