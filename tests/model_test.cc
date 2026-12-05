// Prueba con modelo: aplica la misma secuencia aleatoria de operaciones a la
// base y a un std::map, con reaperturas en medio, y compara todo al final de
// cada fase. Encuentra errores de combinación (lápidas, niveles, recuperación)
// que las pruebas puntuales no cubren.

#include <gtest/gtest.h>

#include <map>
#include <random>

#include "db_fixture.h"

namespace stratakv {
namespace {

class ModelTest : public test::DbFixture, public ::testing::WithParamInterface<std::uint64_t> {};

TEST_P(ModelTest, SecuenciaAleatoriaContraStdMap) {
  std::mt19937_64 rng(GetParam());
  std::map<std::string, std::string> model;
  Open();

  auto verify = [&] {
    // Lecturas puntuales.
    for (int i = 0; i < 300; ++i) {
      const std::string k = test::Key(rng() % 3000);
      const auto m = model.find(k);
      ASSERT_EQ(Get(k), m == model.end() ? "NOT_FOUND" : m->second) << k;
    }
    // Recorrido completo.
    auto it = db_->NewIterator({});
    it->SeekToFirst();
    for (const auto& [k, v] : model) {
      ASSERT_TRUE(it->Valid()) << "falta " << k;
      ASSERT_EQ(it->key(), k);
      ASSERT_EQ(it->value(), v);
      it->Next();
    }
    ASSERT_FALSE(it->Valid()) << "sobra " << it->key();
    // Búsquedas.
    for (int i = 0; i < 50; ++i) {
      const std::string target = test::Key(rng() % 3000);
      it->Seek(target);
      const auto m = model.lower_bound(target);
      if (m == model.end()) {
        ASSERT_FALSE(it->Valid());
      } else {
        ASSERT_TRUE(it->Valid());
        ASSERT_EQ(it->key(), m->first);
      }
    }
  };

  for (int phase = 0; phase < 6; ++phase) {
    for (int op = 0; op < 8000; ++op) {
      const std::string k = test::Key(rng() % 3000);
      const auto dice = rng() % 100;
      if (dice < 60) {
        const std::string v = test::RandomString(rng, rng() % 64);
        ASSERT_TRUE(db_->Put({}, k, v).ok());
        model[k] = v;
      } else if (dice < 85) {
        ASSERT_TRUE(db_->Delete({}, k).ok());
        model.erase(k);
      } else {
        WriteBatch b;
        for (int j = 0; j < 5; ++j) {
          const std::string bk = test::Key(rng() % 3000);
          if (rng() % 2 == 0) {
            b.Put(bk, "lote");
            model[bk] = "lote";
          } else {
            b.Delete(bk);
            model.erase(bk);
          }
        }
        ASSERT_TRUE(db_->Write({}, b).ok());
      }
    }
    verify();
    if (phase % 2 == 1) {
      Open();  // cierre y reapertura a mitad del camino
      verify();
    } else {
      ASSERT_TRUE(db_->Flush().ok());
    }
  }
}

INSTANTIATE_TEST_SUITE_P(Semillas, ModelTest, ::testing::Values(1, 2, 3, 2026));

}  // namespace
}  // namespace stratakv
