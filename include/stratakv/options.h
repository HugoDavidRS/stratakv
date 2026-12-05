#pragma once

#include <cstddef>
#include <cstdint>

namespace stratakv {

// Ajustes de la base. Los valores por defecto sirven para una carga mixta
// pequeña o mediana; las pruebas los bajan para forzar flushes y compactaciones.
struct Options {
  // Crea el directorio si no existe.
  bool create_if_missing = true;
  // Falla si el directorio ya contiene una base.
  bool error_if_exists = false;

  // Tamaño aproximado de la memtable antes de volcarla a un SSTable de L0.
  std::size_t memtable_bytes = 4 << 20;

  // Tamaño objetivo de cada bloque de datos dentro de un SSTable.
  std::size_t block_bytes = 4 << 10;
  // Cada cuántas entradas se guarda una clave completa (punto de reinicio).
  int block_restart_interval = 16;
  // Bits por clave del filtro de Bloom (10 da ~1 % de falsos positivos).
  int bloom_bits_per_key = 10;

  // Tamaño objetivo de cada SSTable que produce una compactación.
  std::size_t target_file_bytes = 2 << 20;
  // Archivos en L0 que disparan una compactación hacia L1.
  int l0_compaction_trigger = 4;
  // Archivos en L0 a partir de los cuales las escrituras esperan.
  int l0_stop_writes_trigger = 12;
  // Bytes máximos de L1; cada nivel siguiente multiplica por level_multiplier.
  std::uint64_t l1_max_bytes = 10 << 20;
  int level_multiplier = 10;

  // Capacidad de la caché LRU de bloques (0 la desactiva).
  std::size_t block_cache_bytes = 8 << 20;
};

struct WriteOptions {
  // Si es true, la escritura hace fsync del WAL antes de confirmar.
  bool sync = false;
};

struct ReadOptions {
  // Verifica el CRC de cada bloque leído del disco.
  bool verify_checksums = true;
  // Si es false, los bloques leídos por esta operación no entran a la caché
  // (útil para recorridos largos que expulsarían bloques calientes).
  bool fill_cache = true;
};

}  // namespace stratakv
