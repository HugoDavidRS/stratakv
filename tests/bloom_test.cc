#include "table/bloom.h"

#include <gtest/gtest.h>

#include "test_util.h"

namespace stratakv {
namespace {

TEST(Bloom, FiltroVacioNoEncuentraNada) {
  BloomFilterBuilder b(10);
  const std::string f = b.Finish();
  EXPECT_FALSE(BloomMayContain(f, "hola"));
  EXPECT_FALSE(BloomMayContain(f, ""));
}

TEST(Bloom, NuncaDaFalsosNegativos) {
  for (const int n : {1, 10, 100, 1000, 10000}) {
    BloomFilterBuilder b(10);
    for (int i = 0; i < n; ++i) b.AddKey(test::Key(static_cast<std::uint64_t>(i)));
    const std::string f = b.Finish();
    for (int i = 0; i < n; ++i) {
      ASSERT_TRUE(BloomMayContain(f, test::Key(static_cast<std::uint64_t>(i)))) << n << " claves";
    }
  }
}

TEST(Bloom, TasaDeFalsosPositivosCercaDeUnoPorCiento) {
  constexpr int kKeys = 20000;
  BloomFilterBuilder b(10);
  for (int i = 0; i < kKeys; ++i) b.AddKey(test::Key(static_cast<std::uint64_t>(i)));
  const std::string f = b.Finish();
  EXPECT_LE(f.size(), kKeys * 10 / 8 + 16) << "el tamaño debe ser ~10 bits por clave";

  int false_positives = 0;
  constexpr int kProbes = 100000;
  for (int i = 0; i < kProbes; ++i) {
    if (BloomMayContain(f, test::Key(static_cast<std::uint64_t>(1'000'000 + i)))) ++false_positives;
  }
  const double rate = static_cast<double>(false_positives) / kProbes;
  EXPECT_LT(rate, 0.02) << "tasa de falsos positivos: " << rate;
}

TEST(Bloom, FiltroDanadoRespondeQuizaPorSeguridad) {
  EXPECT_TRUE(BloomMayContain("", "x"));
  EXPECT_TRUE(BloomMayContain(std::string("\x00\x00\x00\x00\xff", 5), "x"));
}

}  // namespace
}  // namespace stratakv
