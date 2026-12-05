#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace stratakv {

// Filtro de Bloom para un SSTable completo. Responde "seguro no está" o
// "quizá está"; con 10 bits por clave la tasa de falsos positivos ronda 1 %.
//
// Usa doble hashing (Kirsch y Mitzenmacher): con un solo hash de 64 bits se
// derivan las k posiciones como h1 + i·h2, en vez de calcular k hashes.
//
// Formato: bits del filtro | 1 byte con k.
class BloomFilterBuilder {
 public:
  explicit BloomFilterBuilder(int bits_per_key);
  void AddKey(std::string_view key);
  // Devuelve el filtro serializado y vacía el constructor.
  std::string Finish();

 private:
  int bits_per_key_;
  int k_;
  std::vector<std::uint64_t> hashes_;
};

// Consulta un filtro serializado. Un filtro vacío o malformado responde
// "quizá" para no perder datos nunca.
bool BloomMayContain(std::string_view filter, std::string_view key);

}  // namespace stratakv
