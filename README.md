# stratakv

Motor de almacenamiento clave-valor escrito desde cero en C++20, basado en un
**árbol LSM** (Log-Structured Merge-tree), la misma familia de diseño que usan
LevelDB y RocksDB.

> Proyecto en desarrollo. Esta versión incluye solo las piezas marcadas abajo.

## Estado

- [x] Codificación binaria, CRC32C y archivos multiplataforma
- [x] Memtable sobre skiplist concurrente
- [x] Registro de escritura anticipada (WAL) y lotes atómicos
- [ ] SSTables con filtro de Bloom y caché de bloques
- [ ] Motor completo: flush, compactación por niveles y recuperación
- [ ] Benchmarks
- [ ] Servidor compatible con redis-cli (RESP2)

## Compilar y probar

Requisitos: CMake 3.25+, Ninja y un compilador con C++20 (GCC 11+, Clang 14+ o
MSVC 2022).

```powershell
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

## Licencia

[MIT](LICENSE)
