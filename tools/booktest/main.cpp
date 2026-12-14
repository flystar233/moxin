// 在内存卡和 NVS 替身上运行固件的 book.cpp / library.cpp。不会访问实际 TF 卡。
#include "reader/book.h"
#include "reader/library.h"
#include "board/storage.h"
#include "reader/epub.h"
#include <cassert>
#include <fstream>
#include <zlib.h>

bool epubInflate(const uint8_t *input, uint32_t len, uint8_t *out, uint32_t n) {
  z_stream z{};
  if (inflateInit2(&z, -15) != Z_OK) return false;
  z.next_in = const_cast<Bytef *>(input);
  z.avail_in = len;
  z.next_out = out;
  z.avail_out = n;
  int result = inflate(&z, Z_FINISH);
  inflateEnd(&z);
  return result == Z_STREAM_END && z.total_out == n;
}

static void checkCacheRecovery(Layout layout) {
  auto &files = SD_MMC.files;
  const String path = "/books/cache-test.txt";
  files[path] = "第一章 开始\n" + std::string(5000, 'a') + "\n第二章 结束\n正文";
  assert(bookOpen(path, layout) && bookPageCount() > 3 && bookChapters().size() == 2);
  const int pageCount = bookPageCount();
  String meta, pages;
  for (const auto &entry : files) {
    if (entry.first.endsWith(".bkm")) meta = entry.first;
    if (entry.first.endsWith(".pg")) pages = entry.first;
  }
  assert(meta.length() && pages.length());
  const auto original = files;
  // 头部数量字段损坏时不能按它直接分配内存。
  const uint32_t oversized = UINT32_MAX;
  memcpy(&files[pages][12], &oversized, 4);
  bookPaginate(layout, 1000);
  assert(bookPageCount() == pageCount && files == original);
  // 损坏的页表不能进入二分查找。重新排版后应写回原表。
  for (int index : {0, 1, 2}) {
    uint32_t invalid = index == 1 ? 0 : UINT32_MAX;
    memcpy(&files[pages][16 + index * 4], &invalid, 4);
    bookPaginate(layout, 1000);
    assert(bookPageCount() == pageCount && files == original);
  }
  // 目录标题指向标题池外，或同名缓存中记载的路径不对，都要重建。
  const auto titles = files[meta].find("第一章");
  const auto source = files[meta].find(path);
  assert(titles != std::string::npos && source != std::string::npos);
  files[meta][titles - 5] = char(0x7f);  // 最后一项的标题长度高字节
  assert(bookOpen(path, layout) && files == original);
  files[meta][source] = '!';
  assert(bookOpen(path, layout) && files == original);
  files[meta].resize(files[meta].size() - 1);
  assert(bookOpen(path, layout) && files == original);
  // 卡暂时不可用时不能把失败的分页当成读完，恢复后从原位置重试。
  SD_MMC.mounted = false;
  TextLine lines[25];
  assert(bookPageLines(0, lines, 25) < 0);
  assert(bookCacheClear() < 0 && files == original);
  ++layout.maxWidth;
  bookPaginate(layout, 1000);
  bookSetPage(0);  // 失败后排队的按键也不能把位置重置到首页
  assert(!bookPaginatedWith(layout) && bookPageCount() == 0 && bookReadingPosition() == 1000);
  SD_MMC.mounted = true;
  bookPaginate(layout, bookReadingPosition());
  assert(bookPaginatedWith(layout) && bookPage() == bookPageOf(1000));
  assert(bookPageLines(bookPage(), lines, 25) > 0);
  assert(bookTextAt(1, 12) && !bookSpan(1, UINT32_MAX));
  assert(bookDeleteCurrent(path) && files.empty());
  files["/.reader/notes.txt"] = "keep";
  files["/.reader/0123456789abcdef-invalid!.pg"] = "keep";
  files["/.reader/0123456789abcdef.tmp"] = "partial";
  SD_MMC.readonly = true;
  assert(bookCacheClear() < 0 && files.size() == 3);
  SD_MMC.readonly = false;
  assert(bookCacheClear() == 1 && files.size() == 2 && files.count("/.reader/notes.txt"));
  files.clear();
  files[path] = "\xef\xbb\xbf";  // 只有 BOM，不能当作一本有效的书
  assert(!bookOpen(path, layout) && !bookIsOpen() && files.size() == 1);
  files.clear();
}

