// stratakv-server: expone una base stratakv por TCP con el protocolo de Redis.
//
//   stratakv-server --dir datos --port 6380

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include "server/server.h"
#include "stratakv/db.h"

namespace {

std::atomic<bool> g_stop{false};

void HandleSignal(int /*sig*/) { g_stop = true; }

void Usage() {
  std::printf(
      "Uso: stratakv-server [opciones]\n"
      "  --dir RUTA          directorio de la base (por defecto: ./stratakv-data)\n"
      "  --host DIRECCION    interfaz donde escuchar (por defecto: 127.0.0.1)\n"
      "  --port PUERTO       puerto TCP (por defecto: 6380)\n"
      "  --sync              fsync del WAL en cada escritura (más lento, más seguro)\n"
      "  --memtable-mb N     tamaño de la memtable en MB (por defecto: 4)\n"
      "  --cache-mb N        caché de bloques en MB (por defecto: 64)\n"
      "  --max-clients N     conexiones simultáneas (por defecto: 256)\n");
}

bool ParseUnsigned(const char* s, unsigned long* out) {
  char* end = nullptr;
  *out = std::strtoul(s, &end, 10);
  return end != s && *end == '\0';
}

}  // namespace

int main(int argc, char** argv) {
  std::string dir = "stratakv-data";
  stratakv::server::ServerOptions server_options;
  stratakv::Options db_options;
  db_options.block_cache_bytes = 64u << 20;

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto value = [&]() -> const char* {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "falta el valor de %s\n", arg.c_str());
        std::exit(2);
      }
      return argv[++i];
    };
    unsigned long n = 0;
    if (arg == "--dir") {
      dir = value();
    } else if (arg == "--host") {
      server_options.host = value();
    } else if (arg == "--port" && ParseUnsigned(value(), &n) && n <= 65535) {
      server_options.port = static_cast<std::uint16_t>(n);
    } else if (arg == "--sync") {
      server_options.sync_writes = true;
    } else if (arg == "--memtable-mb" && ParseUnsigned(value(), &n) && n > 0) {
      db_options.memtable_bytes = n << 20;
    } else if (arg == "--cache-mb" && ParseUnsigned(value(), &n)) {
      db_options.block_cache_bytes = n << 20;
    } else if (arg == "--max-clients" && ParseUnsigned(value(), &n) && n > 0) {
      server_options.max_connections = n;
    } else if (arg == "--help" || arg == "-h") {
      Usage();
      return 0;
    } else {
      std::fprintf(stderr, "opción inválida: %s\n\n", arg.c_str());
      Usage();
      return 2;
    }
  }

  std::unique_ptr<stratakv::DB> db;
  if (const auto s = stratakv::DB::Open(db_options, dir, &db); !s.ok()) {
    std::fprintf(stderr, "no se pudo abrir la base: %s\n", s.ToString().c_str());
    return 1;
  }

  stratakv::server::Server server(db.get(), server_options);
  if (const auto s = server.Start(); !s.ok()) {
    std::fprintf(stderr, "no se pudo iniciar el servidor: %s\n", s.ToString().c_str());
    return 1;
  }

  std::signal(SIGINT, HandleSignal);
  std::signal(SIGTERM, HandleSignal);

  const auto stats = db->GetStats();
  int files = 0;
  for (const int f : stats.files_per_level) files += f;
  std::printf("stratakv " STRATAKV_VERSION " escuchando en %s:%u\n", server_options.host.c_str(),
              server.port());
  std::printf("  datos: %s (%d SSTables)\n", dir.c_str(), files);
  std::printf("  WAL: %s\n", server_options.sync_writes ? "fsync en cada escritura"
                                                        : "sin fsync por escritura (usa --sync)");
  std::printf("  Ctrl+C para detener\n");
  std::fflush(stdout);

  while (!g_stop) std::this_thread::sleep_for(std::chrono::milliseconds(100));

  std::printf("\ncerrando: esperando a los clientes y guardando el estado...\n");
  server.Stop();
  db.reset();
  std::printf("listo.\n");
  return 0;
}
