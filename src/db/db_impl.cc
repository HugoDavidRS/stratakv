#include "db/db_impl.h"

#include <algorithm>
#include <charconv>
#include <set>
#include <system_error>

#include "db/db_iter.h"
#include "db/merging_iterator.h"
#include "db/write_batch_internal.h"
#include "table/table_builder.h"
#include "wal/log_reader.h"

namespace stratakv {

namespace fs = std::filesystem;

namespace {

constexpr const char* kManifestName = "MANIFEST";
constexpr const char* kLockName = "LOCK";

enum class FileKind { kTable, kLog, kOther };

// Reconoce "000123.sst" y "000123.log".
FileKind ParseFileName(const fs::path& p, std::uint64_t* number) {
  const std::string name = p.filename().string();
  const auto dot = name.find('.');
  if (dot == std::string::npos || dot == 0) return FileKind::kOther;
  const std::string_view digits(name.data(), dot);
  const auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), *number);
  if (ec != std::errc() || ptr != digits.data() + digits.size()) return FileKind::kOther;
  const std::string_view ext(name.data() + dot + 1, name.size() - dot - 1);
  if (ext == "sst") return FileKind::kTable;
  if (ext == "log") return FileKind::kLog;
  return FileKind::kOther;
}

void InsertSorted(std::vector<FilePtr>* files, FilePtr f) {
  auto pos = std::lower_bound(
      files->begin(), files->end(), f,
      [](const FilePtr& a, const FilePtr& b) { return a->smallest < b->smallest; });
  files->insert(pos, std::move(f));
}

void RemoveFiles(std::vector<FilePtr>* files, const std::vector<FilePtr>& gone) {
  std::erase_if(*files, [&](const FilePtr& f) {
    return std::find(gone.begin(), gone.end(), f) != gone.end();
  });
}

}  // namespace

double DbStats::WriteAmplification() const {
  if (user_bytes_written == 0) return 0.0;
  const double disk =
      static_cast<double>(wal_bytes_written + flush_bytes_written + compaction_bytes_written);
  return disk / static_cast<double>(user_bytes_written);
}

Status DB::Open(const Options& options, const fs::path& dir, std::unique_ptr<DB>* db) {
  auto impl = std::make_unique<DBImpl>(options, dir);
  if (Status s = impl->Recover(); !s.ok()) return s;
  *db = std::move(impl);
  return Status::Ok();
}

DBImpl::DBImpl(const Options& options, fs::path dir)
    : options_(options),
      dir_(std::move(dir)),
      block_cache_(options.block_cache_bytes),
      table_cache_(std::make_shared<TableCache>(
          dir_, options.block_cache_bytes > 0 ? &block_cache_ : nullptr, &table_stats_)) {}

DBImpl::~DBImpl() {
  {
    std::lock_guard lock(mu_);
    shutting_down_ = true;
  }
  bg_cv_.notify_all();
  if (bg_thread_.joinable()) bg_thread_.join();

  std::lock_guard lock(mu_);
  if (log_) (void)log_->Close();
  // Soltar la versión dispara el borrado de archivos obsoletos que nadie
  // más referencia; la caché de tablas sigue viva porque es un shared_ptr.
  current_.reset();
  imm_.reset();
  mem_.reset();
}

// ------------------------------------------------------------------ apertura

