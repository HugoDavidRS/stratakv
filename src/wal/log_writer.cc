#include "wal/log_writer.h"

#include "util/coding.h"
#include "util/crc32c.h"
#include "wal/log_format.h"

namespace stratakv::wal {

Status Writer::AddRecord(std::string_view payload, bool sync) {
  if (payload.size() > kMaxRecordSize) return Status::InvalidArgument("registro demasiado grande");
  char header[kHeaderSize];
  EncodeFixed32(header + 4, static_cast<std::uint32_t>(payload.size()));
  std::uint32_t crc = crc32c::Value(header + 4, 4);
  crc = crc32c::Extend(crc, payload.data(), payload.size());
  EncodeFixed32(header, crc32c::Mask(crc));

  if (Status s = file_->Append(std::string_view(header, kHeaderSize)); !s.ok()) return s;
  if (Status s = file_->Append(payload); !s.ok()) return s;
  return sync ? file_->Sync() : file_->Flush();
}

}  // namespace stratakv::wal
