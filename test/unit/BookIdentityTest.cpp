// BookIdentityTest.cpp — per-book identity for caches and bookmarks.
//
// Background: caches were keyed by the EPUB's filename stem and .pos by a hash
// of title|author|language. Two books called book.epub in different folders
// therefore shared one conversion, and duplicate editions shared one bookmark
// and one reading total. Because .pos was derived from the *cached* MRB's
// metadata, opening one book could load the other's conversion, hence the
// other's bookmark, and then write that reading time back under its own path.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "TestDisplay.h"
#include "nous/content/Book.h"
#include "nous/content/BookIndex.h"
#include "nous/content/BookKey.h"
#include "nous/display/DrawBuffer.h"

namespace fs = std::filesystem;
using namespace microreader;

// --- Key derivation ---------------------------------------------------------

TEST(BookIdentity, SameBasenameInDifferentDirectoriesGetsDistinctKeys) {
  EXPECT_NE(book_key_from_path("/books/a/book.epub"), book_key_from_path("/books/b/book.epub"));
}

TEST(BookIdentity, SameBasenameGetsDistinctCacheAndBookmarkPaths) {
  const char* data = "/data";
  EXPECT_NE(book_mrb_path("/books/a/book.epub", data), book_mrb_path("/books/b/book.epub", data));
  EXPECT_NE(book_pos_path("/books/a/book.epub", data), book_pos_path("/books/b/book.epub", data));
  EXPECT_NE(cover_bin_path("/books/a/book.epub", data), cover_bin_path("/books/b/book.epub", data));
  EXPECT_NE(cover_sleep_bin_path("/books/a/book.epub", data), cover_sleep_bin_path("/books/b/book.epub", data));
}

// Covers live beside the conversion, under the same key.
TEST(BookIdentity, CoversShareTheCacheDirectoryWithTheConversion) {
  const std::string dir = book_cache_dir("/books/a/book.epub", "/data");
  EXPECT_EQ(cover_bin_path("/books/a/book.epub", "/data"), dir + "/cover.bin");
  EXPECT_EQ(book_mrb_path("/books/a/book.epub", "/data"), dir + "/book.mrb");
}

TEST(BookIdentity, KeyIsStableAndSeparatorNormalised) {
  EXPECT_EQ(book_key_from_path("/books/a/book.epub"), book_key_from_path("/books/a/book.epub"));
  EXPECT_EQ(book_key_from_path("\\books\\a\\book.epub"), book_key_from_path("/books/a/book.epub"));
}