Status DBImpl::Recover() {
  std::error_code ec;
  if (!fs::exists(dir_, ec)) {
    if (!options_.create_if_missing) return Status::InvalidArgument(dir_.string() + " no existe");
    fs::create_directories(dir_, ec);
    if (ec) return Status::IOError(dir_.string() + ": " + ec.message());
  }
  if (Status s = FileLock::Acquire(dir_ / kLockName, &lock_); !s.ok()) return s;

  Manifest manifest;
  const fs::path manifest_path = dir_ / kManifestName;
  if (fs::exists(manifest_path, ec)) {
    if (options_.error_if_exists)
      return Status::InvalidArgument(dir_.string() + " ya tiene una base");
    std::string data;
    if (Status s = ReadFileToString(manifest_path, &data); !s.ok()) return s;
    if (Status s = Manifest::Decode(data, &manifest); !s.ok()) return s;
  }

  auto version = std::make_shared<Version>();
  version->files = manifest.files;
  compact_pointer_ = manifest.compact_pointer;
  last_sequence_ = manifest.last_sequence;
  std::uint64_t next = manifest.next_file_number;

  std::set<std::uint64_t> live_tables;
  for (const auto& level : version->files) {
    for (const auto& f : level) live_tables.insert(f->number);
  }

  std::vector<std::uint64_t> logs;
  std::vector<std::uint64_t> orphan_tables;
  for (const auto& entry : fs::directory_iterator(dir_, ec)) {
    std::uint64_t number = 0;
    switch (ParseFileName(entry.path(), &number)) {
      case FileKind::kLog:
        next = std::max(next, number + 1);
        if (number >= manifest.log_number) logs.push_back(number);
        break;
      case FileKind::kTable:
        next = std::max(next, number + 1);
        if (!live_tables.contains(number)) orphan_tables.push_back(number);
        break;
      case FileKind::kOther:
        break;
    }
  }
  if (ec) return Status::IOError(dir_.string() + ": " + ec.message());
  next_file_number_ = next;

  // Rehace las escrituras que quedaron solo en el WAL.
  std::sort(logs.begin(), logs.end());
  auto mem = std::make_shared<MemTable>();
  for (const std::uint64_t number : logs) {
    std::unique_ptr<RandomAccessFile> file;
    if (Status s = RandomAccessFile::Open(LogFileName(dir_, number), &file); !s.ok()) return s;
    wal::Reader reader(std::move(file));
    std::string record;
    WriteBatch batch;
    while (reader.ReadRecord(&record)) {
      if (Status s = WriteBatchInternal::SetContents(&batch, record); !s.ok()) return s;
      if (Status s = WriteBatchInternal::InsertInto(batch, mem.get()); !s.ok()) return s;
      const SequenceNumber last = WriteBatchInternal::Sequence(batch) + batch.Count() - 1;
      last_sequence_ = std::max(last_sequence_, last);
      if (mem->ApproximateMemoryUsage() > options_.memtable_bytes) {
        if (Status s = WriteLevel0(mem.get(), &version); !s.ok()) return s;
        mem = std::make_shared<MemTable>();
      }
    }
    if (!reader.status().ok()) return reader.status();
    stats_.recovered_dropped_bytes += reader.dropped_bytes();
  }
  if (!mem->Empty()) {
    if (Status s = WriteLevel0(mem.get(), &version); !s.ok()) return s;
  }

  // WAL nuevo para esta sesión.
  const std::uint64_t log_number = next_file_number_++;
  std::unique_ptr<WritableFile> log_file;
  if (Status s = WritableFile::Create(LogFileName(dir_, log_number), &log_file); !s.ok()) return s;
  log_ = std::make_unique<wal::Writer>(std::move(log_file));
  log_number_ = log_number;
  mem_ = std::make_shared<MemTable>();
  current_ = version;

  {
    std::lock_guard lock(mu_);
    if (Status s = SaveManifest(); !s.ok()) return s;
  }

  // Limpieza: WAL ya volcados, SSTables de una compactación que no llegó a
  // registrarse y el temporal del MANIFEST.
  for (const std::uint64_t number : logs) fs::remove(LogFileName(dir_, number), ec);
  for (const std::uint64_t number : orphan_tables) fs::remove(TableFileName(dir_, number), ec);
  fs::remove(dir_ / "MANIFEST.tmp", ec);

  bg_thread_ = std::thread([this] { BackgroundLoop(); });
  bg_cv_.notify_one();
  return Status::Ok();
}

Status DBImpl::WriteLevel0(MemTable* mem, std::shared_ptr<Version>* v) {
  auto it = mem->NewIterator(kMaxSequence);
  it->SeekToFirst();
  FilePtr meta;
  if (Status s = BuildTable(it.get(), &meta); !s.ok()) return s;
  if (meta) {
    stats_.flushes++;
    stats_.flush_bytes_written += meta->size;
    (*v)->files[0].insert((*v)->files[0].begin(), std::move(meta));
  }
  return Status::Ok();
}

