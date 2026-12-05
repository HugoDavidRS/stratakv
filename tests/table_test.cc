#include "table/table.h"

#include <gtest/gtest.h>

#include <fstream>
#include <map>
#include <random>

#include "table/table_builder.h"
#include "test_util.h"

namespace stratakv {
namespace {

struct Entry {
  ValueType type;
  std::string value;
};

class TableTest : public ::testing::Test {
 protected:
  void BuildTable(const std::map<std::string, Entry>& data) {
    std::unique_ptr<WritableFile> file;
    ASSERT_TRUE(WritableFile::Create(path_, &file).ok());
    TableBuilder builder(options_, file.get());
    for (const auto& [k, e] : data) builder.Add(k, e.type, e.value);
    ASSERT_TRUE(builder.Finish().ok());
    ASSERT_TRUE(file->Close().ok());
    EXPECT_EQ(builder.FileSize(), std::filesystem::file_size(path_));
    EXPECT_EQ(builder.NumEntries(), data.size());
    if (!data.empty()) {
      EXPECT_EQ(builder.smallest(), data.begin()->first);
      EXPECT_EQ(builder.largest(), data.rbegin()->first);
    }
  }

  Status OpenTable(std::shared_ptr<Table>* table, BlockCache* cache = nullptr) {
    std::unique_ptr<RandomAccessFile> file;
    if (Status s = RandomAccessFile::Open(path_, &file); !s.ok()) return s;
    return Table::Open(1, std::move(file), cache, &stats_, table);
  }

  test::TempDir dir_;
  std::filesystem::path path_ = dir_.path() / "000001.sst";
  Options options_;
  TableStats stats_;
};

std::map<std::string, Entry> RandomData(int n, std::uint64_t seed) {
  std::mt19937_64 rng(seed);
  std::map<std::string, Entry> data;
  for (int i = 0; i < n; ++i) {
    const bool deleted = rng() % 10 == 0;
    data[test::Key(rng() % 1'000'000)] =
        Entry{deleted ? ValueType::kDeletion : ValueType::kValue,
              deleted ? "" : test::RandomString(rng, 1 + rng() % 200)};
  }
  return data;
}

TEST_F(TableTest, GetEncuentraValoresYLapidas) {
  const auto data = RandomData(5000, 1);
  options_.block_bytes = 1024;  // muchos bloques
  BuildTable(data);
  std::shared_ptr<Table> table;
  ASSERT_TRUE(OpenTable(&table).ok());

  for (const auto& [k, e] : data) {
    Table::LookupResult r{};
    std::string v;
    ASSERT_TRUE(table->Get(ReadOptions{}, k, &r, &v).ok());
    if (e.type == ValueType::kValue) {
      ASSERT_EQ(r, Table::LookupResult::kFound) << k;
      EXPECT_EQ(v, e.value);
    } else {
      EXPECT_EQ(r, Table::LookupResult::kDeleted) << k;
    }
  }
  Table::LookupResult r{};
  std::string v;
  ASSERT_TRUE(table->Get(ReadOptions{}, "zzz-no-existe", &r, &v).ok());
  EXPECT_EQ(r, Table::LookupResult::kNotPresent);
}

TEST_F(TableTest, ElFiltroEvitaLecturasDeClavesAusentes) {
  BuildTable(RandomData(2000, 2));
  std::shared_ptr<Table> table;
  ASSERT_TRUE(OpenTable(&table).ok());
  for (int i = 0; i < 1000; ++i) {
    Table::LookupResult r{};
    std::string v;
    ASSERT_TRUE(table->Get(ReadOptions{}, "ausente-" + std::to_string(i), &r, &v).ok());
  }
  EXPECT_GT(stats_.bloom_negatives.load(), 950u);
}

TEST_F(TableTest, IteradorRecorreYBusca) {
  const auto data = RandomData(3000, 3);
  options_.block_bytes = 512;
  BuildTable(data);
  std::shared_ptr<Table> table;
  ASSERT_TRUE(OpenTable(&table).ok());

  auto it = table->NewIterator(ReadOptions{});
  it->SeekToFirst();
  for (const auto& [k, e] : data) {
    ASSERT_TRUE(it->Valid());
    EXPECT_EQ(it->key(), k);
    EXPECT_EQ(it->type(), e.type);
    EXPECT_EQ(it->value(), e.value);
    it->Next();
  }
  EXPECT_FALSE(it->Valid());
  EXPECT_TRUE(it->status().ok());

  std::mt19937_64 rng(9);
  for (int i = 0; i < 500; ++i) {
    const std::string target = test::Key(rng() % 1'000'000);
    it->Seek(target);
    const auto expected = data.lower_bound(target);
    if (expected == data.end()) {
      EXPECT_FALSE(it->Valid());
    } else {
      ASSERT_TRUE(it->Valid());
      EXPECT_EQ(it->key(), expected->first);
    }
  }
}

TEST_F(TableTest, LaCacheSirveLecturasRepetidas) {
  BuildTable(RandomData(1000, 4));
  BlockCache cache(1 << 20);
  std::shared_ptr<Table> table;
  ASSERT_TRUE(OpenTable(&table, &cache).ok());
  auto it = table->NewIterator(ReadOptions{});
  it->SeekToFirst();
  const std::string k(it->key());
  for (int i = 0; i < 10; ++i) {
    Table::LookupResult r{};
    std::string v;
    ASSERT_TRUE(table->Get(ReadOptions{}, k, &r, &v).ok());
  }
  EXPECT_GE(cache.hits(), 9u);
}

TEST_F(TableTest, ArchivoQueNoEsSSTableSeRechaza) {
  {
    std::ofstream f(path_, std::ios::binary);
    f << std::string(100, 'x');
  }
  std::shared_ptr<Table> table;
  EXPECT_TRUE(OpenTable(&table).IsCorruption());
}

TEST_F(TableTest, BloqueDanadoSeDetectaPorCrc) {
  std::map<std::string, Entry> data;
  for (int i = 0; i < 100; ++i)
    data[test::Key(static_cast<std::uint64_t>(i))] = {ValueType::kValue, "v"};
  BuildTable(data);
  {
    std::fstream f(path_, std::ios::in | std::ios::out | std::ios::binary);
    f.seekp(20);
    f.put('#');
  }
  std::shared_ptr<Table> table;
  ASSERT_TRUE(OpenTable(&table).ok());  // índice y filtro siguen intactos
  Table::LookupResult r{};
  std::string v;
  EXPECT_TRUE(table->Get(ReadOptions{}, test::Key(0), &r, &v).IsCorruption());
  auto it = table->NewIterator(ReadOptions{});
  it->SeekToFirst();
  EXPECT_FALSE(it->Valid());
  EXPECT_TRUE(it->status().IsCorruption());
}

}  // namespace
}  // namespace stratakv
