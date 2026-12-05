#pragma once

// Formato del registro de escritura anticipada (WAL).
//
// El archivo es una secuencia de registros:
//
//   +-------------------+---------------+------------------+
//   | CRC32C enmascarado| largo (fijo32)| datos (largo B)  |
//   +-------------------+---------------+------------------+
//
// El CRC cubre el campo de largo y los datos. Un registro a medias al final
// del archivo (el proceso murió mientras escribía) se detecta porque el largo
// apunta más allá del fin o porque el CRC no coincide, y se descarta.

#include <cstddef>

namespace stratakv::wal {

inline constexpr std::size_t kHeaderSize = 8;
// Límite de seguridad para no reservar memoria absurda con un largo corrupto.
inline constexpr std::size_t kMaxRecordSize = 256u << 20;

}  // namespace stratakv::wal
