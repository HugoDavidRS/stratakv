#include <gtest/gtest.h>

#include <map>
#include <random>

#include "db_fixture.h"

namespace stratakv {
namespace {

namespace fs = std::filesystem;

using CompactionTest = test::DbFixture;

int TotalFiles(const DbStats& s) {
  int n = 0;
  for (const int f : s.files_per_level) n += f;
  return n;
}

TEST_F(CompactionTest, L0SeCompactaHaciaNivelesProfundos) {
  Open();
  std::mt19937_64 rng(1);
  for (int i = 0; i < 40000; ++i) {
    ASSERT_TRUE(db_->Put({}, test::Key(rng() % 20000), test::RandomString(rng, 40)).ok());
  }
  ASSERT_TRUE(db_->Flush().ok());
  const DbStats s = db_->GetStats();
  EXPECT_GT(s.compactions, 0u);
  EXPECT_LT(s.files_per_level[0], options_.l0_compaction_trigger);
  int deeper = 0;
  for (int l = 1; l < kNumLevels; ++l) deeper += s.files_per_level[static_cast<std::size_t>(l)];
  EXPECT_GT(deeper, 0);
  EXPECT_GT(s.compaction_bytes_written, 0u);
  EXPECT_GT(s.WriteAmplification(), 1.0);
}

TEST_F(CompactionTest, LosNivelesUnoEnAdelanteNoSeSolapan) {
  Open();
  std::mt19937_64 rng(2);
  for (int i = 0; i < 60000; ++i) {
    ASSERT_TRUE(db_->Put({}, test::Key(rng() % 50000), test::RandomString(rng, 30)).ok());
  }
  ASSERT_TRUE(db_->Flush().ok());
  // Recorrer todo debe dar claves estrictamente crecientes.
  auto it = db_->NewIterator({});
  std::string prev;
  std::size_t count = 0;
  for (it->SeekToFirst(); it->Valid(); it->Next()) {
    if (count > 0) {
      ASSERT_LT(prev, std::string(it->key()));
    }
    prev.assign(it->key());
    ++count;
  }
  EXPECT_GT(count, 30000u);
}

TEST_F(CompactionTest, LasLapidasDesaparecenEnElUltimoNivel) {
  Open();
  for (int i = 0; i < 5000; ++i) {
    ASSERT_TRUE(db_->Put({}, test::Key(static_cast<std::uint64_t>(i)), std::string(100, 'x')).ok());
  }
  ASSERT_TRUE(db_->Flush().ok());
  for (int i = 0; i < 5000; ++i)
    ASSERT_TRUE(db_->Delete({}, test::Key(static_cast<std::uint64_t>(i))).ok());
  // Más escrituras en otro rango para empujar compactaciones.
  for (int i = 0; i < 20000; ++i) {
    ASSERT_TRUE(
        db_->Put({}, "z" + test::Key(static_cast<std::uint64_t>(i)), std::string(100, 'y')).ok());
  }
  ASSERT_TRUE(db_->Flush().ok());
  for (int i = 0; i < 5000; i += 101)
    EXPECT_EQ(Get(test::Key(static_cast<std::uint64_t>(i))), "NOT_FOUND");
  auto it = db_->NewIterator({});
  it->SeekToFirst();
  ASSERT_TRUE(it->Valid());
  EXPECT_EQ(it->key().front(), 'z') << "no debe quedar ninguna clave borrada";
}

TEST_F(CompactionTest, LosArchivosObsoletosSeBorranDelDisco) {
  Open();
  std::mt19937_64 rng(3);
  for (int i = 0; i < 40000; ++i) {
    ASSERT_TRUE(db_->Put({}, test::Key(rng() % 10000), test::RandomString(rng, 40)).ok());
  }
  ASSERT_TRUE(db_->Flush().ok());
  int on_disk = 0;
  for (const auto& e : fs::directory_iterator(dir_.path())) {
    if (e.path().extension() == ".sst") ++on_disk;
  }
  EXPECT_EQ(on_disk, TotalFiles(db_->GetStats()));
}

TEST_F(CompactionTest, UnIteradorViejoSigueLeyendoAunqueSusArchivosSeCompacten) {
  Open();
  for (int i = 0; i < 3000; ++i) {
    ASSERT_TRUE(db_->Put({}, test::Key(static_cast<std::uint64_t>(i)), "original").ok());
  }
  ASSERT_TRUE(db_->Flush().ok());
  auto it = db_->NewIterator({});
  std::mt19937_64 rng(4);
  for (int i = 0; i < 40000; ++i) {
    ASSERT_TRUE(db_->Put({}, test::Key(rng() % 3000), "nuevo").ok());
  }
  ASSERT_TRUE(db_->Flush().ok());
  int n = 0;
  for (it->SeekToFirst(); it->Valid(); it->Next()) {
    ASSERT_EQ(it->value(), "original");
    ++n;
  }
  EXPECT_EQ(n, 3000);
  EXPECT_TRUE(it->status().ok());
}

TEST_F(CompactionTest, ElContenidoSobreviveAReabrirDespuesDeCompactar) {
  Open();
  std::map<std::string, std::string> model;
  std::mt19937_64 rng(5);
  for (int i = 0; i < 30000; ++i) {
    const std::string k = test::Key(rng() % 8000);
    const std::string v = test::RandomString(rng, 20);
    ASSERT_TRUE(db_->Put({}, k, v).ok());
    model[k] = v;
  }
  ASSERT_TRUE(db_->Flush().ok());
  Open();
  auto it = db_->NewIterator({});
  it->SeekToFirst();
  for (const auto& [k, v] : model) {
    ASSERT_TRUE(it->Valid());
    ASSERT_EQ(it->key(), k);
    ASSERT_EQ(it->value(), v);
    it->Next();
  }
  EXPECT_FALSE(it->Valid());
}

}  // namespace
}  // namespace stratakv
