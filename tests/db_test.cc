#include <gtest/gtest.h>

#include "db_fixture.h"

namespace stratakv {
namespace {

using DbTest = test::DbFixture;

TEST_F(DbTest, PutGetDelete) {
  Open();
  ASSERT_TRUE(db_->Put({}, "hola", "mundo").ok());
  EXPECT_EQ(Get("hola"), "mundo");
  ASSERT_TRUE(db_->Put({}, "hola", "otra vez").ok());
  EXPECT_EQ(Get("hola"), "otra vez");
  ASSERT_TRUE(db_->Delete({}, "hola").ok());
  EXPECT_EQ(Get("hola"), "NOT_FOUND");
  EXPECT_EQ(Get("nunca"), "NOT_FOUND");
}

TEST_F(DbTest, ClavesYValoresVaciosYBinarios) {
  Open();
  const std::string bin("\0\x01\xff", 3);
  ASSERT_TRUE(db_->Put({}, "", "vacía").ok());
  ASSERT_TRUE(db_->Put({}, bin, "").ok());
  EXPECT_EQ(Get(""), "vacía");
  EXPECT_EQ(Get(bin), "");
  ASSERT_TRUE(db_->Flush().ok());
  EXPECT_EQ(Get(""), "vacía");
  EXPECT_EQ(Get(bin), "");
}

TEST_F(DbTest, LoteAtomico) {
  Open();
  WriteBatch b;
  b.Put("a", "1");
  b.Put("b", "2");
  b.Delete("a");
  ASSERT_TRUE(db_->Write({}, b).ok());
  EXPECT_EQ(Get("a"), "NOT_FOUND");
  EXPECT_EQ(Get("b"), "2");
  EXPECT_TRUE(db_->Write({}, WriteBatch{}).ok());
}

TEST_F(DbTest, LecturasDespuesDeFlushVanAlDisco) {
  Open();
  for (int i = 0; i < 1000; ++i)
    ASSERT_TRUE(
        db_->Put({}, test::Key(static_cast<std::uint64_t>(i)), "v" + std::to_string(i)).ok());
  ASSERT_TRUE(db_->Flush().ok());
  const DbStats s = db_->GetStats();
  EXPECT_GE(s.flushes, 1u);
  int files = 0;
  for (const int n : s.files_per_level) files += n;
  EXPECT_GE(files, 1);
  for (int i = 0; i < 1000; i += 37)
    EXPECT_EQ(Get(test::Key(static_cast<std::uint64_t>(i))), "v" + std::to_string(i));
}

TEST_F(DbTest, LapidaEnMemtableTapaValorEnDisco) {
  Open();
  ASSERT_TRUE(db_->Put({}, "k", "viejo").ok());
  ASSERT_TRUE(db_->Flush().ok());
  ASSERT_TRUE(db_->Delete({}, "k").ok());
  EXPECT_EQ(Get("k"), "NOT_FOUND");
  EXPECT_EQ(Scan(), "");
  ASSERT_TRUE(db_->Flush().ok());
  EXPECT_EQ(Get("k"), "NOT_FOUND");
}

TEST_F(DbTest, IteradorMezclaMemoriaYDisco) {
  Open();
  ASSERT_TRUE(db_->Put({}, "b", "2").ok());
  ASSERT_TRUE(db_->Put({}, "d", "4").ok());
  ASSERT_TRUE(db_->Flush().ok());
  ASSERT_TRUE(db_->Put({}, "a", "1").ok());
  ASSERT_TRUE(db_->Put({}, "d", "cuatro").ok());
  ASSERT_TRUE(db_->Delete({}, "b").ok());
  ASSERT_TRUE(db_->Put({}, "c", "3").ok());
  EXPECT_EQ(Scan(), "a=1 c=3 d=cuatro ");

  auto it = db_->NewIterator({});
  it->Seek("b");
  ASSERT_TRUE(it->Valid());
  EXPECT_EQ(it->key(), "c");
}

TEST_F(DbTest, ElIteradorEsUnaFotoFija) {
  Open();
  ASSERT_TRUE(db_->Put({}, "a", "1").ok());
  auto it = db_->NewIterator({});
  ASSERT_TRUE(db_->Put({}, "b", "2").ok());
  ASSERT_TRUE(db_->Put({}, "a", "cambiado").ok());
  ASSERT_TRUE(db_->Flush().ok());
  it->SeekToFirst();
  ASSERT_TRUE(it->Valid());
  EXPECT_EQ(it->value(), "1");
  it->Next();
  EXPECT_FALSE(it->Valid());
}

TEST_F(DbTest, UnSegundoProcesoNoPuedeAbrirLaMismaBase) {
  Open();
  std::unique_ptr<DB> other;
  const Status s = DB::Open(options_, dir_.path(), &other);
  EXPECT_TRUE(s.IsBusy()) << s.ToString();
}

TEST_F(DbTest, OpcionesDeCreacion) {
  Options o = options_;
  o.create_if_missing = false;
  std::unique_ptr<DB> db;
  EXPECT_TRUE(DB::Open(o, dir_.path() / "no-existe", &db).IsInvalidArgument());

  Open();
  db_.reset();
  o = options_;
  o.error_if_exists = true;
  EXPECT_TRUE(DB::Open(o, dir_.path(), &db).IsInvalidArgument());
}

TEST_F(DbTest, EstadisticasDeEscritura) {
  Open();
  for (int i = 0; i < 100; ++i)
    ASSERT_TRUE(db_->Put({}, test::Key(static_cast<std::uint64_t>(i)), std::string(100, 'x')).ok());
  const DbStats s = db_->GetStats();
  EXPECT_EQ(s.writes, 100u);
  EXPECT_GT(s.user_bytes_written, 100u * 100u);
  EXPECT_GT(s.wal_bytes_written, s.user_bytes_written);
  EXPECT_GE(s.WriteAmplification(), 1.0);
}

}  // namespace
}  // namespace stratakv
