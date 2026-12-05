// stratakv-bench: mide rendimiento de la base embebida (sin red).
//
//   stratakv-bench --num 1000000 --value-size 100
//                  --benchmarks fillrandom,readrandom,readmissing,readseq
//                  --csv resultados.csv

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "stratakv/db.h"

namespace {

using Clock = std::chrono::steady_clock;

struct Config {
  std::filesystem::path dir = std::filesystem::temp_directory_path() / "stratakv-bench";
  std::uint64_t num = 200000;
  std::size_t value_size = 100;
  int threads = 1;
  bool sync = false;
  std::size_t cache_mb = 64;
  std::vector<std::string> benchmarks = {"fillseq", "fillrandom",  "overwrite", "readrandom",
                                         "readhot", "readmissing", "readseq"};
  std::string csv;
};

struct Result {
  std::string name;
  std::uint64_t ops = 0;
  double seconds = 0;
  std::uint64_t bytes = 0;
  std::vector<double> latencies_us;  // muestra por operación

  [[nodiscard]] double Percentile(double p) const {
    if (latencies_us.empty()) return 0;
    const auto idx = static_cast<std::size_t>(p * static_cast<double>(latencies_us.size() - 1));
    return latencies_us[idx];
  }
};

std::string Key(std::uint64_t i) {
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%016llu", static_cast<unsigned long long>(i));
  return buf;
}

// Valor pseudoaleatorio pero comprimible a la mitad, como datos reales.
std::string MakeValue(std::mt19937_64& rng, std::size_t size) {
  std::string v(size, ' ');
  for (std::size_t i = 0; i < size / 2; ++i) v[i] = static_cast<char>('a' + rng() % 26);
  return v;
}

class Bench {
 public:
  explicit Bench(Config cfg) : cfg_(std::move(cfg)) {}

  int Run() {
    std::printf("stratakv-bench  claves: %llu  valor: %zu B  hilos de lectura: %d  sync: %s\n",
                static_cast<unsigned long long>(cfg_.num), cfg_.value_size, cfg_.threads,
                cfg_.sync ? "sí" : "no");
    std::printf("%-12s %12s %10s %10s %10s %10s %10s\n", "prueba", "ops/s", "MB/s", "prom µs",
                "p50 µs", "p99 µs", "p99.9 µs");
    for (const auto& name : cfg_.benchmarks) {
      Result r;
      r.name = name;
      if (name == "fillseq") {
        Fresh();
        Fill(&r, false);
      } else if (name == "fillrandom") {
        Fresh();
        Fill(&r, true);
      } else if (name == "overwrite") {
        Ensure();
        Fill(&r, true);
      } else if (name == "readrandom") {
        Ensure();
        Read(&r, cfg_.num, false);
      } else if (name == "readhot") {
        Ensure();
        Read(&r, std::max<std::uint64_t>(cfg_.num / 100, 1), false);
      } else if (name == "readmissing") {
        Ensure();
        Read(&r, cfg_.num, true);
      } else if (name == "readseq") {
        Ensure();
        Scan(&r);
      } else {
        std::fprintf(stderr, "prueba desconocida: %s\n", name.c_str());
        return 2;
      }
      Print(r);
      results_.push_back(std::move(r));
    }
    PrintSummary();
    if (!cfg_.csv.empty()) WriteCsv();
    db_.reset();
    std::error_code ec;
    std::filesystem::remove_all(cfg_.dir, ec);
    return 0;
  }

 private:
  void Fresh() {
    db_.reset();
    std::error_code ec;
    std::filesystem::remove_all(cfg_.dir, ec);
    Open();
    filled_ = false;
  }

  void Ensure() {
    if (!db_) Open();
    if (!filled_) {
      Result ignored;
      Fill(&ignored, true);
    }
  }

  void Open() {
    stratakv::Options o;
    o.block_cache_bytes = cfg_.cache_mb << 20;
    if (auto s = stratakv::DB::Open(o, cfg_.dir, &db_); !s.ok()) {
      std::fprintf(stderr, "no se pudo abrir la base: %s\n", s.ToString().c_str());
      std::exit(1);
    }
  }

