#include "table/block.h"

#include <gtest/gtest.h>

#include <map>

#include "table/block_builder.h"
#include "test_util.h"
#include "util/coding.h"

namespace stratakv {
namespace {

std::map<std::string, std::string> SampleData(int n) {
  std::map<std::string, std::string> m;
  for (int i = 0; i < n; ++i) {
    m[test::Key(static_cast<std::uint64_t>(i * 3))] = "valor-" + std::to_string(i);
  }
  return m;
}

Block Build(const std::map<std::string, std::string>& data, int restart_interval) {
  BlockBuilder b(restart_interval);
  for (const auto& [k, v] : data) b.Add(k, v);
  return Block(std::string(b.Finish()));
}

TEST(Block, RecorridoCompletoConDistintosReinicios) {
  const auto data = SampleData(500);
  for (const int interval : {1, 2, 16, 1000}) {
    Block block = Build(data, interval);
    ASSERT_TRUE(block.status().ok());
    Block::Iter it(&block);
    it.SeekToFirst();
    for (const auto& [k, v] : data) {
      ASSERT_TRUE(it.Valid());
      EXPECT_EQ(it.key(), k);
      EXPECT_EQ(it.value(), v);
      it.Next();
    }
    EXPECT_FALSE(it.Valid());
  }
}

TEST(Block, SeekEncuentraLaPrimeraClaveMayorOIgual) {
  const auto data = SampleData(300);
  Block block = Build(data, 16);
  Block::Iter it(&block);
  for (std::uint64_t probe = 0; probe < 1000; ++probe) {
    const std::string target = test::Key(probe);
    it.Seek(target);
    const auto expected = data.lower_bound(target);
    if (expected == data.end()) {
      EXPECT_FALSE(it.Valid());
    } else {
      ASSERT_TRUE(it.Valid());
      EXPECT_EQ(it.key(), expected->first);
    }
  }
  it.Seek("");
  ASSERT_TRUE(it.Valid());
  EXPECT_EQ(it.key(), data.begin()->first);
}

TEST(Block, LaCompresionDePrefijosAhorraEspacio) {
  const auto data = SampleData(1000);
  std::size_t raw = 0;
  for (const auto& [k, v] : data) raw += k.size() + v.size();
  BlockBuilder b(16);
  for (const auto& [k, v] : data) b.Add(k, v);
  EXPECT_LT(b.Finish().size(), raw);
}

TEST(Block, ContenidoDanadoNoRevienta) {
  EXPECT_TRUE(Block("").status().IsCorruption());
  std::string bogus;
  PutFixed32(&bogus, 1000);  // dice tener 1000 reinicios
  EXPECT_TRUE(Block(bogus).status().IsCorruption());

  const auto data = SampleData(50);
  BlockBuilder b(16);
  for (const auto& [k, v] : data) b.Add(k, v);
  std::string contents(b.Finish());
  contents[0] = static_cast<char>(0x7f);  // "compartido" imposible en la primera entrada
  Block block(contents);
  Block::Iter it(&block);
  it.SeekToFirst();
  EXPECT_FALSE(it.Valid());
  EXPECT_TRUE(it.status().IsCorruption());
}

}  // namespace
}  // namespace stratakv
