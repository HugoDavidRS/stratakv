# Registro de cambios

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
el proyecto usa [versionado semántico](https://semver.org/lang/es/).

## [1.0.0] - 2026-12-05

### Añadido
- Imagen de Docker con usuario sin privilegios y volumen en `/data`.
- Binarios para Linux, Windows y macOS en cada release.
- Documento de diseño con los formatos en disco (`docs/diseno.md`).
- CI con análisis estático, cobertura y prueba de humo de la imagen con `redis-cli`.

## [0.4.0] - 2026-12-05

### Añadido
- Servidor TCP con protocolo RESP2, compatible con `redis-cli` y `redis-benchmark`.
- Comandos `PING`, `ECHO`, `GET`, `SET`, `DEL`, `EXISTS`, `MGET`, `MSET`, `RANGE`,
  `INFO`, `STRATA.FLUSH`, `COMMAND` y `QUIT`, con *pipelining*.
- Cliente interactivo `stratakv-cli`.

## [0.3.0] - 2026-12-05

### Añadido
- Motor completo: `DB::Open`, `Put`, `Delete`, `Write`, `Get`, iteradores y `Flush`.
- Flush en segundo plano, compactación por niveles y control de escrituras.
- MANIFEST atómico, recuperación ante caídas y bloqueo del directorio.
- `stratakv-bench` y gráfica de resultados.

## [0.2.0] - 2026-12-05

### Añadido
- SSTables con bloques de prefijos comprimidos, índice, filtro de Bloom y CRC.
- Caché de bloques LRU particionada.
- Iterador de mezcla para combinar varias fuentes ordenadas.

## [0.1.0] - 2026-12-05

### Añadido
- Codificación binaria, CRC32C, arena de memoria y archivos multiplataforma.
- Memtable sobre skiplist concurrente.
- Registro de escritura anticipada (WAL) con detección de colas dañadas.
- Lotes de escritura atómicos.

[1.0.0]: https://github.com/HugoDavidRS/stratakv/compare/v0.4.0...v1.0.0
[0.4.0]: https://github.com/HugoDavidRS/stratakv/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/HugoDavidRS/stratakv/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/HugoDavidRS/stratakv/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/HugoDavidRS/stratakv/releases/tag/v0.1.0