  void Fill(Result* r, bool random) {
    std::mt19937_64 rng(301);
    std::vector<std::uint64_t> order(cfg_.num);
    std::iota(order.begin(), order.end(), 0);
    if (random) std::shuffle(order.begin(), order.end(), rng);
    stratakv::WriteOptions wo;
    wo.sync = cfg_.sync;
    r->latencies_us.reserve(cfg_.num);
    const auto start = Clock::now();
    for (const auto i : order) {
      const std::string k = Key(i);
      const std::string v = MakeValue(rng, cfg_.value_size);
      const auto t0 = Clock::now();
      if (auto s = db_->Put(wo, k, v); !s.ok()) {
        std::fprintf(stderr, "error al escribir: %s\n", s.ToString().c_str());
        std::exit(1);
      }
      r->latencies_us.push_back(
          std::chrono::duration<double, std::micro>(Clock::now() - t0).count());
      r->bytes += k.size() + v.size();
    }
    // El costo de vaciar la memtable y compactar es parte de escribir.
    (void)db_->Flush();
    r->seconds = std::chrono::duration<double>(Clock::now() - start).count();
    r->ops = cfg_.num;
    std::sort(r->latencies_us.begin(), r->latencies_us.end());
    filled_ = true;
  }

  void Read(Result* r, std::uint64_t key_space, bool missing) {
    const int threads = std::max(1, cfg_.threads);
    const std::uint64_t per_thread = cfg_.num / static_cast<std::uint64_t>(threads);
    std::vector<std::vector<double>> lat(static_cast<std::size_t>(threads));
    std::vector<std::uint64_t> bytes(static_cast<std::size_t>(threads), 0);
    std::vector<std::uint64_t> found(static_cast<std::size_t>(threads), 0);
    const auto start = Clock::now();
    std::vector<std::thread> pool;
    pool.reserve(static_cast<std::size_t>(threads));
    for (int t = 0; t < threads; ++t) {
      pool.emplace_back([&, t] {
        std::mt19937_64 rng(1000 + static_cast<std::uint64_t>(t));
        auto& l = lat[static_cast<std::size_t>(t)];
        l.reserve(per_thread);
        std::string value;
        for (std::uint64_t i = 0; i < per_thread; ++i) {
          const std::uint64_t n = rng() % key_space;
          const std::string k = missing ? Key(n) + "x" : Key(n);
          const auto t0 = Clock::now();
          const auto s = db_->Get(stratakv::ReadOptions{}, k, &value);
          l.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t0).count());
          if (s.ok()) {
            ++found[static_cast<std::size_t>(t)];
            bytes[static_cast<std::size_t>(t)] += k.size() + value.size();
          }
        }
      });
    }
    for (auto& th : pool) th.join();
    r->seconds = std::chrono::duration<double>(Clock::now() - start).count();
    for (int t = 0; t < threads; ++t) {
      const auto i = static_cast<std::size_t>(t);
      r->latencies_us.insert(r->latencies_us.end(), lat[i].begin(), lat[i].end());
      r->bytes += bytes[i];
      r->ops += per_thread;
    }
    std::sort(r->latencies_us.begin(), r->latencies_us.end());
    const std::uint64_t hits = std::accumulate(found.begin(), found.end(), std::uint64_t{0});
    if (!missing && hits != r->ops) {
      std::fprintf(stderr, "aviso: %llu de %llu lecturas no encontraron la clave\n",
                   static_cast<unsigned long long>(r->ops - hits),
                   static_cast<unsigned long long>(r->ops));
    }
  }

  void Scan(Result* r) {
    stratakv::ReadOptions ro;
    ro.fill_cache = false;
    const auto start = Clock::now();
    auto it = db_->NewIterator(ro);
    for (it->SeekToFirst(); it->Valid(); it->Next()) {
      r->bytes += it->key().size() + it->value().size();
      ++r->ops;
    }
    r->seconds = std::chrono::duration<double>(Clock::now() - start).count();
  }

  static void Print(const Result& r) {
    const double ops = static_cast<double>(r.ops) / r.seconds;
    const double mbs = static_cast<double>(r.bytes) / r.seconds / (1 << 20);
    const double avg = r.latencies_us.empty()
                           ? r.seconds * 1e6 / static_cast<double>(r.ops)
                           : std::accumulate(r.latencies_us.begin(), r.latencies_us.end(), 0.0) /
                                 static_cast<double>(r.latencies_us.size());
    if (r.latencies_us.empty()) {  // recorridos: no se mide cada paso
      std::printf("%-12s %12.0f %10.1f %10.2f %10s %10s %10s\n", r.name.c_str(), ops, mbs, avg, "-",
                  "-", "-");
    } else {
      std::printf("%-12s %12.0f %10.1f %10.2f %10.2f %10.2f %10.2f\n", r.name.c_str(), ops, mbs,
                  avg, r.Percentile(0.5), r.Percentile(0.99), r.Percentile(0.999));
    }
    std::fflush(stdout);
  }

  void PrintSummary() {
    if (!db_) return;
    const auto s = db_->GetStats();
    std::printf(
        "\namplificación de escritura: %.2f  (WAL %.1f MB, flush %.1f MB, compactación %.1f MB)\n",
        s.WriteAmplification(), static_cast<double>(s.wal_bytes_written) / (1 << 20),
        static_cast<double>(s.flush_bytes_written) / (1 << 20),
        static_cast<double>(s.compaction_bytes_written) / (1 << 20));
    const auto lookups = s.block_cache_hits + s.block_cache_misses;
    std::printf("caché de bloques: %.1f %% de aciertos  ·  lecturas evitadas por Bloom: %llu\n",
                lookups == 0 ? 0.0
                             : 100.0 * static_cast<double>(s.block_cache_hits) /
                                   static_cast<double>(lookups),
                static_cast<unsigned long long>(s.bloom_negatives));
    std::printf("niveles:");
    for (int l = 0; l < stratakv::kNumLevels; ++l) {
      const auto i = static_cast<std::size_t>(l);
      if (s.files_per_level[i] == 0) continue;
      std::printf("  L%d=%d archivos/%.1f MB", l, s.files_per_level[i],
                  static_cast<double>(s.bytes_per_level[i]) / (1 << 20));
    }
    std::printf("\n");
  }

  void WriteCsv() {
    std::ofstream f(cfg_.csv);
    f << "prueba,ops_por_s,mb_por_s,p50_us,p99_us,p999_us\n";
    for (const auto& r : results_) {
      f << r.name << ',' << static_cast<double>(r.ops) / r.seconds << ','
        << static_cast<double>(r.bytes) / r.seconds / (1 << 20) << ',' << r.Percentile(0.5) << ','
        << r.Percentile(0.99) << ',' << r.Percentile(0.999) << '\n';
    }
    std::printf("resultados guardados en %s\n", cfg_.csv.c_str());
  }

  Config cfg_;
  std::unique_ptr<stratakv::DB> db_;
  bool filled_ = false;
  std::vector<Result> results_;
};