Status DBImpl::BuildTable(InternalIterator* it, FilePtr* meta) {
  meta->reset();
  if (!it->Valid()) return it->status();
  auto f = std::make_shared<FileMetaData>();
  f->number = next_file_number_++;
  const fs::path path = TableFileName(dir_, f->number);
  std::unique_ptr<WritableFile> file;
  if (Status s = WritableFile::Create(path, &file); !s.ok()) return s;
  TableBuilder builder(options_, file.get());
  for (; it->Valid(); it->Next()) builder.Add(it->key(), it->type(), it->value());
  Status s = it->status();
  if (s.ok()) s = builder.Finish();
  if (s.ok()) s = file->Sync();
  if (s.ok()) s = file->Close();
  if (!s.ok()) {
    std::error_code ec;
    fs::remove(path, ec);
    return s;
  }
  f->size = builder.FileSize();
  f->entries = builder.NumEntries();
  f->smallest = builder.smallest();
  f->largest = builder.largest();
  *meta = std::move(f);
  return Status::Ok();
}

Status DBImpl::SaveManifest() {
  Manifest m;
  m.next_file_number = next_file_number_.load();
  m.last_sequence = last_sequence_;
  // Si hay una memtable inmutable pendiente, su WAL todavía hace falta: el
  // MANIFEST debe apuntar a él para que una reapertura lo vuelva a aplicar.
  m.log_number = imm_ ? imm_log_number_ : log_number_;
  m.compact_pointer = compact_pointer_;
  m.files = current_->files;
  return WriteFileAtomically(dir_ / kManifestName, m.Encode());
}

void DBImpl::MarkObsolete(const FilePtr& f) {
  const std::uint64_t number = f->number;
  f->on_obsolete = [cache = table_cache_, path = TableFileName(dir_, number), number] {
    cache->Evict(number);
    std::error_code ec;
    fs::remove(path, ec);
  };
}

// ----------------------------------------------------------------- escritura

Status DBImpl::Put(const WriteOptions& options, std::string_view key, std::string_view value) {
  WriteBatch batch;
  batch.Put(key, value);
  return Write(options, batch);
}

Status DBImpl::Delete(const WriteOptions& options, std::string_view key) {
  WriteBatch batch;
  batch.Delete(key);
  return Write(options, batch);
}

Status DBImpl::Write(const WriteOptions& options, const WriteBatch& batch) {
  if (batch.Count() == 0) return Status::Ok();
  std::lock_guard writer(write_mu_);
  std::unique_lock lock(mu_);
  if (Status s = MakeRoomForWrite(lock, false); !s.ok()) return s;

  const SequenceNumber seq = last_sequence_ + 1;
  std::shared_ptr<MemTable> mem = mem_;
  wal::Writer* log = log_.get();
  lock.unlock();

  // Fuera de mu_: los lectores no esperan por el fsync. write_mu_ garantiza
  // que nadie más cambia el WAL ni la memtable activa mientras tanto.
  WriteBatch stamped(batch);
  WriteBatchInternal::SetSequence(&stamped, seq);
  const std::string_view contents = WriteBatchInternal::Contents(stamped);
  Status s = log->AddRecord(contents, options.sync);
  if (s.ok()) s = WriteBatchInternal::InsertInto(stamped, mem.get());

  lock.lock();
  if (!s.ok()) {
    // Si el WAL falló ya no se puede garantizar durabilidad: la base pasa a
    // solo lectura hasta reabrirla.
    if (bg_error_.ok()) bg_error_ = s;
    return s;
  }
  // Publicar la secuencia hace visibles las entradas a los lectores nuevos.
  last_sequence_ = seq + stamped.Count() - 1;
  stats_.writes += stamped.Count();
  stats_.user_bytes_written += contents.size() - 12;
  stats_.wal_bytes_written += contents.size() + 8;
  return Status::Ok();
}

Status DBImpl::MakeRoomForWrite(std::unique_lock<std::mutex>& lock, bool force) {
  while (true) {
    if (!bg_error_.ok()) return bg_error_;
    if (!force && mem_->ApproximateMemoryUsage() < options_.memtable_bytes) return Status::Ok();
    if (force && mem_->Empty()) return Status::Ok();
    if (imm_) {
      // La memtable anterior todavía se está volcando.
      ++stats_.write_stalls;
      done_cv_.wait(lock);
      continue;
    }
    if (static_cast<int>(current_->files[0].size()) >= options_.l0_stop_writes_trigger) {
      // Demasiados archivos en L0: las lecturas se volverían lentas.
      ++stats_.write_stalls;
      done_cv_.wait(lock);
      continue;
    }
    const std::uint64_t number = next_file_number_++;
    std::unique_ptr<WritableFile> file;
    if (Status s = WritableFile::Create(LogFileName(dir_, number), &file); !s.ok()) return s;
    if (Status s = log_->Close(); !s.ok()) return s;
    log_ = std::make_unique<wal::Writer>(std::move(file));
    imm_log_number_ = log_number_;
    log_number_ = number;
    imm_ = std::move(mem_);
    mem_ = std::make_shared<MemTable>();
    force = false;
    bg_cv_.notify_one();
  }
}

