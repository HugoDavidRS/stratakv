# stratakv

Motor de almacenamiento clave-valor escrito desde cero en C++20, basado en un
**árbol LSM** (Log-Structured Merge-tree), la misma familia de diseño que usan
LevelDB y RocksDB.

> Proyecto en desarrollo. Esta versión incluye solo las piezas marcadas abajo.

## Estado

- [x] Codificación binaria, CRC32C y archivos multiplataforma
- [x] Memtable sobre skiplist concurrente
- [x] Registro de escritura anticipada (WAL) y lotes atómicos
- [x] SSTables con filtro de Bloom y caché de bloques
- [x] Motor completo: flush, compactación por niveles y recuperación
- [x] Benchmarks
- [x] Servidor compatible con redis-cli (RESP2)

## Compilar y probar

Requisitos: CMake 3.25+, Ninja y un compilador con C++20 (GCC 11+, Clang 14+ o
MSVC 2022).

```powershell
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

## Uso como biblioteca

```cpp
#include "stratakv/db.h"

stratakv::Options options;
options.create_if_missing = true;
std::unique_ptr<stratakv::DB> db;
auto s = stratakv::DB::Open(options, "datos", &db);
s = db->Put({}, "clave", "valor");
std::string valor;
s = db->Get({}, "clave", &valor);
```

## Rendimiento

![Gráfica de rendimiento](docs/img/rendimiento.png)

1 000 000 de claves de 16 B con valores de 100 B, un hilo. Linux x86-64,
4 vCPU, GCC 13, Release. Detalle en [docs/bench/salida.txt](docs/bench/salida.txt).

## Servidor

```powershell
.\build\debug\tools\stratakv-server --dir datos --port 6380
.\build\debug\tools\stratakv-cli
```

También funciona con `redis-cli -p 6380`.

## Licencia

[MIT](LICENSE)
