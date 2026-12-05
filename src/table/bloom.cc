#include "table/bloom.h"

#include <algorithm>
#include <cstdint>

#include "util/hash.h"

namespace stratakv {
namespace {

constexpr std::uint64_t kSeed = 0x5eed5eedULL;

std::uint64_t Rotate(std::uint64_t h) { return (h >> 33) | (h << 31); }

}  // namespace

BloomFilterBuilder::BloomFilterBuilder(int bits_per_key) : bits_per_key_(bits_per_key) {
  // k óptimo = bits_por_clave · ln 2.
  k_ = static_cast<int>(bits_per_key * 0.69);
  k_ = std::clamp(k_, 1, 30);
}

void BloomFilterBuilder::AddKey(std::string_view key) { hashes_.push_back(Hash64(key, kSeed)); }

std::string BloomFilterBuilder::Finish() {
  // Con pocas claves el filtro sería tan chico que daría muchos falsos
  // positivos; se fija un mínimo de 64 bits.
  std::size_t bits = hashes_.size() * static_cast<std::size_t>(bits_per_key_);
  bits = std::max<std::size_t>(bits, 64);
  const std::size_t bytes = (bits + 7) / 8;
  bits = bytes * 8;

  std::string out(bytes, '\0');
  for (std::uint64_t h : hashes_) {
    const std::uint64_t delta = Rotate(h);
    for (int j = 0; j < k_; ++j) {
      const std::size_t pos = h % bits;
      out[pos / 8] = static_cast<char>(out[pos / 8] | (1 << (pos % 8)));
      h += delta;
    }
  }
  out.push_back(static_cast<char>(k_));
  hashes_.clear();
  return out;
}

bool BloomMayContain(std::string_view filter, std::string_view key) {
  if (filter.size() < 2) return true;
  const int k = static_cast<unsigned char>(filter.back());
  if (k < 1 || k > 30) return true;  // formato futuro o dañado: no arriesgar
  const std::size_t bits = (filter.size() - 1) * 8;

  std::uint64_t h = Hash64(key, kSeed);
  const std::uint64_t delta = Rotate(h);
  for (int j = 0; j < k; ++j) {
    const std::size_t pos = h % bits;
    if ((static_cast<unsigned char>(filter[pos / 8]) & (1 << (pos % 8))) == 0) return false;
    h += delta;
  }
  return true;
}

}  // namespace stratakv
