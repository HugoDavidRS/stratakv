#include "memtable/memtable.h"

#include <gtest/gtest.h>

#include <map>
#include <random>

#include "test_util.h"

namespace stratakv {
namespace {

TEST(MemTable, LaVersionMasNuevaGana) {
  MemTable mem;
  mem.Add(1, ValueType::kValue, "a", "uno");
  mem.Add(2, ValueType::kValue, "a", "dos");
  std::string v;
  ASSERT_EQ(mem.Get("a", kMaxSequence, &v), MemTable::LookupResult::kFound);
  EXPECT_EQ(v, "dos");
}

TEST(MemTable, LaFotoVeLaVersionDeSuMomento) {
  MemTable mem;
  mem.Add(1, ValueType::kValue, "a", "uno");
  mem.Add(5, ValueType::kValue, "a", "cinco");
  std::string v;
  ASSERT_EQ(mem.Get("a", 3, &v), MemTable::LookupResult::kFound);
  EXPECT_EQ(v, "uno");
  EXPECT_EQ(mem.Get("a", 0, &v), MemTable::LookupResult::kNotPresent);
}

TEST(MemTable, LapidaYClaveAusente) {
  MemTable mem;
  mem.Add(1, ValueType::kValue, "a", "x");
  mem.Add(2, ValueType::kDeletion, "a", "");
  std::string v;
  EXPECT_EQ(mem.Get("a", kMaxSequence, &v), MemTable::LookupResult::kDeleted);
  EXPECT_EQ(mem.Get("a", 1, &v), MemTable::LookupResult::kFound);
  EXPECT_EQ(mem.Get("b", kMaxSequence, &v), MemTable::LookupResult::kNotPresent);
  // "a" es prefijo de "aa": no debe confundirse.
  EXPECT_EQ(mem.Get("aa", kMaxSequence, &v), MemTable::LookupResult::kNotPresent);
}

TEST(MemTable, ClavesYValoresBinarios) {
  MemTable mem;
  const std::string key("\0\xff\x01", 3);
  const std::string value("\0\0valor\0", 8);
  mem.Add(1, ValueType::kValue, key, value);
  std::string v;
  ASSERT_EQ(mem.Get(key, kMaxSequence, &v), MemTable::LookupResult::kFound);
  EXPECT_EQ(v, value);
}

TEST(MemTable, IteradorUnaEntradaPorClaveYRespetaLaFoto) {
  MemTable mem;
  mem.Add(1, ValueType::kValue, "b", "b1");
  mem.Add(2, ValueType::kValue, "a", "a2");
  mem.Add(3, ValueType::kValue, "b", "b3");
  mem.Add(4, ValueType::kDeletion, "c", "");
  mem.Add(5, ValueType::kValue, "d", "d5");

  auto it = mem.NewIterator(4);
  it->SeekToFirst();
  ASSERT_TRUE(it->Valid());
  EXPECT_EQ(it->key(), "a");
  EXPECT_EQ(it->value(), "a2");
  it->Next();
  ASSERT_TRUE(it->Valid());
  EXPECT_EQ(it->key(), "b");
  EXPECT_EQ(it->value(), "b3");
  it->Next();
  ASSERT_TRUE(it->Valid());
  EXPECT_EQ(it->key(), "c");
  EXPECT_EQ(it->type(), ValueType::kDeletion);
  it->Next();
  EXPECT_FALSE(it->Valid()) << "d se escribió después de la foto";

  auto old = mem.NewIterator(1);
  old->Seek("b");
  ASSERT_TRUE(old->Valid());
  EXPECT_EQ(old->value(), "b1");
}

TEST(MemTable, IteradorContraModelo) {
  MemTable mem;
  std::map<std::string, std::string> model;
  std::mt19937_64 rng(7);
  for (SequenceNumber seq = 1; seq <= 3000; ++seq) {
    const std::string k = test::Key(rng() % 500);
    const std::string v = test::RandomString(rng, 1 + rng() % 20);
    mem.Add(seq, ValueType::kValue, k, v);
    model[k] = v;
  }
  auto it = mem.NewIterator(kMaxSequence);
  it->SeekToFirst();
  for (const auto& [k, v] : model) {
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), k);
    EXPECT_EQ(it->value(), v);
    it->Next();
  }
  EXPECT_FALSE(it->Valid());
  EXPECT_GT(mem.ApproximateMemoryUsage(), 3000u * 20);
}

}  // namespace
}  // namespace stratakv
