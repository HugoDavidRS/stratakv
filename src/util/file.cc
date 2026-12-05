#include "util/file.h"

#include <cerrno>
#include <cstring>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace stratakv {
namespace {

#ifdef _WIN32
Status WinError(const fs::path& path, const char* op) {
  const DWORD err = GetLastError();
  return Status::IOError(path.string() + ": " + op + " (" +
                         std::system_category().message(static_cast<int>(err)) + ")");
}
#else
Status PosixError(const fs::path& path, const char* op, int err) {
  return Status::IOError(path.string() + ": " + op + " (" + std::strerror(err) + ")");
}
#endif

}  // namespace

// ---------------------------------------------------------------- WritableFile

#ifdef _WIN32
struct WritableFile::Handle {
  HANDLE h = INVALID_HANDLE_VALUE;
};
#else
struct WritableFile::Handle {
  int fd = -1;
};
#endif

WritableFile::WritableFile(std::unique_ptr<Handle> handle, fs::path path)
    : handle_(std::move(handle)), path_(std::move(path)) {
  buffer_.reserve(kBufferSize);
}

Status WritableFile::Create(const fs::path& path, std::unique_ptr<WritableFile>* out) {
  auto handle = std::make_unique<Handle>();
#ifdef _WIN32
  handle->h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle->h == INVALID_HANDLE_VALUE) return WinError(path, "crear");
#else
  handle->fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (handle->fd < 0) return PosixError(path, "crear", errno);
#endif
  out->reset(new WritableFile(std::move(handle), path));
  return Status::Ok();
}

WritableFile::~WritableFile() { (void)Close(); }

Status WritableFile::Append(std::string_view data) {
  size_ += data.size();
  if (buffer_.size() + data.size() <= kBufferSize) {
    buffer_.append(data);
    return Status::Ok();
  }
  if (Status s = Flush(); !s.ok()) return s;
  if (data.size() <= kBufferSize) {
    buffer_.append(data);
    return Status::Ok();
  }
  return WriteRaw(data.data(), data.size());
}

Status WritableFile::Flush() {
  if (buffer_.empty()) return Status::Ok();
  Status s = WriteRaw(buffer_.data(), buffer_.size());
  buffer_.clear();
  return s;
}

Status WritableFile::WriteRaw(const char* data, std::size_t n) {
#ifdef _WIN32
  while (n > 0) {
    const DWORD chunk = n > (1U << 30) ? (1U << 30) : static_cast<DWORD>(n);
    DWORD written = 0;
    if (!WriteFile(handle_->h, data, chunk, &written, nullptr)) return WinError(path_, "escribir");
    data += written;
    n -= written;
  }
#else
  while (n > 0) {
    const ssize_t w = ::write(handle_->fd, data, n);
    if (w < 0) {
      if (errno == EINTR) continue;
      return PosixError(path_, "escribir", errno);
    }
    data += w;
    n -= static_cast<std::size_t>(w);
  }
#endif
  return Status::Ok();
}

Status WritableFile::Sync() {
  if (Status s = Flush(); !s.ok()) return s;
#ifdef _WIN32
  if (!FlushFileBuffers(handle_->h)) return WinError(path_, "sincronizar");
#elif defined(__APPLE__)
  // En macOS fsync no vacía la caché del disco; F_FULLFSYNC sí.
  if (::fcntl(handle_->fd, F_FULLFSYNC) != 0 && ::fsync(handle_->fd) != 0) {
    return PosixError(path_, "sincronizar", errno);
  }
#else
  if (::fdatasync(handle_->fd) != 0) return PosixError(path_, "sincronizar", errno);
#endif
  return Status::Ok();
}

Status WritableFile::Close() {
  if (!handle_) return Status::Ok();
  Status s = Flush();
#ifdef _WIN32
  if (handle_->h != INVALID_HANDLE_VALUE && !CloseHandle(handle_->h) && s.ok()) {
    s = WinError(path_, "cerrar");
  }
#else
  if (handle_->fd >= 0 && ::close(handle_->fd) != 0 && s.ok())
    s = PosixError(path_, "cerrar", errno);
#endif
  handle_.reset();
  return s;
}

// ------------------------------------------------------------ RandomAccessFile

#ifdef _WIN32
struct RandomAccessFile::Handle {
  HANDLE h = INVALID_HANDLE_VALUE;
  ~Handle() {
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  }
};
#else
struct RandomAccessFile::Handle {
  int fd = -1;
  ~Handle() {
    if (fd >= 0) ::close(fd);
  }
};
#endif

RandomAccessFile::RandomAccessFile(std::unique_ptr<Handle> handle, fs::path path,
                                   std::uint64_t size)
    : handle_(std::move(handle)), path_(std::move(path)), size_(size) {}

RandomAccessFile::~RandomAccessFile() = default;

Status RandomAccessFile::Open(const fs::path& path, std::unique_ptr<RandomAccessFile>* out) {
  auto handle = std::make_unique<Handle>();
  std::uint64_t size = 0;
#ifdef _WIN32
  // FILE_SHARE_DELETE permite borrar el SSTable mientras un lector lo tiene
  // abierto, igual que en POSIX.
  handle->h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr);
  if (handle->h == INVALID_HANDLE_VALUE) return WinError(path, "abrir");
  LARGE_INTEGER li;
  if (!GetFileSizeEx(handle->h, &li)) return WinError(path, "tamaño");
  size = static_cast<std::uint64_t>(li.QuadPart);