std::vector<std::string> SplitCsv(const std::string& s) {
  std::vector<std::string> out;
  std::stringstream ss(s);
  std::string item;
  while (std::getline(ss, item, ',')) {
    if (!item.empty()) out.push_back(item);
  }
  return out;
}

}  // namespace

int main(int argc, char** argv) {
  Config cfg;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "falta el valor de %s\n", arg.c_str());
        std::exit(2);
      }
      return argv[++i];
    };
    if (arg == "--num")
      cfg.num = std::stoull(next());
    else if (arg == "--value-size")
      cfg.value_size = std::stoul(next());
    else if (arg == "--threads")
      cfg.threads = std::stoi(next());
    else if (arg == "--sync")
      cfg.sync = true;
    else if (arg == "--cache-mb")
      cfg.cache_mb = std::stoul(next());
    else if (arg == "--dir")
      cfg.dir = next();
    else if (arg == "--benchmarks")
      cfg.benchmarks = SplitCsv(next());
    else if (arg == "--csv")
      cfg.csv = next();
    else {
      std::fprintf(stderr,
                   "Uso: stratakv-bench [--num N] [--value-size B] [--threads T] [--sync]\n"
                   "                    [--cache-mb M] [--dir RUTA] [--csv ARCHIVO]\n"
                   "                    [--benchmarks fillseq,fillrandom,overwrite,readrandom,\n"
                   "                                  readhot,readmissing,readseq]\n");
      return arg == "--help" ? 0 : 2;
    }
  }
  return Bench(std::move(cfg)).Run();
}
