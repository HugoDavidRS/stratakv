#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace stratakv::crc32c {

// CRC-32C (polinomio de Castagnoli), el mismo que usan iSCSI y ext4.
// Implementación por tablas "slicing-by-4", portable y sin intrínsecos.
std::uint32_t Extend(std::uint32_t crc, const char* data, std::size_t n);

inline std::uint32_t Value(const char* data, std::size_t n) { return Extend(0, data, n); }
inline std::uint32_t Value(std::string_view s) { return Extend(0, s.data(), s.size()); }

// Guardar el CRC tal cual junto a los datos que protege es frágil: un CRC de
// datos que contienen otros CRC tiende a dar valores predecibles. Por eso se
// guarda "enmascarado", igual que hacen LevelDB y RocksDB.
inline constexpr std::uint32_t kMaskDelta = 0xa282ead8U;

inline std::uint32_t Mask(std::uint32_t crc) { return ((crc >> 15) | (crc << 17)) + kMaskDelta; }

inline std::uint32_t Unmask(std::uint32_t masked) {
  const std::uint32_t rot = masked - kMaskDelta;
  return (rot >> 17) | (rot << 15);
}

}  // namespace stratakv::crc32c
