#pragma once

#include <cstdint>
#include <string_view>

namespace stratakv {

// Hash de 64 bits rápido y sin dependencias (variante de FNV-1a con una
// mezcla final de splitmix64 para repartir bien los bits altos y bajos).
// Se usa en el filtro de Bloom y para repartir la caché; no es criptográfico.
inline std::uint64_t Hash64(std::string_view s, std::uint64_t seed = 0) {
  std::uint64_t h = 0xcbf29ce484222325ULL ^ seed;
  for (const char c : s) {
    h ^= static_cast<unsigned char>(c);
    h *= 0x100000001b3ULL;
  }
  h ^= h >> 30;
  h *= 0xbf58476d1ce4e5b9ULL;
  h ^= h >> 27;
  h *= 0x94d049bb133111ebULL;
  h ^= h >> 31;
  return h;
}

}  // namespace stratakv
