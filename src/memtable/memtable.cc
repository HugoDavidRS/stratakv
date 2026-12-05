#include "memtable/memtable.h"

#include <cstring>

#include "util/coding.h"

namespace stratakv {
namespace {

struct ParsedEntry {
  std::string_view key;
  SequenceNumber seq = 0;
  ValueType type = ValueType::kValue;
  std::string_view value;
};

// Las entradas las escribe Add, así que se confía en su formato.
ParsedEntry Parse(const char* entry) {
  std::uint32_t klen = 0;
  const char* p = DecodeVarint32(entry, entry + 5, &klen);
  ParsedEntry e;
  e.key = std::string_view(p, klen);
  p += klen;
  const std::uint64_t tag = DecodeFixed64(p);
  p += 8;
  e.seq = tag >> 8;
  e.type = static_cast<ValueType>(tag & 0xff);
  std::uint32_t vlen = 0;
  p = DecodeVarint32(p, p + 5, &vlen);
  e.value = std::string_view(p, vlen);
  return e;
}

// Construye una clave de búsqueda (sin valor) para posicionar la skiplist.
std::string LookupKey(std::string_view key, SequenceNumber seq) {
  std::string buf;
  PutVarint32(&buf, static_cast<std::uint32_t>(key.size()));
  buf.append(key);
  PutFixed64(&buf, PackTag(seq, ValueType::kValue));
  PutVarint32(&buf, 0);
  return buf;
}

}  // namespace

int MemTable::KeyComparator::operator()(const char* a, const char* b) const {
  std::uint32_t alen = 0;
  std::uint32_t blen = 0;
  const char* ak = DecodeVarint32(a, a + 5, &alen);
  const char* bk = DecodeVarint32(b, b + 5, &blen);
  const int c = std::string_view(ak, alen).compare(std::string_view(bk, blen));
  if (c != 0) return c;
  // Misma clave: la secuencia más alta (más nueva) va primero.
  const std::uint64_t atag = DecodeFixed64(ak + alen);
  const std::uint64_t btag = DecodeFixed64(bk + blen);
  if (atag > btag) return -1;
  if (atag < btag) return 1;
  return 0;
}

MemTable::MemTable() : table_(KeyComparator{}, &arena_) {}

void MemTable::Add(SequenceNumber seq, ValueType type, std::string_view key,
                   std::string_view value) {
  const std::size_t klen = key.size();
  const std::size_t vlen = value.size();
  const std::size_t total = static_cast<std::size_t>(VarintLength(klen)) + klen + 8 +
                            static_cast<std::size_t>(VarintLength(vlen)) + vlen;
  char* buf = arena_.Allocate(total);
  char* p = EncodeVarint64(buf, klen);
  if (klen > 0) std::memcpy(p, key.data(), klen);
  p += klen;
  EncodeFixed64(p, PackTag(seq, type));
  p += 8;
  p = EncodeVarint64(p, vlen);
  if (vlen > 0) std::memcpy(p, value.data(), vlen);
  table_.Insert(buf);
  entries_.fetch_add(1, std::memory_order_release);
}

MemTable::LookupResult MemTable::Get(std::string_view key, SequenceNumber snapshot,
                                     std::string* value) const {
  const std::string lookup = LookupKey(key, snapshot);
  Table::Iterator it(&table_);
  it.Seek(lookup.data());
  if (!it.Valid()) return LookupResult::kNotPresent;
  const ParsedEntry e = Parse(it.key());
  if (e.key != key) return LookupResult::kNotPresent;
  if (e.type == ValueType::kDeletion) return LookupResult::kDeleted;
  value->assign(e.value);
  return LookupResult::kFound;
}

class MemTableIterator final : public InternalIterator {
 public:
  MemTableIterator(const MemTable::Table* table, SequenceNumber snapshot)
      : it_(table), snapshot_(snapshot) {}

  [[nodiscard]] bool Valid() const override { return it_.Valid(); }

  void SeekToFirst() override {
    it_.SeekToFirst();
    SkipInvisible();
  }

  void Seek(std::string_view target) override {
    const std::string lookup = LookupKey(target, snapshot_);
    it_.Seek(lookup.data());
    SkipInvisible();
  }

  void Next() override {
    // Salta las versiones más viejas de la clave actual.
    const std::string current(current_.key);
    it_.Next();
    while (it_.Valid() && Parse(it_.key()).key == current) it_.Next();
    SkipInvisible();
  }

  [[nodiscard]] std::string_view key() const override { return current_.key; }
  [[nodiscard]] ValueType type() const override { return current_.type; }
  [[nodiscard]] std::string_view value() const override { return current_.value; }
  [[nodiscard]] Status status() const override { return Status::Ok(); }

 private:
  // Omite versiones posteriores a la foto (escritas después de crear el
  // iterador) y deja cargada la entrada actual.
  void SkipInvisible() {
    while (it_.Valid()) {
      current_ = Parse(it_.key());
      if (current_.seq <= snapshot_) return;
      it_.Next();
    }
  }

  MemTable::Table::Iterator it_;
  SequenceNumber snapshot_;
  ParsedEntry current_{};
};

std::unique_ptr<InternalIterator> MemTable::NewIterator(SequenceNumber snapshot) const {
  return std::make_unique<MemTableIterator>(&table_, snapshot);
}

}  // namespace stratakv
