#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <random>

#include "db/table_cache.h"
#include "db_fixture.h"

namespace stratakv {
namespace {

namespace fs = std::filesystem;

class RecoveryTest : public test::DbFixture {
 protected:
  // Copia el directorio mientras la base sigue abierta: equivale a lo que
  // quedaría en disco si el proceso muriera en este instante (los datos ya
  // se entregaron al sistema operativo con write()).
  fs::path Crash() {
    const fs::path copy = dir_.path() / "tras-el-fallo";
    fs::create_directories(copy);
    for (const auto& e : fs::directory_iterator(dir_.path())) {
      if (e.is_regular_file() && e.path().filename() != "LOCK") {
        fs::copy_file(e.path(), copy / e.path().filename());
      }
    }
    return copy;
  }

  void OpenAt(const fs::path& dir) {
    db_.reset();
    const Status s = DB::Open(options_, dir, &db_);
    ASSERT_TRUE(s.ok()) << s.ToString();
  }

  static std::vector<fs::path> Files(const fs::path& dir, const std::string& ext) {
    std::vector<fs::path> out;
    for (const auto& e : fs::directory_iterator(dir)) {
      if (e.path().extension() == ext) out.push_back(e.path());
    }
    std::sort(out.begin(), out.end());
    return out;
  }
};

TEST_F(RecoveryTest, ReabrirConservaTodo) {
  options_.memtable_bytes = 4 << 20;  // que nada se vuelque solo
  Open();
  ASSERT_TRUE(db_->Put({}, "a", "1").ok());
  ASSERT_TRUE(db_->Put({}, "b", "2").ok());
  ASSERT_TRUE(db_->Delete({}, "a").ok());
  Open();  // cierra y reabre: los datos vienen del WAL
  EXPECT_EQ(Get("a"), "NOT_FOUND");
  EXPECT_EQ(Get("b"), "2");
  ASSERT_TRUE(db_->Put({}, "c", "3").ok());
  Open();
  EXPECT_EQ(Scan(), "b=2 c=3 ");
}

TEST_F(RecoveryTest, SobreviveAUnFalloSinCierreOrdenado) {
  // Memtable grande: así, tras el Flush, no hay trabajo de fondo y la copia
  // del directorio es una foto coherente de lo que habría en disco.
  options_.memtable_bytes = 4 << 20;
  Open();
  for (int i = 0; i < 1000; ++i) {
    ASSERT_TRUE(
        db_->Put({}, test::Key(static_cast<std::uint64_t>(i)), "v" + std::to_string(i)).ok());
  }
  ASSERT_TRUE(db_->Flush().ok());
  for (int i = 1000; i < 4000; ++i) {
    ASSERT_TRUE(
        db_->Put({}, test::Key(static_cast<std::uint64_t>(i)), "v" + std::to_string(i)).ok());
  }
  ASSERT_TRUE(db_->Delete({}, test::Key(5)).ok());
  const fs::path copy = Crash();
  OpenAt(copy);
  for (int i = 0; i < 4000; i += 7) {
    EXPECT_EQ(Get(test::Key(static_cast<std::uint64_t>(i))),
              i == 5 ? "NOT_FOUND" : "v" + std::to_string(i));
  }
  EXPECT_EQ(Get(test::Key(5)), "NOT_FOUND");
}

// Regresión: si una compactación terminaba mientras había una memtable
// inmutable sin volcar, el MANIFEST registraba solo el WAL nuevo y, al
// reabrir, se descartaba el WAL que respaldaba a la inmutable.
TEST_F(RecoveryTest, CerrarConMemtableInmutablePendienteNoPierdeDatos) {
  std::map<std::string, std::string> model;
  std::mt19937_64 rng(77);
  for (int round = 0; round < 25; ++round) {
    Open();
    for (int i = 0; i < 3000; ++i) {
      const std::string k = test::Key(rng() % 2000);
      if (rng() % 4 == 0) {
        ASSERT_TRUE(db_->Delete({}, k).ok());
        model.erase(k);
      } else {
        const std::string v = test::RandomString(rng, 30);
        ASSERT_TRUE(db_->Put({}, k, v).ok());
        model[k] = v;
      }
    }
    // Se cierra de golpe, con el trabajo de fondo a medias.
  }
  Open();
  for (int i = 0; i < 2000; ++i) {
    const std::string k = test::Key(static_cast<std::uint64_t>(i));
    const auto m = model.find(k);
    ASSERT_EQ(Get(k), m == model.end() ? "NOT_FOUND" : m->second) << k;
  }
}

TEST_F(RecoveryTest, ColaDelWalCortadaSePierdeSoloLaUltimaEscritura) {
  options_.memtable_bytes = 4 << 20;
  Open();
  ASSERT_TRUE(db_->Put({}, "uno", "1").ok());
  ASSERT_TRUE(db_->Put({}, "dos", "2").ok());
  ASSERT_TRUE(db_->Put({}, "tres", "3").ok());
  const fs::path copy = Crash();
  const auto logs = Files(copy, ".log");
  ASSERT_EQ(logs.size(), 1u);
  fs::resize_file(logs[0], fs::file_size(logs[0]) - 3);  // escritura a medias

  OpenAt(copy);
  EXPECT_EQ(Get("uno"), "1");
  EXPECT_EQ(Get("dos"), "2");
  EXPECT_EQ(Get("tres"), "NOT_FOUND");
  EXPECT_GT(db_->GetStats().recovered_dropped_bytes, 0u);
  // La base sigue funcionando y la próxima sesión no vuelve a ver la cola rota.
  ASSERT_TRUE(db_->Put({}, "tres", "3b").ok());
  OpenAt(copy);
  EXPECT_EQ(Get("tres"), "3b");
}

TEST_F(RecoveryTest, LasSecuenciasSiguenCreciendoTrasReabrir) {
  options_.memtable_bytes = 4 << 20;
  Open();
  ASSERT_TRUE(db_->Put({}, "k", "antes").ok());
  ASSERT_TRUE(db_->Flush().ok());
  Open();
  ASSERT_TRUE(db_->Put({}, "k", "despues").ok());
  EXPECT_EQ(Get("k"), "despues");
  Open();
  EXPECT_EQ(Get("k"), "despues");
}

TEST_F(RecoveryTest, BorraSSTablesHuerfanosYWalViejos) {
  Open();
  ASSERT_TRUE(db_->Put({}, "a", "1").ok());
  ASSERT_TRUE(db_->Flush().ok());
  db_.reset();
  // Una compactación que murió antes de registrar su salida deja esto:
  { std::ofstream(TableFileName(dir_.path(), 999999)) << "basura"; }
  Open();
  EXPECT_FALSE(fs::exists(TableFileName(dir_.path(), 999999)));
  EXPECT_EQ(Files(dir_.path(), ".log").size(), 1u);
  EXPECT_EQ(Get("a"), "1");
}

TEST_F(RecoveryTest, ManifestDanadoNoSeIgnora) {
  Open();
  ASSERT_TRUE(db_->Put({}, "a", "1").ok());
  ASSERT_TRUE(db_->Flush().ok());
  db_.reset();
  {
    std::fstream f(dir_.path() / "MANIFEST", std::ios::in | std::ios::out | std::ios::binary);
    f.seekp(9);
    f.put('\x7f');
  }
  std::unique_ptr<DB> db;
  EXPECT_TRUE(DB::Open(options_, dir_.path(), &db).IsCorruption());
}

TEST_F(RecoveryTest, WalGrandeSeVuelcaEnVariosArchivosAlRecuperar) {
  options_.memtable_bytes = 4 << 20;
  Open();
  for (int i = 0; i < 20000; ++i) {
    ASSERT_TRUE(db_->Put({}, test::Key(static_cast<std::uint64_t>(i)), std::string(50, 'v')).ok());
  }
  const fs::path copy = Crash();
  options_.memtable_bytes = 64 << 10;  // al recuperar, la memtable es más chica
  OpenAt(copy);
  EXPECT_GT(db_->GetStats().flushes, 1u);
  EXPECT_EQ(Get(test::Key(19999)), std::string(50, 'v'));
}

}  // namespace
}  // namespace stratakv
