#include "stratakv/write_batch.h"

#include "db/write_batch_internal.h"
#include "util/coding.h"

namespace stratakv {

namespace {
constexpr std::size_t kHeader = 12;  // secuencia (8) + cuenta (4)
}

WriteBatch::WriteBatch() { Clear(); }

void WriteBatch::Clear() {
  rep_.clear();
  rep_.resize(kHeader);
}

std::uint32_t WriteBatch::Count() const { return DecodeFixed32(rep_.data() + 8); }

void WriteBatch::Put(std::string_view key, std::string_view value) {
  EncodeFixed32(rep_.data() + 8, Count() + 1);
  rep_.push_back(static_cast<char>(ValueType::kValue));
  PutLengthPrefixed(&rep_, key);
  PutLengthPrefixed(&rep_, value);
}

void WriteBatch::Delete(std::string_view key) {
  EncodeFixed32(rep_.data() + 8, Count() + 1);
  rep_.push_back(static_cast<char>(ValueType::kDeletion));
  PutLengthPrefixed(&rep_, key);
}

Status WriteBatch::Iterate(Handler& handler) const {
  std::string_view input(rep_);
  if (input.size() < kHeader) return Status::Corruption("lote demasiado corto");
  input.remove_prefix(kHeader);
  std::uint32_t found = 0;
  while (!input.empty()) {
    const auto tag = static_cast<ValueType>(input.front());
    input.remove_prefix(1);
    std::string_view key;
    std::string_view value;
    if (!GetLengthPrefixed(&input, &key)) return Status::Corruption("clave truncada en el lote");
    if (tag == ValueType::kValue) {
      if (!GetLengthPrefixed(&input, &value))
        return Status::Corruption("valor truncado en el lote");
      handler.Put(key, value);
    } else if (tag == ValueType::kDeletion) {
      handler.Delete(key);
    } else {
      return Status::Corruption("tipo de operación desconocido en el lote");
    }
    ++found;
  }
  if (found != Count()) return Status::Corruption("la cuenta del lote no coincide");
  return Status::Ok();
}

SequenceNumber WriteBatchInternal::Sequence(const WriteBatch& b) {
  return DecodeFixed64(b.rep_.data());
}

void WriteBatchInternal::SetSequence(WriteBatch* b, SequenceNumber seq) {
  EncodeFixed64(b->rep_.data(), seq);
}

std::string_view WriteBatchInternal::Contents(const WriteBatch& b) { return b.rep_; }

Status WriteBatchInternal::SetContents(WriteBatch* b, std::string_view contents) {
  if (contents.size() < kHeader) return Status::Corruption("registro del WAL demasiado corto");
  b->rep_.assign(contents);
  return Status::Ok();
}

namespace {

class MemTableInserter final : public WriteBatch::Handler {
 public:
  MemTableInserter(SequenceNumber seq, MemTable* mem) : seq_(seq), mem_(mem) {}
  void Put(std::string_view key, std::string_view value) override {
    mem_->Add(seq_++, ValueType::kValue, key, value);
  }
  void Delete(std::string_view key) override { mem_->Add(seq_++, ValueType::kDeletion, key, {}); }

 private:
  SequenceNumber seq_;
  MemTable* mem_;
};

}  // namespace

Status WriteBatchInternal::InsertInto(const WriteBatch& b, MemTable* mem) {
  MemTableInserter inserter(Sequence(b), mem);
  return b.Iterate(inserter);
}

}  // namespace stratakv
