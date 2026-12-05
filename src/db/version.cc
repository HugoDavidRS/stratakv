#include "db/version.h"

#include <algorithm>

#include "util/coding.h"
#include "util/crc32c.h"

namespace stratakv {
namespace {

// Índice del primer archivo cuyo `largest` >= key (los archivos están
// ordenados y no se solapan).
std::size_t FindFile(const std::vector<FilePtr>& files, std::string_view key) {
  auto it = std::lower_bound(files.begin(), files.end(), key,
                             [](const FilePtr& f, std::string_view k) { return f->largest < k; });
  return static_cast<std::size_t>(it - files.begin());
}

Version::LookupResult FromTable(Table::LookupResult r) {
  switch (r) {
    case Table::LookupResult::kFound:
      return Version::LookupResult::kFound;
    case Table::LookupResult::kDeleted:
      return Version::LookupResult::kDeleted;
    case Table::LookupResult::kNotPresent:
      break;
  }
  return Version::LookupResult::kNotPresent;
}

}  // namespace

std::uint64_t Version::LevelBytes(int level) const {
  std::uint64_t total = 0;
  for (const auto& f : files[static_cast<std::size_t>(level)]) total += f->size;
  return total;
}

Status Version::Get(const ReadOptions& options, std::string_view key, TableCache* cache,
                    LookupResult* result, std::string* value) const {
  *result = LookupResult::kNotPresent;
  auto probe = [&](const FilePtr& f) -> Status {
    std::shared_ptr<Table> table;
    if (Status s = cache->Get(f->number, &table); !s.ok()) return s;
    Table::LookupResult r{};
    if (Status s = table->Get(options, key, &r, value); !s.ok()) return s;
    *result = FromTable(r);
    return Status::Ok();
  };

  // L0: puede haber varios archivos con la clave; el más nuevo manda.
  for (const auto& f : files[0]) {
    if (key < std::string_view(f->smallest) || key > std::string_view(f->largest)) continue;
    if (Status s = probe(f); !s.ok()) return s;
    if (*result != LookupResult::kNotPresent) return Status::Ok();
  }
  // L1+: a lo sumo un archivo por nivel puede contener la clave.
  for (std::size_t level = 1; level < files.size(); ++level) {
    const auto& lf = files[level];
    const std::size_t idx = FindFile(lf, key);
    if (idx >= lf.size() || key < std::string_view(lf[idx]->smallest)) continue;
    if (Status s = probe(lf[idx]); !s.ok()) return s;
    if (*result != LookupResult::kNotPresent) return Status::Ok();
  }
  return Status::Ok();
}

std::vector<FilePtr> Version::Overlapping(int level, std::string_view smallest,
                                          std::string_view largest) const {
  std::vector<FilePtr> out;
  for (const auto& f : files[static_cast<std::size_t>(level)]) {
    if (std::string_view(f->largest) < smallest || std::string_view(f->smallest) > largest)
      continue;
    out.push_back(f);
  }
  return out;
}

namespace {

class LevelIterator final : public InternalIterator {
 public:
  LevelIterator(std::vector<FilePtr> files, const ReadOptions& options, TableCache* cache)
      : files_(std::move(files)), options_(options), cache_(cache) {}

  [[nodiscard]] bool Valid() const override { return current_ && current_->Valid(); }

  void SeekToFirst() override {
    Open(0);
    if (current_) current_->SeekToFirst();
    SkipEmptyFiles();
  }

  void Seek(std::string_view target) override {
    Open(FindFile(files_, target));
    if (current_) current_->Seek(target);
    SkipEmptyFiles();
  }

  void Next() override {
    current_->Next();
    SkipEmptyFiles();
  }

  [[nodiscard]] std::string_view key() const override { return current_->key(); }
  [[nodiscard]] ValueType type() const override { return current_->type(); }
  [[nodiscard]] std::string_view value() const override { return current_->value(); }
  [[nodiscard]] Status status() const override {
    if (!status_.ok()) return status_;
    return current_ ? current_->status() : Status::Ok();
  }

 private:
  void Open(std::size_t index) {
    index_ = index;
    current_.reset();
    if (index_ >= files_.size()) return;
    std::shared_ptr<Table> table;
    if (Status s = cache_->Get(files_[index_]->number, &table); !s.ok()) {
      status_ = s;
      index_ = files_.size();
      return;
    }
    current_ = table->NewIterator(options_);
  }

