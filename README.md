# stratakv

[![CI](https://github.com/HugoDavidRS/stratakv/actions/workflows/ci.yml/badge.svg)](https://github.com/HugoDavidRS/stratakv/actions/workflows/ci.yml)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C)
![CMake](https://img.shields.io/badge/CMake-3.25%2B-064F8C)
![Plataformas](https://img.shields.io/badge/plataformas-Linux%20%7C%20Windows%20%7C%20macOS-555)
[![Licencia: MIT](https://img.shields.io/badge/licencia-MIT-blue)](LICENSE)

Motor de almacenamiento clave-valor escrito desde cero en C++20, basado en un
**árbol LSM** (Log-Structured Merge-tree), la misma familia de diseño que usan
LevelDB, RocksDB y Cassandra. Se puede usar como biblioteca embebida o como
servidor TCP que habla el protocolo de Redis (RESP2), así que funciona con
`redis-cli` y `redis-benchmark` sin modificaciones.

El objetivo del proyecto es implementar y entender cada pieza de un motor de
almacenamiento real: registro de escritura anticipada (WAL), memtable
concurrente, SSTables con filtros de Bloom, compactación por niveles,
recuperación ante caídas y un servidor de red. No depende de ninguna biblioteca
externa; GoogleTest solo se usa para las pruebas.

![Servidor en ejecución](docs/img/servidor.png)

![Cliente interactivo](docs/img/cliente.png)

## Características

- **Escrituras durables.** Cada lote se registra en el WAL con CRC32C antes de
  aplicarse. Con `sync` activado se hace `fsync` en cada escritura; si el
  proceso se cae a mitad de un registro, la cola dañada se descarta al abrir.
- **Memtable sin bloqueos para lectores.** Skiplist con un escritor y muchos
  lectores (operaciones atómicas acquire/release) sobre un *arena* de memoria.
- **SSTables inmutables.** Bloques de 4 KB con compresión de prefijos y puntos
  de reinicio, índice de bloques, filtro de Bloom (10 bits por clave, ~1 % de
  falsos positivos) y suma de verificación por bloque.
- **Compactación por niveles** (7 niveles, L1 de 10 MB y x10 por nivel) en un
  hilo de fondo, con movimientos triviales, descarte seguro de lápidas y
  control de escrituras cuando L0 se satura.
- **Lecturas consistentes.** Números de secuencia por escritura: un iterador ve
  una foto fija de la base aunque haya escrituras y compactaciones en curso.
- **Caché de bloques LRU** particionada en 16 fragmentos para reducir la
  contención entre hilos.
- **MANIFEST atómico** (archivo temporal, `fsync`, `rename` y `fsync` del
  directorio) y archivo `LOCK` para impedir que dos procesos abran la misma base.
- **Servidor RESP2** con *pipelining*, límite de conexiones, comandos `GET`,
  `SET`, `DEL`, `EXISTS`, `MGET`, `MSET`, `RANGE`, `INFO` y más.
- **Multiplataforma.** Linux, Windows y macOS, con las llamadas nativas de cada
  sistema (`pread`/`ReadFile`, `fdatasync`/`F_FULLFSYNC`/`FlushFileBuffers`,
  `flock`/`CreateFileW` exclusivo).

## Inicio rápido

Requisitos: CMake 3.25 o superior, Ninja y un compilador con C++20 (GCC 11+,
Clang 14+ o MSVC 2022). En Windows, los comandos se ejecutan desde
*Developer PowerShell for VS 2022*.

```powershell
git clone https://github.com/HugoDavidRS/stratakv.git
cd stratakv
cmake --preset release
cmake --build --preset release
ctest --preset release
```

Levantar el servidor y conectarse:

```powershell
.\build\release\tools\stratakv-server --dir datos --port 6380
.\build\release\tools\stratakv-cli
```

```text
127.0.0.1:6380> SET usuario:1 Ana
OK
127.0.0.1:6380> MSET usuario:2 Luis usuario:3 Marta
OK
127.0.0.1:6380> RANGE usuario: usuario:~ LIMIT 10
1) "usuario:1"
2) "Ana"
...
```

`redis-cli -p 6380` funciona igual. También hay imagen de Docker:

```powershell
docker build -t stratakv .
docker run --rm -p 6380:6380 -v stratakv-datos:/data stratakv
```

### Como biblioteca

```cpp
#include "stratakv/db.h"

stratakv::Options options;
options.create_if_missing = true;

std::unique_ptr<stratakv::DB> db;
auto s = stratakv::DB::Open(options, "datos", &db);
if (!s.ok()) { /* s.ToString() describe el error */ }

s = db->Put({}, "sensor:7", "21.5");

std::string valor;
s = db->Get({}, "sensor:7", &valor);   // NotFound si no existe

stratakv::WriteBatch lote;              // varias operaciones, todas o ninguna
lote.Put("a", "1");
lote.Delete("b");
s = db->Write({.sync = true}, lote);

auto it = db->NewIterator({});
for (it->Seek("sensor:"); it->Valid() && it->key().starts_with("sensor:"); it->Next()) {
  // it->key(), it->value()
}
```

Con CMake basta `add_subdirectory(stratakv)` y
`target_link_libraries(mi_app PRIVATE stratakv::stratakv)`.

## Arquitectura

```mermaid
flowchart LR
    C[Cliente] -->|Put / Delete| W[WAL<br/>000012.log]
    W --> M[Memtable<br/>skiplist]
    M -->|llena| I[Memtable<br/>inmutable]
    I -->|flush en<br/>hilo de fondo| L0[(L0<br/>SSTables)]
    L0 -->|compactación| L1[(L1 · 10 MB)]
    L1 --> L2[(L2 · 100 MB)]
    L2 --> Ln[(... L6)]
    G[Get / Iterador] -.-> M
    G -.-> I
    G -.->|Bloom + caché<br/>de bloques| L0
    G -.-> L1
    MF[MANIFEST] --- L0
```

1. **Escritura.** El lote se serializa, se añade al WAL y después se inserta en
   la memtable. Las escrituras se serializan entre sí, pero el WAL y la
   inserción ocurren fuera del mutex de estado, así que las lecturas nunca
   esperan a un `fsync`.
2. **Flush.** Cuando la memtable llega a 4 MB pasa a ser inmutable, se abre un
   WAL nuevo y el hilo de fondo la vuelca como SSTable en L0.
3. **Compactación.** Si L0 tiene 4 archivos o un nivel supera su tamaño
   objetivo, se fusionan los archivos que se solapan con el siguiente nivel.
   Las versiones viejas de una clave y las lápidas que ya no ocultan nada se
   descartan.
4. **Lectura.** Se consulta la memtable, la inmutable y luego los niveles de
   arriba hacia abajo. El filtro de Bloom evita leer disco cuando la clave no
   está en un archivo.
5. **Versiones.** Cada cambio de archivos produce una `Version` inmutable. Los
   iteradores retienen la suya, y un SSTable se borra solo cuando ninguna
   versión lo referencia.

Los formatos binarios (WAL, bloques, SSTable, MANIFEST) están documentados en
[docs/diseno.md](docs/diseno.md).

## Garantías

| Situación | Comportamiento |
| --- | --- |
| Caída del proceso con `sync = false` | Se conserva todo lo que llegó al sistema operativo; nada se corrompe |
| Corte de energía con `sync = true` | Toda escritura confirmada sobrevive |
| Registro del WAL a medias | Se detecta por CRC y longitud, se descarta y se reporta en `INFO` |
| Bloque de SSTable corrupto | La lectura devuelve `Corruption`, nunca datos incorrectos |
| Dos procesos sobre el mismo directorio | El segundo recibe `IOError` por el archivo `LOCK` |
| Lecturas durante compactaciones | Ven siempre una foto consistente |

## Rendimiento

![Gráfica de rendimiento](docs/img/rendimiento.png)

| Prueba | ops/s | p50 | p99 |
| --- | ---: | ---: | ---: |
| Escritura secuencial | 609 400 | 0.7 µs | 2.3 µs |
| Escritura aleatoria | 275 543 | 0.9 µs | 2.7 µs |
| Sobrescritura | 209 033 | 0.9 µs | 3.4 µs |
| Lectura aleatoria | 202 066 | 3.1 µs | 10.7 µs |
| Lectura de claves calientes | 1 322 276 | 0.6 µs | 1.0 µs |
| Lectura de clave ausente | 2 015 759 | 0.3 µs | 2.6 µs |
| Recorrido secuencial | 5 354 621 | | |

Amplificación de escritura: **5.97**. Aciertos de caché: **70.2 %**.

Entorno: 1 000 000 de claves de 16 B con valores de 100 B, un hilo, sin
`fsync` por escritura. Linux x86-64, 4 vCPU, GCC 13, compilación Release.
La salida completa está en [docs/bench/salida.txt](docs/bench/salida.txt).
Son cifras de una máquina virtual compartida: sirven para comparar cambios del
propio motor, no para compararlo con otros productos.

Para reproducirlas:

```powershell
.\build\release\tools\stratakv-bench --num 1000000 --csv resultados.csv
python scripts/graficas.py resultados.csv rendimiento.png
```

A través de la red, `redis-benchmark -p 6380 -t set,get -P 16` da del orden de
385 000 `SET` y 1 150 000 `GET` por segundo en la misma máquina.

## Pruebas

![Pruebas en verde](docs/img/pruebas.png)

113 pruebas con GoogleTest:

- **Unitarias** para cada componente: codificación, CRC32C, skiplist, WAL,
  bloques, filtro de Bloom, SSTables, caché, MANIFEST y protocolo RESP.
- **Recuperación:** el WAL se corta en cualquier punto y se corrompe byte a
  byte; se simula una caída sin cierre ordenado, se reabre y se comprueba que
  no se pierde nada confirmado ni reaparece nada borrado.
- **Modelo:** miles de operaciones aleatorias (con cierres y reaperturas
  intermedias) contra un `std::map` de referencia, con cuatro semillas.
- **Concurrencia:** escritores y lectores simultáneos mientras corren flushes
  y compactaciones.
- **Servidor:** conexiones reales por TCP, *pipelining* y mensajes malformados.

La CI compila con GCC y Clang con advertencias como errores, ejecuta las
pruebas con AddressSanitizer + UndefinedBehaviorSanitizer y con
ThreadSanitizer, en Windows (MSVC) y macOS, revisa `clang-format` y
`clang-tidy`, mide la cobertura (94 % de líneas) y prueba la imagen de Docker
con `redis-cli`.

```powershell
cmake --preset asan     # o tsan, en Linux y macOS
cmake --build --preset asan
ctest --preset asan
```

## Decisiones de diseño

- **Un solo hilo de fondo** para flush y compactación. Es más simple de razonar
  y evita que dos compactaciones elijan archivos solapados; con un disco
  compartido rara vez se gana algo con más hilos.
- **Escrituras serializadas.** Un escritor a la vez mantiene el WAL en orden y
  permite que la memtable sea un skiplist sin bloqueos para los lectores.
- **Filtro de Bloom por tabla** y no por bloque: los archivos son de 2 MB, así
  que el filtro completo cabe en memoria y se resuelve con una sola consulta.
- **Un hilo por conexión** en el servidor. Alcanza para cientos de clientes y
  conserva el código del protocolo independiente del sistema operativo; un
  bucle de eventos con epoll/IOCP está en la hoja de ruta.
- **Sin compresión de bloques** todavía: el formato reserva un byte de tipo de
  compresión para añadir LZ4 o Zstd sin romper archivos existentes.

### Un error que encontraron las pruebas

Las pruebas de recuperación detectaron que, si una compactación terminaba
mientras había una memtable inmutable sin volcar, el MANIFEST registraba como
WAL vigente el más nuevo. Al cerrar y reabrir, el WAL de la memtable inmutable
ya no se reproducía y se perdían escrituras (o reaparecían claves borradas).
La corrección guarda el número del WAL de la memtable inmutable y lo usa en el
MANIFEST hasta que el flush termina; la prueba
`RecoveryTest.CerrarConMemtableInmutablePendienteNoPierdeDatos` cubre el caso.

## Limitaciones y hoja de ruta

- Sin compresión de bloques (LZ4/Zstd).
- Las instantáneas existen internamente, pero la API pública aún no las expone.
- Escrituras de varios hilos sin *group commit*: cada lote hace su propio
  `fsync` cuando `sync` está activado.
- El servidor no tiene autenticación ni TLS; está pensado para escuchar en
  `127.0.0.1` o detrás de una red privada.
- Sin replicación.

## Estructura

```text
include/stratakv/   API pública: DB, Options, WriteBatch, Iterator, Status
src/util/           codificación, CRC32C, arena, archivos multiplataforma
src/memtable/       skiplist y memtable
src/wal/            escritor y lector del WAL
src/table/          bloques, filtro de Bloom, SSTables, caché de bloques
src/db/             motor: versiones, MANIFEST, compactación, iteradores
src/server/         protocolo RESP2, sockets, comandos y servidor TCP
tools/              stratakv-server, stratakv-cli, stratakv-bench
tests/              pruebas con GoogleTest
docs/               diseño, benchmarks e imágenes
```

## Licencia

[MIT](LICENSE) © 2026 Hugo David Rosas Labra
