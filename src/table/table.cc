#include "table/table.h"

#include <optional>

#include "table/bloom.h"
#include "table/format.h"

namespace stratakv {

bool DecodeTableValue(std::string_view raw, ValueType* type, std::string_view* value) {
  if (raw.empty()) return false;
  const auto t = static_cast<std::uint8_t>(raw.front());
  if (t > static_cast<std::uint8_t>(ValueType::kValue)) return false;
  *type = static_cast<ValueType>(t);
  *value = raw.substr(1);
  return true;
}

Table::Table(std::uint64_t file_number, std::unique_ptr<RandomAccessFile> file, BlockCache* cache,
             TableStats* stats)
    : file_number_(file_number), file_(std::move(file)), cache_(cache), stats_(stats) {}

Status Table::Open(std::uint64_t file_number, std::unique_ptr<RandomAccessFile> file,
                   BlockCache* cache, TableStats* stats, std::shared_ptr<Table>* table) {
  if (file->Size() < kFooterSize) return Status::Corruption("SSTable demasiado corto");
  char footer_buf[kFooterSize];
  std::string_view footer_data;
  if (Status s = file->Read(file->Size() - kFooterSize, kFooterSize, footer_buf, &footer_data);
      !s.ok()) {
    return s;
  }
  Footer footer;
  if (Status s = footer.DecodeFrom(footer_data); !s.ok()) return s;

  std::string index_contents;
  if (Status s = ReadBlock(*file, footer.index, true, &index_contents); !s.ok()) return s;
  auto index = std::make_unique<Block>(std::move(index_contents));
  if (!index->status().ok()) return index->status();

  std::string filter;
  if (Status s = ReadBlock(*file, footer.filter, true, &filter); !s.ok()) return s;

  std::shared_ptr<Table> t(new Table(file_number, std::move(file), cache, stats));
  t->index_ = std::move(index);
  t->filter_ = std::move(filter);
  *table = std::move(t);
  return Status::Ok();
}

Status Table::ReadDataBlock(const ReadOptions& options, std::string_view encoded_handle,
                            std::shared_ptr<const Block>* block) const {
  BlockHandle handle;
  if (!handle.DecodeFrom(&encoded_handle)) return Status::Corruption("handle de bloque dañado");

  const BlockCache::Key key{file_number_, handle.offset};
  if (cache_ != nullptr) {
    if (auto cached = cache_->Lookup(key)) {
      *block = std::move(cached);
      return Status::Ok();
    }
  }
  std::string contents;
  if (Status s = ReadBlock(*file_, handle, options.verify_checksums, &contents); !s.ok()) return s;
  auto fresh = std::make_shared<const Block>(std::move(contents));
  if (!fresh->status().ok()) return fresh->status();
  if (cache_ != nullptr && options.fill_cache) cache_->Insert(key, fresh);
  *block = std::move(fresh);
  return Status::Ok();
}

Status Table::Get(const ReadOptions& options, std::string_view key, LookupResult* result,
                  std::string* value) const {
  *result = LookupResult::kNotPresent;
  if (!BloomMayContain(filter_, key)) {
    if (stats_ != nullptr) stats_->bloom_negatives.fetch_add(1, std::memory_order_relaxed);
    return Status::Ok();
  }
  Block::Iter index_it(index_.get());
  index_it.Seek(key);  // primer bloque cuya última clave >= key
  if (!index_it.Valid()) return index_it.status();

  std::shared_ptr<const Block> block;
  if (Status s = ReadDataBlock(options, index_it.value(), &block); !s.ok()) return s;
  Block::Iter it(block.get());
  it.Seek(key);
  if (!it.Valid()) return it.status();
  if (it.key() != key) return Status::Ok();

  ValueType type{};
  std::string_view v;
  if (!DecodeTableValue(it.value(), &type, &v)) return Status::Corruption("valor de tabla dañado");
  if (type == ValueType::kDeletion) {
    *result = LookupResult::kDeleted;
  } else {
    *result = LookupResult::kFound;
    value->assign(v);
  }
  return Status::Ok();
}

namespace {

// Iterador de dos niveles: recorre el índice y, por cada entrada, el bloque
// de datos correspondiente.
class TableIterator final : public InternalIterator {
 public:
  TableIterator(std::shared_ptr<const Table> table, const Block* index, ReadOptions options)
      : table_(std::move(table)), index_it_(index), options_(options) {}

  [[nodiscard]] bool Valid() const override { return data_it_.has_value() && data_it_->Valid(); }

  void SeekToFirst() override {
    index_it_.SeekToFirst();
    LoadBlock();
    if (data_it_) data_it_->SeekToFirst();
    SkipEmptyBlocks();
    Decode();
  }

  void Seek(std::string_view target) override {
    index_it_.Seek(target);
    LoadBlock();
    if (data_it_) data_it_->Seek(target);
    SkipEmptyBlocks();
    Decode();
  }

  void Next() override {
    if (!data_it_) return;
    data_it_->Next();
    SkipEmptyBlocks();
    Decode();
  }

  [[nodiscard]] std::string_view key() const override {
    return data_it_ ? data_it_->key() : std::string_view{};
  }
  [[nodiscard]] ValueType type() const override { return type_; }
  [[nodiscard]] std::string_view value() const override { return value_; }
  [[nodiscard]] Status status() const override {
    if (!status_.ok()) return status_;
    if (!index_it_.status().ok()) return index_it_.status();
    if (data_it_ && !data_it_->status().ok()) return data_it_->status();
    return Status::Ok();
  }

 private:
  void LoadBlock() {
    data_it_.reset();
    block_.reset();
    if (!index_it_.Valid()) return;
    Status s = table_->ReadDataBlock(options_, index_it_.value(), &block_);
    if (!s.ok()) {
      status_ = s;
      return;
    }
    data_it_.emplace(block_.get());
  }

  void SkipEmptyBlocks() {
    while (data_it_ && !data_it_->Valid() && data_it_->status().ok() && status_.ok()) {
      index_it_.Next();
      LoadBlock();
      if (data_it_) data_it_->SeekToFirst();
    }
  }

  void Decode() {
    if (!data_it_ || !data_it_->Valid()) return;
    if (!DecodeTableValue(data_it_->value(), &type_, &value_)) {
      status_ = Status::Corruption("valor de tabla dañado");
      data_it_.reset();
    }
  }

  std::shared_ptr<const Table> table_;
  Block::Iter index_it_;
  ReadOptions options_;
  std::shared_ptr<const Block> block_;
  std::optional<Block::Iter> data_it_;
  ValueType type_ = ValueType::kValue;
  std::string_view value_;
  Status status_;
};

}  // namespace

std::unique_ptr<InternalIterator> Table::NewIterator(const ReadOptions& options) const {
  return std::make_unique<TableIterator>(shared_from_this(), index_.get(), options);
}

}  // namespace stratakv
