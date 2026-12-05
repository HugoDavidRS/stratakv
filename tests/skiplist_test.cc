#include "memtable/skiplist.h"

#include <gtest/gtest.h>

#include <atomic>
#include <random>
#include <set>
#include <thread>

namespace stratakv {
namespace {

struct IntCmp {
  int operator()(std::uint64_t a, std::uint64_t b) const {
    if (a < b) return -1;
    if (a > b) return 1;
    return 0;
  }
};
using IntList = SkipList<std::uint64_t, IntCmp>;

TEST(SkipList, Vacia) {
  Arena arena;
  IntList list(IntCmp{}, &arena);
  EXPECT_FALSE(list.Contains(10));
  IntList::Iterator it(&list);
  it.SeekToFirst();
  EXPECT_FALSE(it.Valid());
  it.Seek(100);
  EXPECT_FALSE(it.Valid());
}

TEST(SkipList, OrdenYBusquedaContraStdSet) {
  Arena arena;
  IntList list(IntCmp{}, &arena);
  std::set<std::uint64_t> model;
  std::mt19937_64 rng(42);
  for (int i = 0; i < 5000; ++i) {
    const std::uint64_t k = rng() % 20000;
    if (model.insert(k).second) list.Insert(k);
  }
  for (std::uint64_t k = 0; k < 20000; k += 7) EXPECT_EQ(list.Contains(k), model.contains(k));

  IntList::Iterator it(&list);
  it.SeekToFirst();
  for (const auto k : model) {
    ASSERT_TRUE(it.Valid());
    EXPECT_EQ(it.key(), k);
    it.Next();
  }
  EXPECT_FALSE(it.Valid());

  for (std::uint64_t target = 0; target < 20000; target += 101) {
    it.Seek(target);
    auto expected = model.lower_bound(target);
    if (expected == model.end()) {
      EXPECT_FALSE(it.Valid());
    } else {
      ASSERT_TRUE(it.Valid());
      EXPECT_EQ(it.key(), *expected);
    }
  }
}

// Un escritor inserta claves crecientes mientras varios lectores recorren la
// lista sin candados. Cada lector debe ver siempre una secuencia ordenada y
// sin huecos respecto de lo que ya estaba publicado.
TEST(SkipList, LectoresConcurrentesConUnEscritor) {
  Arena arena;
  IntList list(IntCmp{}, &arena);
  constexpr std::uint64_t kN = 20000;
  std::atomic<std::uint64_t> published{0};
  std::atomic<bool> failed{false};

  std::vector<std::thread> readers;
  for (int r = 0; r < 4; ++r) {
    readers.emplace_back([&] {
      while (published.load(std::memory_order_acquire) < kN && !failed) {
        const std::uint64_t seen = published.load(std::memory_order_acquire);
        IntList::Iterator it(&list);
        it.SeekToFirst();
        std::uint64_t expected = 1;
        while (it.Valid()) {
          if (it.key() != expected) {
            failed = true;
            break;
          }
          ++expected;
          it.Next();
        }
        if (expected - 1 < seen) failed = true;  // faltó algo ya publicado
      }
    });
  }
  for (std::uint64_t k = 1; k <= kN; ++k) {
    list.Insert(k);
    published.store(k, std::memory_order_release);
  }
  for (auto& t : readers) t.join();
  EXPECT_FALSE(failed);
}

}  // namespace
}  // namespace stratakv
