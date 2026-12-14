#pragma once
#include <stdint.h>

inline bool unicodeScalar(uint32_t cp) {
  return cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF);
}

// 非法首字节与 ASCII 都只消耗一个字节。
inline uint32_t utf8Length(uint8_t lead) {
  if (lead < 0xC2 || lead > 0xF4) return 1;
  return lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
}

// 解码一个字符，i 前进；非法字节返回 '?' 并前进 1
inline uint32_t utf8Next(const char *s, uint32_t n, uint32_t &i) {
  if (i >= n) return '?';
  const uint8_t c = s[i++];
  if (c < 0x80) return c;
  // 中文正文以三字节为主，展开续字节校验。校验通过后才跳过续字节。
  if ((c >> 4) == 14 && n - i >= 2) {
    const uint8_t b = s[i], d = s[i + 1];
    if ((b & 0xC0) != 0x80 || (d & 0xC0) != 0x80) return '?';
    if ((c == 0xE0 && b < 0xA0) || (c == 0xED && b >= 0xA0)) return '?';
    i += 2;
    return ((c & 15) << 12) | ((b & 63) << 6) | (d & 63);
  }
  const uint32_t extra = utf8Length(c) - 1;
  if (!extra || n - i < extra) return '?';
  uint32_t cp = c & (extra == 1 ? 31 : 7);
  for (uint32_t k = 0; k < extra; k++) {
    uint8_t b = s[i + k];
    if ((b & 0xC0) != 0x80) return '?';
    cp = (cp << 6) | (b & 0x3F);
  }
  if (extra == 3 && (cp < 0x10000 || cp > 0x10FFFF)) return '?';
  i += extra;
  return cp;
}

// 编码一个字符，返回字节数（1～4）
inline int utf8Encode(uint32_t cp, char *o) {
  if (!unicodeScalar(cp)) cp = '?';
  if (cp < 0x80) { o[0] = cp; return 1; }
  if (cp < 0x800) { o[0] = 0xC0 | (cp >> 6); o[1] = 0x80 | (cp & 0x3F); return 2; }
  if (cp < 0x10000) {
    o[0] = 0xE0 | (cp >> 12); o[1] = 0x80 | ((cp >> 6) & 0x3F); o[2] = 0x80 | (cp & 0x3F);
    return 3;
  }
  o[0] = 0xF0 | (cp >> 18); o[1] = 0x80 | ((cp >> 12) & 0x3F); o[2] = 0x80 | ((cp >> 6) & 0x3F);
  o[3] = 0x80 | (cp & 0x3F);
  return 4;
}

// 空白：半角空格、制表、全角空格、不换行空格
inline bool isSpaceCp(uint32_t cp) { return cp == ' ' || cp == '\t' || cp == 0x3000 || cp == 0xA0; }
