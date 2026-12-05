# Registro de cambios

El formato sigue [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/) y
el proyecto usa [versionado semántico](https://semver.org/lang/es/).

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

[0.2.0]: https://github.com/HugoDavidRS/stratakv/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/HugoDavidRS/stratakv/releases/tag/v0.1.0
