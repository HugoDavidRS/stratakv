#include "server/resp.h"

#include <charconv>

namespace stratakv::resp {
namespace {

bool ParseInt(std::string_view s, long long* out) {
  if (s.empty()) return false;
  const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), *out);
  return ec == std::errc() && ptr == s.data() + s.size();
}

}  // namespace

void Parser::Fail(std::string msg) {
  error_ = std::move(msg);
  buffer_.clear();
  pos_ = 0;
}

void Parser::Compact() {
  // Descarta lo ya consumido cuando ocupa una buena parte del búfer.
  if (pos_ > 0 && (pos_ >= buffer_.size() || pos_ > std::size_t{64} * 1024)) {
    buffer_.erase(0, pos_);
    pos_ = 0;
  }
}

bool Parser::ReadLine(std::size_t* pos, std::string_view* line) const {
  const std::size_t end = buffer_.find("\r\n", *pos);
  if (end == std::string::npos) return false;
  *line = std::string_view(buffer_).substr(*pos, end - *pos);
  *pos = end + 2;
  return true;
}

std::optional<Command> Parser::Next() {
  if (!error_.empty()) return std::nullopt;
  // Líneas vacías entre comandos se ignoran (telnet manda \r\n sueltos).
  while (buffer_.compare(pos_, 2, "\r\n") == 0) pos_ += 2;
  if (pos_ >= buffer_.size()) {
    Compact();
    return std::nullopt;
  }
  std::optional<Command> cmd = buffer_[pos_] == '*' ? ParseArray() : ParseInline();
  Compact();
  return cmd;
}

std::optional<Command> Parser::ParseArray() {
  std::size_t p = pos_ + 1;
  std::string_view line;
  if (!ReadLine(&p, &line)) {
    if (buffered() > limits_.max_inline_bytes) Fail("encabezado de arreglo demasiado largo");
    return std::nullopt;
  }
  long long count = 0;
  if (!ParseInt(line, &count) || count < 0 || static_cast<std::size_t>(count) > limits_.max_args) {
    Fail("cantidad de argumentos inválida");
    return std::nullopt;
  }
  Command args;
  args.reserve(static_cast<std::size_t>(count));
  for (long long i = 0; i < count; ++i) {
    if (p >= buffer_.size()) return std::nullopt;
    if (buffer_[p] != '$') {
      Fail("se esperaba '$' al inicio de un argumento");
      return std::nullopt;
    }
    std::size_t q = p + 1;
    if (!ReadLine(&q, &line)) return std::nullopt;
    long long len = 0;
    if (!ParseInt(line, &len) || len < 0 ||
        static_cast<std::size_t>(len) > limits_.max_bulk_bytes) {
      Fail("largo de argumento inválido");
      return std::nullopt;
    }
    const auto n = static_cast<std::size_t>(len);
    if (buffer_.size() < q + n + 2) return std::nullopt;
    if (buffer_.compare(q + n, 2, "\r\n") != 0) {
      Fail("falta \\r\\n después de un argumento");
      return std::nullopt;
    }
    args.emplace_back(buffer_, q, n);
    p = q + n + 2;
  }
  pos_ = p;
  return args;
}

std::optional<Command> Parser::ParseInline() {
  std::size_t p = pos_;
  std::string_view line;
  if (!ReadLine(&p, &line)) {
    if (buffered() > limits_.max_inline_bytes) Fail("comando en línea demasiado largo");
    return std::nullopt;
  }
  pos_ = p;
  Command args;
  std::size_t i = 0;
  while (i < line.size()) {
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    if (i >= line.size()) break;
    std::string arg;
    if (line[i] == '"') {
      // Comillas dobles con escapes básicos, como redis-cli.
      ++i;
      bool closed = false;
      while (i < line.size()) {
        const char c = line[i++];
        if (c == '\\' && i < line.size()) {
          const char e = line[i++];
          arg.push_back(e == 'n' ? '\n' : e == 'r' ? '\r' : e == 't' ? '\t' : e);
        } else if (c == '"') {
          closed = true;
          break;
        } else {
          arg.push_back(c);
        }
      }
      if (!closed) {
        Fail("comillas sin cerrar");
        return std::nullopt;
      }
    } else {
      while (i < line.size() && line[i] != ' ' && line[i] != '\t') arg.push_back(line[i++]);
    }
    args.push_back(std::move(arg));
  }
  if (args.empty()) return Next();
  return args;
}

std::string SimpleString(std::string_view s) { return "+" + std::string(s) + "\r\n"; }

std::string Error(std::string_view msg) { return "-" + std::string(msg) + "\r\n"; }

std::string Integer(std::int64_t n) { return ":" + std::to_string(n) + "\r\n"; }

std::string Bulk(std::string_view s) {
  std::string out = "$" + std::to_string(s.size()) + "\r\n";
  out.append(s);
  out += "\r\n";
  return out;
}

std::string NullBulk() { return "$-1\r\n"; }

std::string ArrayHeader(std::size_t n) { return "*" + std::to_string(n) + "\r\n"; }

std::string Array(const std::vector<std::string>& items) {
  std::string out = ArrayHeader(items.size());
  for (const auto& item : items) out += Bulk(item);
  return out;
}

std::string EncodeCommand(const Command& args) { return Array(args); }

long long ParseReply(std::string_view data, Reply* reply) {
  if (data.empty()) return 0;
  const std::size_t eol = data.find("\r\n");
  if (eol == std::string_view::npos) return 0;
  const std::string_view line = data.substr(1, eol - 1);
  const auto header = static_cast<long long>(eol) + 2;
  switch (data[0]) {
    case '+':
      reply->type = Reply::Type::kSimple;
      reply->str.assign(line);
      return header;
    case '-':
      reply->type = Reply::Type::kError;
      reply->str.assign(line);
      return header;
    case ':': {
      long long n = 0;
      if (!ParseInt(line, &n)) return -1;
      reply->type = Reply::Type::kInteger;
      reply->integer = n;
      return header;
    }
    case '$': {
      long long len = 0;
      if (!ParseInt(line, &len)) return -1;
      if (len < 0) {
        reply->type = Reply::Type::kNil;
        return header;
      }
      const auto total = header + len + 2;
      if (static_cast<long long>(data.size()) < total) return 0;
      reply->type = Reply::Type::kBulk;
      reply->str.assign(
          data.substr(static_cast<std::size_t>(header), static_cast<std::size_t>(len)));
      return total;
    }
    case '*': {
      long long n = 0;
      if (!ParseInt(line, &n)) return -1;
      if (n < 0) {
        reply->type = Reply::Type::kNil;
        return header;
      }
      reply->type = Reply::Type::kArray;
      reply->elements.clear();
      long long used = header;
      for (long long i = 0; i < n; ++i) {
        Reply child;
        const long long got = ParseReply(data.substr(static_cast<std::size_t>(used)), &child);
        if (got <= 0) return got;
        used += got;
        reply->elements.push_back(std::move(child));
      }
      return used;
    }
    default:
      return -1;
  }
}

}  // namespace stratakv::resp