TEST(BookIdentity, KeyIsSixteenHexChars) {
  const std::string k = book_key_from_path("/books/a/book.epub");
  EXPECT_EQ(k.size(), 16u);
  for (char c : k)
    EXPECT_TRUE((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) << "non-hex char: " << c;
}

// Books with no metadata at all used to collide on the empty-string hash and
// share a single .pos — bookmark, reading time and open count all pooled.
TEST(BookIdentity, MetadatalessBooksNoLongerCollide) {
  EXPECT_NE(book_pos_path("/books/untitled-1.epub", "/d"), book_pos_path("/books/untitled-2.epub", "/d"));
}

// --- build_index carry-over -------------------------------------------------

class BuildIndexCarryTest : public ::testing::Test {
 protected:
  fs::path root_;
  std::string index_path_;
  TestDisplay display_;
  DrawBuffer buf_{display_};

  void SetUp() override {
    root_ = fs::temp_directory_path() / ("nous_bi_" + std::to_string(reinterpret_cast<uintptr_t>(this)));
    fs::create_directories(root_ / "one");
    fs::create_directories(root_ / "two");
    index_path_ = (root_ / "book_index.dat").string();

    // Two copies of the same EPUB: identical metadata, different paths. This
    // is precisely the case the old title+author matching could not resolve.
    const fs::path fixture = fs::path(TEST_FIXTURES_DIR) / "basic.epub";
    ASSERT_TRUE(fs::exists(fixture)) << fixture;
    fs::copy_file(fixture, root_ / "one" / "book.epub", fs::copy_options::overwrite_existing);
    fs::copy_file(fixture, root_ / "two" / "book.epub", fs::copy_options::overwrite_existing);

    BookIndex::instance().clear_entries();
  }

  void TearDown() override {
    BookIndex::instance().clear_entries();
    std::error_code ec;
    fs::remove_all(root_, ec);
  }

  const BookIndexEntry* find(const std::string& path) {
    const auto& pool = BookIndex::instance().pool();
    for (const auto& e : BookIndex::instance().entries())
      if (e.path.view(pool) == path)
        return &e;
    return nullptr;
  }
};

// The reading time of one copy must not be stamped onto the other. Under the
// old metadata-only matching, both copies share a title+author key and the
// first match won — so whichever the scan reached first handed its hours to
// the other.
TEST_F(BuildIndexCarryTest, DuplicateMetadataPreservedByExactPath) {
  const std::string p1 = (root_ / "one" / "book.epub").string();
  const std::string p2 = (root_ / "two" / "book.epub").string();

  BookIndex::instance().build_index(root_.string(), buf_);
  ASSERT_EQ(BookIndex::instance().entries().size(), 2u);

  BookIndex::instance().update_read_time(p1, 111000, index_path_);
  BookIndex::instance().update_read_time(p2, 222000, index_path_);
  BookIndex::instance().set_last_opened(p1, 9);
  BookIndex::instance().set_last_opened(p2, 4);

  BookIndex::instance().build_index(root_.string(), buf_);

  ASSERT_EQ(BookIndex::instance().entries().size(), 2u);
  const auto* a = find(p1);
  const auto* b = find(p2);
  ASSERT_NE(a, nullptr);
  ASSERT_NE(b, nullptr);
  EXPECT_EQ(a->read_time_ms, 111000u);
  EXPECT_EQ(b->read_time_ms, 222000u);
  EXPECT_EQ(a->last_open_order, 9u);
  EXPECT_EQ(b->last_open_order, 4u);
}

// Each stored value must be handed to exactly one book, never cloned.
TEST_F(BuildIndexCarryTest, StoredValueIsNotClonedAcrossBooks) {
  const std::string p1 = (root_ / "one" / "book.epub").string();
  const std::string p2 = (root_ / "two" / "book.epub").string();

  BookIndex::instance().build_index(root_.string(), buf_);
  BookIndex::instance().update_read_time(p1, 500000, index_path_);
  // p2 deliberately left at zero.

  BookIndex::instance().build_index(root_.string(), buf_);

  const auto* b = find(p2);
  ASSERT_NE(b, nullptr);
  EXPECT_EQ(b->read_time_ms, 0u) << "the other copy's time must not be copied over";
}

// --- rename ----------------------------------------------------------------

// Book state is path-keyed, so a rename orphans the old bookmark and reading
// total; the reader recounts from zero under the new key. The index must not
// keep showing the old total, or the list would briefly disagree with the
// reader. last_open_order is kept so the book stays put in a recency sort.
TEST(BookRename, RenameZeroesIndexReadTimeButKeepsOrder) {
  const fs::path dir = fs::temp_directory_path() / "nous_rename_test";
  fs::create_directories(dir);
  const std::string index_path = (dir / "book_index.dat").string();
  BookIndex::instance().clear_entries();

  ASSERT_TRUE(BookIndex::instance().add_entry("/books/old.epub", "T", "A", 7, 123000));
  ASSERT_TRUE(BookIndex::instance().save(index_path));

  ASSERT_TRUE(BookIndex::instance().rename_in_place("/books/old.epub", "/books/new.epub", index_path));

  const auto& pool = BookIndex::instance().pool();
  const BookIndexEntry* e = nullptr;
  for (const auto& x : BookIndex::instance().entries())
    if (x.path.view(pool) == "/books/new.epub") e = &x;
  ASSERT_NE(e, nullptr);
  EXPECT_EQ(e->read_time_ms, 0u) << "stale reading total must be cleared on rename";
  EXPECT_EQ(e->last_open_order, 7u) << "recency ordering is preserved";

  BookIndex::instance().clear_entries();
  std::error_code ec;
  fs::remove_all(dir, ec);
}