int main(int argc, char **argv) {
  libraryBegin();
  Layout layout;
  layout.maxWidth = 448;
  layout.linesPerPage = 25;
  layout.adv = [](uint32_t) { return 24; };
  checkCacheRecovery(layout);
  // 同名书保留扫描顺序，最近打开的书优先，不能把进度和路径排错。
  {
    auto &files = SD_MMC.files;
    files["/books/A.txt"] = files["/A.txt"] = files["/Z.txt"] = "正文";
    assert(libraryScan() && libraryBooks().size() == 4);
    const auto &books = libraryBooks();
    assert(books[0].path == "/books/A.txt" && books[1].path == "/A.txt");
    librarySetLast("/Z.txt");
    librarySetLast("/A.txt");
    progressSave("/Z.txt", 1, 250);
    assert(libraryScan() && books[0].path == "/A.txt" && books[1].path == "/Z.txt");
    assert(books[1].permille == 250 && books[2].path == "/books/A.txt" && books[2].permille == -1);
    assert(libraryForget("/A.txt") && libraryForget("/Z.txt"));
    files.clear();
  }
  const String path = "/books/作者/测试.TXT", other = "/另一本.txt";
  auto &files = SD_MMC.files;
  files[other] = "原有正文";
  librarySetLast(other);
  progressSave(other, 3, 250);
  assert(bookOpen(other, layout));
  const auto previous = files;
  // 多字节、非 BMP、全角空格、换行和跨缓冲边界，不能拿 UTF-8 字节数当字数。
  files[path] = std::string(32767, 'a') + "中　文\t𠀀\r\n！\u00a0";
  const auto bytes = files[path].size();
  assert(bookOpen(path, layout));
  assert(bookFileSize() == bytes && bookCharacterCount() == 32771);
  assert(bookOpen(path, layout));  // 再开走磁盘缓存
  assert(bookCharacterCount() == 32771 && bookFileSize() == bytes);
  // 旧版 .bkm 末尾没有字数。保持缓存只读，不能为统计字数重做导入。
  for (auto &[file, data] : files)
    if (file.endsWith(".bkm") && !previous.count(file)) data.resize(data.size() - 4);
  SD_MMC.readonly = true;
  assert(bookOpen(path, layout) && bookCharacterCount() == 32771);
  SD_MMC.readonly = false;
  librarySetLast(path);
  librarySetChapter("第一章");
  progressSave(path, 30, 100);
  layout.maxWidth = 330;
  bookPaginate(layout, 30);
  // 书库操作不能偷偷换书。两本同名书分别放在根目录和 /books。
  {
    const auto original = files;
    const String selected = "/books/另一本.txt";
    files[selected] = "新书　正文！";
    assert(libraryScan());
    BookSelection target;
    BookDetails info;
    assert(bookSelect(selected, target));
    assert(bookDescribe(target, layout, info));
    assert(info.title == "另一本" && info.characters == 5 && info.pages == 1 && info.permille < 0);
    assert(!libraryRecentSeq(selected) && progressPermille(selected) < 0);
    assert(libraryLastPath() == path && libraryLastChapter() == "第一章");
    assert(bookPath() == path && bookReadingPosition() == 30 && bookCharacterCount() == 32771);
    // 同一本书再次查看应复用缓存。切换预览版面也不能替换在读书的分页表。
    const auto cached = files;
    const int currentPages = bookPageCount();
    SD_MMC.readonly = true;
    assert(bookDescribe(target, layout, info) && info.characters == 5 && files == cached);
    SD_MMC.readonly = false;
    Layout preview = layout;
    preview.maxWidth += 48;
    assert(bookDescribe(target, preview, info) && files.size() == cached.size() + 1);
    assert(bookPaginatedWith(layout) && bookPageCount() == currentPages && bookReadingPosition() == 30);
    // 确认期间同名文件被换掉、书单被重排、卡不可写。
    files[selected][0] = 'x';
    assert(!bookDeleteSelected(target) && files[selected][0] == 'x');
    files[selected] = "新书　正文！";
    SD_MMC.readonly = true;
    assert(!bookDeleteSelected(target) && files.count(selected));
    SD_MMC.readonly = false;
    assert(libraryScan() && bookDeleteSelected(target));
    assert(files == original && bookIsOpen() && bookPath() == path && bookReadingPosition() == 30);
    assert(libraryLastPath() == path && libraryLastChapter() == "第一章");
    assert(progressLoad(path) == 30 && progressLoad(other) == 3);
    // 损坏的书不需要先成功导入就能删，内置文章始终受保护。
    files["/books/bad.epub"] = "not a zip";
    assert(libraryScan() && bookSelect("/books/bad.epub", target));
    assert(!bookDescribe(target, layout, info) && !bookOpen(target.path, layout));
    assert(bookPath() == path && bookReadingPosition() == 30 && bookPaginatedWith(layout));
    assert(bookDeleteSelected(target));
    assert(bookSelect(BUILTIN_PATH, target) && bookDescribe(target, layout, info));
    assert(info.author == "贾谊" && !bookDeleteSelected(target));
    assert(!bookSelect("/fonts/test.efnt", target));
    assert(files == original && bookPath() == path);
  }
  auto before = files;
  // 确认过期、换卡、同名文件变更或删除失败，均不能动原书、缓存或进度。
  assert(!bookDeleteCurrent(other));
  SD_MMC.mounted = false;
  assert(!bookDeleteCurrent(path));
  SD_MMC.mounted = true;
  files[path][0] = 'b';
  assert(!bookDeleteCurrent(path) && files[path][0] == 'b');
  files[path][0] = 'a';
  SD_MMC.readonly = true;
  assert(!bookDeleteCurrent(path));
  SD_MMC.readonly = false;
  assert(files == before && bookIsOpen() && bookPath() == path);
  assert(progressLoad(path) == 30 && libraryLastChapter() == "第一章");
  assert(bookDeleteCurrent(path));
  assert(!bookIsOpen() && !bookPageCount() && files == previous);
  // 从桌面进入时没有在读对象，查看和删除同样可用。
  {
    BookSelection target;
    BookDetails info;
    const String cold = "/books/桌面.txt";
    files[cold] = std::string(4000, 'a');
    progressSave(cold, 2000, 500);
    assert(libraryScan() && bookSelect(cold, target));
    assert(bookDescribe(target, layout, info) && info.permille == 500 && info.page > 1);
    assert(!bookIsOpen() && bookDeleteSelected(target));
    assert(!bookIsOpen() && progressPermille(cold) < 0 && files == previous);
  }
  assert(!progressLoad(path) && progressPermille(path) < 0 && !libraryRecentSeq(path));
  assert(libraryLastPath() != path && !libraryLastChapter().length());
  assert(progressLoad(other) == 3 && progressPermille(other) == 250 && libraryRecentSeq(other));
  assert(libraryScan() && libraryBooks().size() == 2);
  // 将新书放回相同的路径，不能继承已删书的进度或章节。
  files[path] = "另一部作品";
  assert(bookOpen(path, layout) && bookCharacterCount() == 5 && !bookReadingPosition());
  librarySetLast(path);
  assert(progressPermille(path) < 0 && !libraryLastChapter().length());
  librarySetChapter("新书第一章");
  assert(libraryLastChapter() == "新书第一章" && bookDeleteCurrent(path));
  assert(bookOpen(BUILTIN_PATH, layout));
  assert(bookCharacterCount() > 0 && bookAuthor() == "贾谊");
  assert(!bookDeleteCurrent(BUILTIN_PATH) && bookIsOpen() && files == previous);
  assert(bookOpen(other, layout) && bookDeleteCurrent(other));
  assert(files.empty() && libraryScan() && libraryBooks().size() == 1);
  if (argc > 1) {
    std::ifstream epub(argv[1], std::ios::binary);
    assert(epub);
    files["/books/check.epub"] = std::string(std::istreambuf_iterator<char>(epub), {});
    BookSelection epubTarget;
    BookDetails epubInfo;
    assert(libraryScan() && bookSelect("/books/check.epub", epubTarget));
    assert(bookDescribe(epubTarget, layout, epubInfo) && !bookIsOpen());
    assert(bookOpen("/books/check.epub", layout));
    bookPaginate(layout, 0);
    assert(epubInfo.title == bookTitle() && epubInfo.author == bookAuthor());
    assert(epubInfo.characters == bookCharacterCount() && epubInfo.pages == bookPageCount());
    assert(!bookDeleteSelected(epubTarget));  // 查看期间换成了在读书，需要重新确认
    printf("EPUB %s / %s / %u bytes / %u characters / %zu entries\n",
           bookTitle().c_str(), bookAuthor().c_str(), bookFileSize(), bookCharacterCount(), bookChapters().size());
    assert(bookDeleteCurrent("/books/check.epub") && files.empty());
  }
  puts("Book details, guarded removal and per-book cleanup passed");
}