  void SkipEmptyFiles() {
    while (current_ && !current_->Valid() && current_->status().ok()) {
      Open(index_ + 1);
      if (current_) current_->SeekToFirst();
    }
  }

  std::vector<FilePtr> files_;
  ReadOptions options_;
  TableCache* cache_;
  std::size_t index_ = 0;
  std::unique_ptr<InternalIterator> current_;
  Status status_;
};

}  // namespace

std::unique_ptr<InternalIterator> NewLevelIterator(std::vector<FilePtr> files,
                                                   const ReadOptions& options, TableCache* cache) {
  return std::make_unique<LevelIterator>(std::move(files), options, cache);
}

void Version::AddIterators(const ReadOptions& options, TableCache* cache,
                           std::vector<std::unique_ptr<InternalIterator>>* out) const {
  for (const auto& f : files[0]) {
    std::shared_ptr<Table> table;
    if (Status s = cache->Get(f->number, &table); !s.ok()) {
      out->push_back(std::make_unique<EmptyIterator>(s));
      continue;
    }
    out->push_back(table->NewIterator(options));
  }
  for (std::size_t level = 1; level < files.size(); ++level) {
    if (!files[level].empty()) out->push_back(NewLevelIterator(files[level], options, cache));
  }
}

// --------------------------------------------------------------------- Manifest

namespace {
constexpr std::uint64_t kManifestMagic = 0x53545241544d4631ULL;  // "STRATMF1"
}

std::string Manifest::Encode() const {
  std::string out;
  PutFixed64(&out, kManifestMagic);
  PutVarint64(&out, next_file_number);
  PutVarint64(&out, last_sequence);
  PutVarint64(&out, log_number);
  for (std::size_t level = 0; level < files.size(); ++level) {
    PutLengthPrefixed(&out, compact_pointer[level]);
    PutVarint32(&out, static_cast<std::uint32_t>(files[level].size()));
    for (const auto& f : files[level]) {
      PutVarint64(&out, f->number);
      PutVarint64(&out, f->size);
      PutVarint64(&out, f->entries);
      PutLengthPrefixed(&out, f->smallest);
      PutLengthPrefixed(&out, f->largest);
    }
  }
  PutFixed32(&out, crc32c::Mask(crc32c::Value(out)));
  return out;
}

Status Manifest::Decode(std::string_view data, Manifest* out) {
  if (data.size() < 12) return Status::Corruption("MANIFEST demasiado corto");
  const std::string_view body = data.substr(0, data.size() - 4);
  const std::uint32_t expected = crc32c::Unmask(DecodeFixed32(data.data() + body.size()));
  if (crc32c::Value(body) != expected) return Status::Corruption("CRC del MANIFEST no coincide");

  std::string_view in = body;
  std::uint64_t magic = 0;
  Manifest m;
  if (!GetFixed64(&in, &magic) || magic != kManifestMagic) {
    return Status::Corruption("MANIFEST con número mágico inválido");
  }
  if (!GetVarint64(&in, &m.next_file_number) || !GetVarint64(&in, &m.last_sequence) ||
      !GetVarint64(&in, &m.log_number)) {
    return Status::Corruption("MANIFEST truncado");
  }
  for (std::size_t level = 0; level < m.files.size(); ++level) {
    std::string_view pointer;
    std::uint32_t count = 0;
    if (!GetLengthPrefixed(&in, &pointer) || !GetVarint32(&in, &count)) {
      return Status::Corruption("MANIFEST truncado");
    }
    m.compact_pointer[level].assign(pointer);
    for (std::uint32_t i = 0; i < count; ++i) {
      auto f = std::make_shared<FileMetaData>();
      std::string_view smallest;
      std::string_view largest;
      if (!GetVarint64(&in, &f->number) || !GetVarint64(&in, &f->size) ||
          !GetVarint64(&in, &f->entries) || !GetLengthPrefixed(&in, &smallest) ||
          !GetLengthPrefixed(&in, &largest)) {
        return Status::Corruption("MANIFEST truncado");
      }
      f->smallest.assign(smallest);
      f->largest.assign(largest);
      m.files[level].push_back(std::move(f));
    }
  }
  if (!in.empty()) return Status::Corruption("MANIFEST con datos sobrantes");
  *out = std::move(m);
  return Status::Ok();
}

}  // namespace stratakv