#else
  handle->fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (handle->fd < 0) {
    return errno == ENOENT ? Status::NotFound(path.string()) : PosixError(path, "abrir", errno);
  }
  struct stat st {};
  if (::fstat(handle->fd, &st) != 0) return PosixError(path, "tamaño", errno);
  size = static_cast<std::uint64_t>(st.st_size);
#endif
  out->reset(new RandomAccessFile(std::move(handle), path, size));
  return Status::Ok();
}

Status RandomAccessFile::Read(std::uint64_t offset, std::size_t n, char* scratch,
                              std::string_view* result) const {
  std::size_t total = 0;
#ifdef _WIN32
  while (total < n) {
    OVERLAPPED ov{};
    const std::uint64_t pos = offset + total;
    ov.Offset = static_cast<DWORD>(pos & 0xffffffffULL);
    ov.OffsetHigh = static_cast<DWORD>(pos >> 32);
    DWORD got = 0;
    const DWORD want = static_cast<DWORD>(n - total);
    if (!ReadFile(handle_->h, scratch + total, want, &got, &ov)) {
      if (GetLastError() == ERROR_HANDLE_EOF) break;
      return WinError(path_, "leer");
    }
    if (got == 0) break;
    total += got;
  }
#else
  while (total < n) {
    const ssize_t r =
        ::pread(handle_->fd, scratch + total, n - total, static_cast<off_t>(offset + total));
    if (r < 0) {
      if (errno == EINTR) continue;
      return PosixError(path_, "leer", errno);
    }
    if (r == 0) break;
    total += static_cast<std::size_t>(r);
  }
#endif
  *result = std::string_view(scratch, total);
  return Status::Ok();
}

// -------------------------------------------------------------------- FileLock

#ifdef _WIN32
struct FileLock::Handle {
  HANDLE h = INVALID_HANDLE_VALUE;
  ~Handle() {
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  }
};
#else
struct FileLock::Handle {
  int fd = -1;
  ~Handle() {
    if (fd >= 0) ::close(fd);  // cerrar el descriptor suelta el candado
  }
};
#endif

FileLock::FileLock(std::unique_ptr<Handle> handle) : handle_(std::move(handle)) {}
FileLock::~FileLock() = default;

Status FileLock::Acquire(const fs::path& path, std::unique_ptr<FileLock>* out) {
  auto handle = std::make_unique<Handle>();
#ifdef _WIN32
  // Sin modo compartido: un segundo CreateFileW sobre el mismo archivo falla.
  handle->h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                          FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle->h == INVALID_HANDLE_VALUE) {
    if (GetLastError() == ERROR_SHARING_VIOLATION) {
      return Status::Busy("otra instancia ya tiene abierta la base");
    }
    return WinError(path, "bloquear");
  }
#else
  handle->fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  if (handle->fd < 0) return PosixError(path, "bloquear", errno);
  // flock (y no fcntl) porque sus candados son por descriptor abierto: así
  // también se detecta una segunda apertura dentro del mismo proceso.
  if (::flock(handle->fd, LOCK_EX | LOCK_NB) != 0) {
    if (errno == EWOULDBLOCK) return Status::Busy("otra instancia ya tiene abierta la base");
    return PosixError(path, "bloquear", errno);
  }
#endif
  out->reset(new FileLock(std::move(handle)));
  return Status::Ok();
}

// ---------------------------------------------------------------- utilidades

Status ReadFileToString(const fs::path& path, std::string* out) {
  std::unique_ptr<RandomAccessFile> file;
  if (Status s = RandomAccessFile::Open(path, &file); !s.ok()) return s;
  out->resize(file->Size());
  std::string_view got;
  if (Status s = file->Read(0, out->size(), out->data(), &got); !s.ok()) return s;
  if (got.size() != out->size()) return Status::IOError(path.string() + ": lectura incompleta");
  return Status::Ok();
}

Status WriteFileAtomically(const fs::path& path, std::string_view data) {
  fs::path tmp = path;
  tmp += ".tmp";
  {
    std::unique_ptr<WritableFile> file;
    if (Status s = WritableFile::Create(tmp, &file); !s.ok()) return s;
    if (Status s = file->Append(data); !s.ok()) return s;
    if (Status s = file->Sync(); !s.ok()) return s;
    if (Status s = file->Close(); !s.ok()) return s;
  }
  std::error_code ec;
  fs::rename(tmp, path, ec);  // reemplaza el destino también en Windows
  if (ec) return Status::IOError(path.string() + ": renombrar (" + ec.message() + ")");
  return SyncDir(path.parent_path());
}

Status SyncDir([[maybe_unused]] const fs::path& dir) {
#ifndef _WIN32
  const int fd = ::open(dir.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return PosixError(dir, "abrir directorio", errno);
  const int rc = ::fsync(fd);
  const int err = errno;
  ::close(fd);
  if (rc != 0) return PosixError(dir, "sincronizar directorio", err);
#endif
  return Status::Ok();
}

}  // namespace stratakv
