#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace microreader {

// Identity for a book's on-disk state: converted MRB, covers, and bookmark.
//
// This used to be two different, colliding keys:
//
//   * caches were keyed by the EPUB's *filename stem*, so /books/a/book.epub
//     and /books/b/book.epub shared one converted file and one cover; and
//   * .pos was keyed by a 32-bit hash of title|author|language, so duplicate
//     editions — and every book with all three fields empty — shared one
//     bookmark and one set of reading statistics.
//
// The two compounded, because .pos was derived from the *cached MRB's*
// metadata: opening B could load A's conversion, therefore A's metadata,
// therefore A's bookmark and reading time — which then got written back into
// B's (path-keyed) book index entry. That is the shortest path to "the wrong
// book gained hours."
//
// One key, derived from the full path, removes both. On the upgrade from the
// old scheme, load_position_ copies the reading *position* forward from the old
// metadata/slug key once (statistics are never migrated). The cost is that
// moving or renaming an EPUB afterwards orphans its path-keyed cache and
// bookmark — both reset on next open — since the key is the path itself.

inline uint64_t fnv1a_64(const char* s) {
  uint64_t h = 1469598103934665603ull;
  for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p)
    h = (h ^ static_cast<uint64_t>(*p)) * 1099511628211ull;
  return h;
}

// 16 lowercase hex chars. Path separators are normalised so the same book
// keys identically on device and in the desktop simulator; nothing else is
// folded, since the library scan yields paths verbatim from the filesystem.
inline std::string book_key_from_path(const char* epub_path) {
  std::string norm(epub_path ? epub_path : "");
  for (char& c : norm)
    if (c == '\\')
      c = '/';
  const uint64_t h = fnv1a_64(norm.c_str());
  // Printed as two 32-bit halves on purpose: the ESP32 build can be configured
  // with newlib's nano formatter, which historically drops the "ll" length
  // modifier and would silently mangle a %016llx key.
  char hex[17];
  std::snprintf(hex, sizeof(hex), "%08lx%08lx", static_cast<unsigned long>(h >> 32),
                static_cast<unsigned long>(h & 0xFFFFFFFFull));
  return std::string(hex);
}

inline std::string book_cache_dir(const char* epub_path, const char* data_dir) {
  return std::string(data_dir) + "/cache/" + book_key_from_path(epub_path);
}

inline std::string book_mrb_path(const char* epub_path, const char* data_dir) {
  return book_cache_dir(epub_path, data_dir) + "/book.mrb";
}

inline std::string book_pos_path(const char* epub_path, const char* data_dir) {
  return std::string(data_dir) + "/data/" + book_key_from_path(epub_path) + ".pos";
}

// Whether a converted MRB exists for this book, at its path-keyed location.
// A pre-identity stem-keyed cache is deliberately ignored: it may belong to a
// same-basename neighbour, so the book simply reconverts on first open after
// the upgrade and the "already converted" indicator flips once that happens.
inline bool book_mrb_exists(const char* epub_path, const char* data_dir) {
  const std::string primary = book_mrb_path(epub_path, data_dir);
  if (FILE* f = std::fopen(primary.c_str(), "rb")) {
    std::fclose(f);
    return true;
  }
  return false;
}

}  // namespace microreader
