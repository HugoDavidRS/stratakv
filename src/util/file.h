#pragma once

// Capa mínima de archivos sobre la API nativa (POSIX o Win32). Se usa en vez
// de iostreams porque hace falta pread (lecturas concurrentes sin mover un
// cursor compartido) y fsync real para que el WAL sea durable.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include "stratakv/status.h"

namespace stratakv {

namespace fs = std::filesystem;

// Archivo de solo escritura al final, con búfer propio.
class WritableFile {
 public:
  [[nodiscard]] static Status Create(const fs::path& path, std::unique_ptr<WritableFile>* out);

  WritableFile(const WritableFile&) = delete;
  WritableFile& operator=(const WritableFile&) = delete;
  ~WritableFile();

  [[nodiscard]] Status Append(std::string_view data);
  // Pasa el búfer al sistema operativo (sobrevive a que el proceso muera).
  [[nodiscard]] Status Flush();
  // Flush + fsync: sobrevive a un corte de luz.
  [[nodiscard]] Status Sync();
  [[nodiscard]] Status Close();

  [[nodiscard]] std::uint64_t Size() const { return size_; }

 private:
  struct Handle;
  explicit WritableFile(std::unique_ptr<Handle> handle, fs::path path);
  [[nodiscard]] Status WriteRaw(const char* data, std::size_t n);

  static constexpr std::size_t kBufferSize = 64 << 10;

  std::unique_ptr<Handle> handle_;
  fs::path path_;
  std::string buffer_;
  std::uint64_t size_ = 0;
};

// Archivo de solo lectura con lecturas posicionales. Read es seguro desde
// varios hilos a la vez.
class RandomAccessFile {
 public:
  [[nodiscard]] static Status Open(const fs::path& path, std::unique_ptr<RandomAccessFile>* out);

  RandomAccessFile(const RandomAccessFile&) = delete;
  RandomAccessFile& operator=(const RandomAccessFile&) = delete;
  ~RandomAccessFile();

  // Lee hasta n bytes desde offset en scratch. result apunta a scratch.
  [[nodiscard]] Status Read(std::uint64_t offset, std::size_t n, char* scratch,
                            std::string_view* result) const;
  [[nodiscard]] std::uint64_t Size() const { return size_; }

 private:
  struct Handle;
  RandomAccessFile(std::unique_ptr<Handle> handle, fs::path path, std::uint64_t size);

  std::unique_ptr<Handle> handle_;
  fs::path path_;
  std::uint64_t size_;
};

// Candado de proceso sobre un archivo: impide que dos procesos abran la misma
// base. Se libera al destruirse.
class FileLock {
 public:
  [[nodiscard]] static Status Acquire(const fs::path& path, std::unique_ptr<FileLock>* out);

  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;
  ~FileLock();

 private:
  struct Handle;
  explicit FileLock(std::unique_ptr<Handle> handle);
  std::unique_ptr<Handle> handle_;
};

[[nodiscard]] Status ReadFileToString(const fs::path& path, std::string* out);

// Escribe en un temporal, hace fsync y lo renombra encima del destino, de modo
// que un lector siempre ve la versión vieja completa o la nueva completa.
[[nodiscard]] Status WriteFileAtomically(const fs::path& path, std::string_view data);

// fsync del directorio para que los renombres y archivos nuevos sean
// durables. En Windows no aplica y no hace nada.
[[nodiscard]] Status SyncDir(const fs::path& dir);

}  // namespace stratakv
