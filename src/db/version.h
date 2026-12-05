#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "db/format.h"
#include "db/table_cache.h"
#include "stratakv/db.h"

namespace stratakv {

struct FileMetaData {
  std::uint64_t number = 0;
  std::uint64_t size = 0;
  std::uint64_t entries = 0;
  std::string smallest;
  std::string largest;

  // Si una compactación deja el archivo obsoleto, se asigna esta acción y se
  // ejecuta cuando ya ninguna versión (ni ningún lector) lo referencia.
  std::function<void()> on_obsolete;

  FileMetaData() = default;
  FileMetaData(const FileMetaData&) = delete;
  FileMetaData& operator=(const FileMetaData&) = delete;
  ~FileMetaData() {
    if (on_obsolete) on_obsolete();
  }
};

using FilePtr = std::shared_ptr<FileMetaData>;

// Foto inmutable de qué SSTables forman la base. Cada flush o compactación
// crea una Version nueva; los lectores guardan un shared_ptr a la que vieron
// al empezar y la siguen usando aunque llegue otra.
//
// - L0: archivos que salen directo de la memtable; pueden solaparse entre sí.
//   Se ordenan del más nuevo al más viejo.
// - L1 en adelante: archivos sin solapamiento, ordenados por clave.
struct Version {
  std::array<std::vector<FilePtr>, kNumLevels> files;

  [[nodiscard]] std::uint64_t LevelBytes(int level) const;

  enum class LookupResult { kNotPresent, kFound, kDeleted };
  [[nodiscard]] Status Get(const ReadOptions& options, std::string_view key, TableCache* cache,
                           LookupResult* result, std::string* value) const;

  // Agrega un iterador por cada archivo de L0 y uno por cada nivel >= 1.
  void AddIterators(const ReadOptions& options, TableCache* cache,
                    std::vector<std::unique_ptr<InternalIterator>>* out) const;

  // Archivos del nivel cuyo rango toca [smallest, largest].
  [[nodiscard]] std::vector<FilePtr> Overlapping(int level, std::string_view smallest,
                                                 std::string_view largest) const;
};

// Iterador que recorre un nivel >= 1 abriendo cada archivo cuando hace falta.
std::unique_ptr<InternalIterator> NewLevelIterator(std::vector<FilePtr> files,
                                                   const ReadOptions& options, TableCache* cache);

// Estado persistente de la base: qué archivos hay en cada nivel y contadores.
struct Manifest {
  std::uint64_t next_file_number = 1;
  SequenceNumber last_sequence = 0;
  // Los WAL con número menor ya están volcados en SSTables.
  std::uint64_t log_number = 0;
  std::array<std::string, kNumLevels> compact_pointer;
  std::array<std::vector<FilePtr>, kNumLevels> files;

  [[nodiscard]] std::string Encode() const;
  [[nodiscard]] static Status Decode(std::string_view data, Manifest* out);
};

}  // namespace stratakv
