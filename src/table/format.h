#pragma once

// Formato de un SSTable (archivo inmutable y ordenado):
//
//   [bloque de datos 1]
//   ...
//   [bloque de datos N]
//   [filtro de Bloom]
//   [bloque índice]       clave = última clave de cada bloque de datos,
//                         valor = BlockHandle de ese bloque
//   [pie: 40 bytes]       handle del filtro | handle del índice | número mágico
//
// Cada bloque (datos, filtro o índice) lleva un tráiler de 5 bytes:
//   tipo de compresión (1 byte, hoy siempre 0) | CRC32C enmascarado (4 bytes)
//
// Dentro de un bloque de datos cada entrada guarda su tipo (valor o lápida)
// como primer byte del valor.

#include <cstdint>
#include <string>
#include <string_view>

#include "stratakv/status.h"
#include "util/file.h"

namespace stratakv {

struct BlockHandle {
  std::uint64_t offset = 0;
  std::uint64_t size = 0;  // sin contar el tráiler

  void EncodeTo(std::string* dst) const;
  [[nodiscard]] bool DecodeFrom(std::string_view* input);
};

inline constexpr std::size_t kBlockTrailerSize = 5;
inline constexpr std::size_t kFooterSize = 40;
inline constexpr std::uint64_t kTableMagic = 0x53545241544b5631ULL;  // "STRATKV1"

struct Footer {
  BlockHandle filter;
  BlockHandle index;

  void EncodeTo(std::string* dst) const;
  [[nodiscard]] Status DecodeFrom(std::string_view input);
};

// Lee un bloque y valida su tráiler. contents queda con los bytes del bloque.
[[nodiscard]] Status ReadBlock(const RandomAccessFile& file, const BlockHandle& handle,
                               bool verify_checksum, std::string* contents);

}  // namespace stratakv
