#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include "stratakv/iterator.h"
#include "stratakv/options.h"
#include "stratakv/status.h"
#include "stratakv/write_batch.h"

namespace stratakv {

inline constexpr int kNumLevels = 7;

struct DbStats {
  std::uint64_t memtable_bytes = 0;
  std::array<int, kNumLevels> files_per_level{};
  std::array<std::uint64_t, kNumLevels> bytes_per_level{};

  std::uint64_t writes = 0;              // operaciones confirmadas
  std::uint64_t user_bytes_written = 0;  // claves + valores recibidos
  std::uint64_t wal_bytes_written = 0;
  std::uint64_t flushes = 0;
  std::uint64_t flush_bytes_written = 0;
  std::uint64_t compactions = 0;
  std::uint64_t trivial_moves = 0;
  std::uint64_t compaction_bytes_read = 0;
  std::uint64_t compaction_bytes_written = 0;
  std::uint64_t write_stalls = 0;
  std::uint64_t recovered_dropped_bytes = 0;  // cola dañada del WAL descartada al abrir

  std::uint64_t block_cache_hits = 0;
  std::uint64_t block_cache_misses = 0;
  std::uint64_t bloom_negatives = 0;  // lecturas de disco evitadas por el filtro

  // Bytes escritos a disco por cada byte que escribió el usuario.
  [[nodiscard]] double WriteAmplification() const;
};

// Base de datos clave-valor embebida con árbol LSM. Es segura para usarse
// desde varios hilos: las escrituras se serializan y las lecturas no se
// bloquean entre sí.
class DB {
 public:
  // Abre (o crea) la base en `dir`. Solo un proceso puede tenerla abierta.
  [[nodiscard]] static Status Open(const Options& options, const std::filesystem::path& dir,
                                   std::unique_ptr<DB>* db);

  DB() = default;
  DB(const DB&) = delete;
  DB& operator=(const DB&) = delete;
  virtual ~DB() = default;

  [[nodiscard]] virtual Status Put(const WriteOptions& options, std::string_view key,
                                   std::string_view value) = 0;
  [[nodiscard]] virtual Status Delete(const WriteOptions& options, std::string_view key) = 0;
  [[nodiscard]] virtual Status Write(const WriteOptions& options, const WriteBatch& batch) = 0;

  // Devuelve NotFound si la clave no existe o fue borrada.
  [[nodiscard]] virtual Status Get(const ReadOptions& options, std::string_view key,
                                   std::string* value) = 0;

  // El iterador ve una foto consistente de la base al momento de crearlo.
  // Debe destruirse antes que la base.
  [[nodiscard]] virtual std::unique_ptr<Iterator> NewIterator(const ReadOptions& options) = 0;

  // Vuelca la memtable a disco y espera a que terminen las compactaciones
  // pendientes.
  [[nodiscard]] virtual Status Flush() = 0;

  [[nodiscard]] virtual DbStats GetStats() = 0;
};

}  // namespace stratakv
