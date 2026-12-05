#include "table/block_cache.h"

#include <gtest/gtest.h>

#include "table/block_builder.h"

namespace stratakv {
namespace {

std::shared_ptr<const Block> MakeBlock(std::size_t approx_bytes) {
  BlockBuilder b(16);
  b.Add("k", std::string(approx_bytes, 'v'));
  return std::make_shared<const Block>(std::string(b.Finish()));
}

TEST(BlockCache, AciertosYFallos) {
  BlockCache cache(1 << 20);
  EXPECT_EQ(cache.Lookup({1, 0}), nullptr);
  cache.Insert({1, 0}, MakeBlock(100));
  EXPECT_NE(cache.Lookup({1, 0}), nullptr);
  EXPECT_EQ(cache.Lookup({1, 4096}), nullptr);
  EXPECT_EQ(cache.hits(), 1u);
  EXPECT_EQ(cache.misses(), 2u);
}

TEST(BlockCache, RespetaLaCapacidadYExpulsaElMenosUsado) {
  // 16 fragmentos de 4 KB cada uno.
  BlockCache cache(16 * 4096);
  for (std::uint64_t i = 0; i < 2000; ++i) cache.Insert({i, 0}, MakeBlock(1000));
  EXPECT_LE(cache.usage(), 16u * 4096u);
  EXPECT_EQ(cache.Lookup({0, 0}), nullptr) << "el primero debió expulsarse";
  EXPECT_NE(cache.Lookup({1999, 0}), nullptr);
}

TEST(BlockCache, UnBloqueExpulsadoSigueVivoParaQuienLoUsa) {
  BlockCache cache(16 * 2048);
  cache.Insert({7, 0}, MakeBlock(1500));
  auto held = cache.Lookup({7, 0});
  ASSERT_NE(held, nullptr);
  for (std::uint64_t i = 100; i < 2000; ++i) cache.Insert({i, 0}, MakeBlock(1500));
  EXPECT_EQ(cache.Lookup({7, 0}), nullptr);
  Block::Iter it(held.get());
  it.SeekToFirst();
  ASSERT_TRUE(it.Valid());
  EXPECT_EQ(it.key(), "k");
}

TEST(BlockCache, EraseFileQuitaSoloEseArchivo) {
  BlockCache cache(1 << 20);
  cache.Insert({1, 0}, MakeBlock(10));
  cache.Insert({1, 100}, MakeBlock(10));
  cache.Insert({2, 0}, MakeBlock(10));
  cache.EraseFile(1);
  EXPECT_EQ(cache.Lookup({1, 0}), nullptr);
  EXPECT_EQ(cache.Lookup({1, 100}), nullptr);
  EXPECT_NE(cache.Lookup({2, 0}), nullptr);
}

TEST(BlockCache, BloqueMasGrandeQueLaCapacidadNoSeGuarda) {
  BlockCache cache(16 * 100);
  cache.Insert({1, 0}, MakeBlock(10000));
  EXPECT_EQ(cache.Lookup({1, 0}), nullptr);
  EXPECT_EQ(cache.usage(), 0u);
}

}  // namespace
}  // namespace stratakv
