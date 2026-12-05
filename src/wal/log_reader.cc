#include "wal/log_reader.h"

#include "util/coding.h"
#include "util/crc32c.h"
#include "wal/log_format.h"

namespace stratakv::wal {

bool Reader::ReadRecord(std::string* record) {
  const std::uint64_t size = file_->Size();
  if (offset_ >= size) return false;

  auto drop_rest = [&] {
    dropped_bytes_ += size - offset_;
    offset_ = size;
    return false;
  };

  if (size - offset_ < kHeaderSize) return drop_rest();  // encabezado a medias

  char header[kHeaderSize];
  std::string_view got;
  status_ = file_->Read(offset_, kHeaderSize, header, &got);
  if (!status_.ok() || got.size() != kHeaderSize) return drop_rest();

  const std::uint32_t expected_crc = crc32c::Unmask(DecodeFixed32(header));
  const std::uint32_t length = DecodeFixed32(header + 4);
  if (length > kMaxRecordSize || length > size - offset_ - kHeaderSize) {
    return drop_rest();  // el largo apunta más allá del archivo: escritura cortada
  }

  record->resize(length);
  status_ = file_->Read(offset_ + kHeaderSize, length, record->data(), &got);
  if (!status_.ok() || got.size() != length) return drop_rest();

  std::uint32_t crc = crc32c::Value(header + 4, 4);
  crc = crc32c::Extend(crc, record->data(), record->size());
  if (crc != expected_crc) return drop_rest();

  offset_ += kHeaderSize + length;
  return true;
}

}  // namespace stratakv::wal