// ------------------------------------------------------------------- lectura

Status DBImpl::Get(const ReadOptions& options, std::string_view key, std::string* value) {
  std::unique_lock lock(mu_);
  const std::shared_ptr<MemTable> mem = mem_;
  const std::shared_ptr<MemTable> imm = imm_;
  const std::shared_ptr<const Version> version = current_;
  const SequenceNumber snapshot = last_sequence_;
  lock.unlock();

  for (const MemTable* table : {mem.get(), imm.get()}) {
    if (table == nullptr) continue;
    switch (table->Get(key, snapshot, value)) {
      case MemTable::LookupResult::kFound:
        return Status::Ok();
      case MemTable::LookupResult::kDeleted:
        return Status::NotFound();
      case MemTable::LookupResult::kNotPresent:
        break;
    }
  }
  Version::LookupResult result{};
  if (Status s = version->Get(options, key, table_cache_.get(), &result, value); !s.ok()) return s;
  return result == Version::LookupResult::kFound ? Status::Ok() : Status::NotFound();
}

std::unique_ptr<Iterator> DBImpl::NewIterator(const ReadOptions& options) {
  std::unique_lock lock(mu_);
  const std::shared_ptr<MemTable> mem = mem_;
  const std::shared_ptr<MemTable> imm = imm_;
  const std::shared_ptr<const Version> version = current_;
  const SequenceNumber snapshot = last_sequence_;
  lock.unlock();

  std::vector<std::unique_ptr<InternalIterator>> children;
  children.push_back(mem->NewIterator(snapshot));
  if (imm) children.push_back(imm->NewIterator(snapshot));
  version->AddIterators(options, table_cache_.get(), &children);

  std::vector<std::shared_ptr<const void>> keep_alive{mem, version, table_cache_};
  if (imm) keep_alive.push_back(imm);
  return NewDBIterator(NewMergingIterator(std::move(children)), std::move(keep_alive));
}

// ---------------------------------------------------------- trabajo de fondo

std::uint64_t DBImpl::MaxBytesForLevel(int level) const {
  std::uint64_t bytes = options_.l1_max_bytes;
  for (int l = 1; l < level; ++l) bytes *= static_cast<std::uint64_t>(options_.level_multiplier);
  return bytes;
}

std::optional<DBImpl::Compaction> DBImpl::PickCompaction() const {
  const Version& v = *current_;
  int best_level = -1;
  double best_score = 1.0;  // por debajo de 1 no hace falta compactar
  const double l0_score =
      static_cast<double>(v.files[0].size()) / static_cast<double>(options_.l0_compaction_trigger);
  if (l0_score >= best_score) {
    best_score = l0_score;
    best_level = 0;
  }
  for (int level = 1; level < kNumLevels - 1; ++level) {
    const double score =
        static_cast<double>(v.LevelBytes(level)) / static_cast<double>(MaxBytesForLevel(level));
    if (score > best_score) {
      best_score = score;
      best_level = level;
    }
  }
  if (best_level < 0) return std::nullopt;

  Compaction c;
  c.level = best_level;
  const auto& level_files = v.files[static_cast<std::size_t>(best_level)];
  if (best_level == 0) {
    c.inputs[0] = level_files;  // se solapan: entran todos, del más nuevo al más viejo
  } else {
    // Turno rotativo: el primer archivo después del último compactado.
    const std::string& pointer = compact_pointer_[static_cast<std::size_t>(best_level)];
    FilePtr pick = level_files.front();
    for (const auto& f : level_files) {
      if (pointer.empty() || f->largest > pointer) {
        pick = f;
        break;
      }
    }
    c.inputs[0].push_back(pick);
  }

  std::string smallest = c.inputs[0].front()->smallest;
  std::string largest = c.inputs[0].front()->largest;
  for (const auto& f : c.inputs[0]) {
    smallest = std::min(smallest, f->smallest);
    largest = std::max(largest, f->largest);
  }
  c.inputs[1] = v.Overlapping(best_level + 1, smallest, largest);
  for (const auto& f : c.inputs[1]) {
    smallest = std::min(smallest, f->smallest);
    largest = std::max(largest, f->largest);
  }
  // Las lápidas se pueden tirar solo si ningún nivel más profundo tiene
  // versiones viejas de esas claves.
  c.drop_tombstones = true;
  for (int level = best_level + 2; level < kNumLevels; ++level) {
    if (!v.Overlapping(level, smallest, largest).empty()) {
      c.drop_tombstones = false;
      break;
    }
  }
  return c;
}

bool DBImpl::NeedsCompaction() const { return PickCompaction().has_value(); }

void DBImpl::BackgroundLoop() {
  std::unique_lock lock(mu_);
  while (true) {
    bg_cv_.wait(lock, [this] {
      return shutting_down_ || (bg_error_.ok() && (imm_ != nullptr || NeedsCompaction()));
    });
    if (shutting_down_) break;
    bg_busy_ = true;
    Status s;
    if (imm_) {
      s = FlushImmutable(lock);
    } else if (auto c = PickCompaction()) {
      s = RunCompaction(lock, *c);
    }
    bg_busy_ = false;
    if (!s.ok() && !shutting_down_ && bg_error_.ok()) bg_error_ = s;
    done_cv_.notify_all();
  }
  done_cv_.notify_all();
}

Status DBImpl::FlushImmutable(std::unique_lock<std::mutex>& lock) {
  const std::shared_ptr<MemTable> imm = imm_;
  lock.unlock();
  auto it = imm->NewIterator(kMaxSequence);
  it->SeekToFirst();
  FilePtr meta;
  Status s = BuildTable(it.get(), &meta);
  lock.lock();
  if (!s.ok()) return s;

  auto v = std::make_shared<Version>(*current_);
  if (meta) {
    stats_.flushes++;
    stats_.flush_bytes_written += meta->size;
    v->files[0].insert(v->files[0].begin(), std::move(meta));
  }
  // La tabla nueva y el cambio de memtable se publican juntos bajo mu_: un
  // lector ve la memtable inmutable o el archivo, nunca ninguno de los dos.
  current_ = v;
  imm_.reset();
  if (s = SaveManifest(); !s.ok()) return s;

  // Los WAL anteriores al actual ya no hacen falta.
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(dir_, ec)) {
    std::uint64_t number = 0;
    if (ParseFileName(entry.path(), &number) == FileKind::kLog && number < log_number_) {
      fs::remove(entry.path(), ec);
    }
  }
  return Status::Ok();
}

Status DBImpl::RunCompaction(std::unique_lock<std::mutex>& lock, const Compaction& c) {
  const auto out_level = static_cast<std::size_t>(c.level) + 1;
  const auto in_level = static_cast<std::size_t>(c.level);

  if (c.IsTrivialMove()) {
    // Nada que mezclar: el archivo baja de nivel sin reescribirse.
    auto v = std::make_shared<Version>(*current_);
    const FilePtr& f = c.inputs[0].front();
    RemoveFiles(&v->files[in_level], c.inputs[0]);
    InsertSorted(&v->files[out_level], f);
    compact_pointer_[in_level] = f->largest;
    current_ = v;
    ++stats_.trivial_moves;
    return SaveManifest();
  }

  lock.unlock();

  ReadOptions ro;
  ro.fill_cache = false;  // una compactación no debe expulsar los bloques calientes
  std::vector<std::unique_ptr<InternalIterator>> children;
  if (c.level == 0) {
    for (const auto& f : c.inputs[0]) {
      std::shared_ptr<Table> table;
      if (Status s = table_cache_->Get(f->number, &table); !s.ok()) {
        lock.lock();
        return s;
      }
      children.push_back(table->NewIterator(ro));
    }
  } else {
    children.push_back(NewLevelIterator(c.inputs[0], ro, table_cache_.get()));
  }
  children.push_back(NewLevelIterator(c.inputs[1], ro, table_cache_.get()));
  auto merged = NewMergingIterator(std::move(children));

  std::vector<FilePtr> outputs;
  std::unique_ptr<WritableFile> file;
  std::unique_ptr<TableBuilder> builder;
  FilePtr current_out;
  Status s;

  auto finish_output = [&]() -> Status {
    Status fs_status = builder->Finish();
    if (fs_status.ok()) fs_status = file->Sync();
    if (fs_status.ok()) fs_status = file->Close();
    if (fs_status.ok()) {
      current_out->size = builder->FileSize();
      current_out->entries = builder->NumEntries();
      current_out->smallest = builder->smallest();
      current_out->largest = builder->largest();
    }
    builder.reset();
    file.reset();
    return fs_status;
  };

  std::uint64_t entries = 0;
  for (merged->SeekToFirst(); merged->Valid() && s.ok(); merged->Next()) {
    if ((++entries & 0x3ff) == 0 && shutting_down_) {
      s = Status::Busy("compactación interrumpida por cierre");
      break;
    }
    if (c.drop_tombstones && merged->type() == ValueType::kDeletion) continue;
    if (!builder) {
      current_out = std::make_shared<FileMetaData>();
      current_out->number = next_file_number_++;
      s = WritableFile::Create(TableFileName(dir_, current_out->number), &file);
      if (!s.ok()) break;
      builder = std::make_unique<TableBuilder>(options_, file.get());
      outputs.push_back(current_out);
    }
    builder->Add(merged->key(), merged->type(), merged->value());
    if (builder->FileSize() >= options_.target_file_bytes) s = finish_output();
  }
  if (s.ok()) s = merged->status();
  if (s.ok() && builder) s = finish_output();
  merged.reset();

  std::uint64_t bytes_read = 0;
  for (const auto& in : c.inputs) {
    for (const auto& f : in) bytes_read += f->size;
  }

  lock.lock();
  if (!s.ok()) {
    std::error_code ec;
    for (const auto& f : outputs) fs::remove(TableFileName(dir_, f->number), ec);
    return s;
  }

  auto v = std::make_shared<Version>(*current_);
  RemoveFiles(&v->files[in_level], c.inputs[0]);
  RemoveFiles(&v->files[out_level], c.inputs[1]);
  std::uint64_t bytes_written = 0;
  for (const auto& f : outputs) {
    bytes_written += f->size;
    InsertSorted(&v->files[out_level], f);
  }
  if (c.level > 0) compact_pointer_[in_level] = c.inputs[0].back()->largest;

  const std::shared_ptr<const Version> old = current_;
  current_ = v;
  if (s = SaveManifest(); !s.ok()) return s;
  // Solo después de registrar la versión nueva en el MANIFEST se marcan las
  // entradas para borrarse; se borran cuando el último lector las suelte.
  for (const auto& in : c.inputs) {
    for (const auto& f : in) MarkObsolete(f);
  }

  ++stats_.compactions;
  stats_.compaction_bytes_read += bytes_read;
  stats_.compaction_bytes_written += bytes_written;
  return Status::Ok();
}

Status DBImpl::Flush() {
  {
    std::lock_guard writer(write_mu_);
    std::unique_lock lock(mu_);
    if (Status s = MakeRoomForWrite(lock, true); !s.ok()) return s;
  }
  std::unique_lock lock(mu_);
  done_cv_.wait(lock, [this] {
    return !bg_error_.ok() || (imm_ == nullptr && !bg_busy_ && !NeedsCompaction());
  });
  return bg_error_;
}

DbStats DBImpl::GetStats() {
  std::lock_guard lock(mu_);
  DbStats s = stats_;
  s.memtable_bytes = mem_->ApproximateMemoryUsage() + (imm_ ? imm_->ApproximateMemoryUsage() : 0);
  for (int level = 0; level < kNumLevels; ++level) {
    const auto l = static_cast<std::size_t>(level);
    s.files_per_level[l] = static_cast<int>(current_->files[l].size());
    s.bytes_per_level[l] = current_->LevelBytes(level);
  }
  s.block_cache_hits = block_cache_.hits();
  s.block_cache_misses = block_cache_.misses();
  s.bloom_negatives = table_stats_.bloom_negatives.load(std::memory_order_relaxed);
  return s;
}

}  // namespace stratakv
