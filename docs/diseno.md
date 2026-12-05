# Diseño de stratakv

Este documento describe los formatos en disco y las reglas que mantienen la
base consistente. Todos los enteros de tamaño fijo se guardan en
*little-endian*; los `varint` usan la codificación de 7 bits por byte de
Protocol Buffers.

## Directorio de una base

```text
datos/
├── LOCK            bloqueo exclusivo del proceso dueño
├── MANIFEST        lista de SSTables por nivel y contadores
├── 000014.log      WAL de la memtable activa
├── 000013.log      WAL de la memtable inmutable (si hay flush pendiente)
├── 000009.sst      SSTables
└── 000012.sst
```

Los archivos se numeran con un solo contador (`next_file_number`), así que un
número identifica sin ambigüedad a un WAL o a un SSTable.

## WAL

Secuencia de registros, uno por lote de escritura:

| Campo | Tamaño | Descripción |
| --- | --- | --- |
| CRC32C enmascarado | 4 B | cubre el largo y los datos |
| largo | 4 B | bytes de datos |
| datos | largo | lote serializado (ver abajo) |

El CRC se *enmascara* (rotación más constante, como en LevelDB) para que un
CRC calculado sobre datos que a su vez contienen CRC no dé valores triviales.

Al abrir, el lector se detiene en el primer registro cuyo largo excede el fin
del archivo o cuyo CRC no coincide. Esa cola se descarta y sus bytes se
reportan en `recovered_dropped_bytes`. Un largo mayor a 256 MB se trata como
corrupción para no reservar memoria absurda.

### Lote (`WriteBatch`)

```text
secuencia (fijo64) | cantidad (fijo32) | operaciones...
operación = tipo (1 B: 1 valor, 0 lápida) | clave (varint largo + bytes) | [valor]
```

La secuencia del lote es la de su primera operación; cada operación siguiente
usa la siguiente secuencia.

## Memtable

Skiplist ordenado por clave de usuario ascendente y secuencia descendente.
Cada nodo guarda, en memoria del *arena*:

```text
varint largo_clave | clave | fijo64 etiqueta | varint largo_valor | valor
etiqueta = (secuencia << 8) | tipo
```

Un único escritor enlaza nodos con `store(release)`; los lectores recorren con
`load(acquire)` y nunca toman un bloqueo. La memtable no borra nodos: se
descarta entera cuando su contenido ya está en un SSTable.

## SSTable

```text
[bloque de datos 1]
...
[bloque de datos N]
[filtro de Bloom]
[bloque índice]
[pie de 40 bytes]
```

Cada bloque termina con un tráiler de 5 bytes: tipo de compresión (1 B, hoy
siempre 0) y CRC32C enmascarado (4 B) de bloque + tipo.

### Bloques de datos e índice

Compresión de prefijos con puntos de reinicio cada 16 entradas:

```text
entrada = varint compartido | varint no_compartido | varint largo_valor |
          sufijo de la clave | valor
final   = fijo32 desplazamiento de cada reinicio | fijo32 cantidad de reinicios
```

Una búsqueda hace búsqueda binaria sobre los reinicios y luego avanza de forma
lineal dentro del tramo. En los bloques de datos, el primer byte del valor es
el tipo de la entrada (valor o lápida). Un SSTable guarda a lo sumo una entrada
por clave: la más reciente que sobrevivió al flush o a la compactación.

El índice tiene una entrada por bloque de datos: la última clave del bloque y
su `BlockHandle` (`varint desplazamiento | varint tamaño`).

### Filtro de Bloom

Un filtro por tabla con 10 bits por clave y k = 6 funciones (≈ 1 % de
falsos positivos). Las k posiciones salen de un solo hash de 64 bits por doble
hashing: `h1 + i·h2`. El último byte del filtro guarda k. Un filtro vacío o
dañado responde "quizá está", de modo que un error nunca oculta datos.

### Pie

```text
fijo64 desplazamiento del filtro | fijo64 tamaño del filtro |
fijo64 desplazamiento del índice | fijo64 tamaño del índice |
fijo64 número mágico 0x53545241544b5631 ("STRATKV1")
```

## MANIFEST

Se reescribe completo en cada cambio (son pocos kilobytes):

```text
fijo64 mágico "STRATMF1" | varint next_file_number | varint last_sequence |
varint log_number |
por cada uno de los 7 niveles:
  compact_pointer (varint largo + bytes) | varint cantidad de archivos |
  por archivo: varint número | varint tamaño | varint entradas |
               clave mínima | clave máxima
fijo32 CRC32C enmascarado de todo lo anterior
```

Se escribe en `MANIFEST.tmp`, se hace `fsync`, se renombra sobre `MANIFEST` y
se hace `fsync` del directorio. Un MANIFEST con CRC incorrecto hace que
`Open` falle con `Corruption` en lugar de abrir una base incompleta.

`log_number` es el WAL más antiguo que todavía hay que reproducir. Mientras
existe una memtable inmutable sin volcar, ese número es el del WAL de la
inmutable, no el de la activa.

## Recuperación

1. Tomar `LOCK`; si otro proceso lo tiene, devolver `IOError`.
2. Leer `MANIFEST` (o crear una base vacía si se permite).
3. Borrar SSTables que no estén en el MANIFEST: son salidas de un flush o una
   compactación que no llegó a registrarse.
4. Reproducir, en orden, cada WAL con número >= `log_number` sobre una
   memtable nueva, volcándola a L0 cada vez que se llena.
5. Volcar lo que quede, guardar un MANIFEST nuevo, abrir un WAL nuevo y borrar
   los WAL ya reproducidos.

## Compactación

- **Disparadores.** L0 con 4 o más archivos, o un nivel *n* >= 1 cuyo tamaño
  supera `10 MB · 10^(n-1)`. Se elige el nivel con mayor puntaje
  (tamaño / objetivo).
- **Entradas.** En L0 se toman todos los archivos, porque pueden solaparse
  entre sí. En
  los demás niveles se toma el siguiente archivo después de `compact_pointer`
  (recorrido circular, para repartir el trabajo) y todos los del nivel
  siguiente que se solapan con él.
- **Movimiento trivial.** Si no hay solapamiento con el nivel siguiente, el
  archivo solo cambia de nivel en el MANIFEST.
- **Salida.** Se fusionan las entradas con un `MergingIterator` (montículo;
  ante claves iguales gana la fuente más nueva) y se cortan archivos de 2 MB.
  Las lápidas se descartan solo si ningún nivel más profundo que el destino
  se solapa con el rango compactado.
- **Escrituras.** Con 12 archivos en L0 las escrituras esperan a la
  compactación (`write_stalls`), para que las lecturas no se degraden sin
  límite.

## Versiones y borrado de archivos

Una `Version` es la lista inmutable de archivos por nivel. Cada archivo es un
`shared_ptr<FileMetaData>`; cuando una compactación lo reemplaza se marca
como obsoleto y el archivo físico se borra en el destructor de la última
referencia. Así un iterador abierto puede seguir leyendo un SSTable que ya no
forma parte de la versión actual.

## Concurrencia

| Recurso | Protección |
| --- | --- |
| Orden de escritores | `write_mu_` (un escritor a la vez) |
| Memtables, versión actual, estado de fondo | `mu_` |
| Inserción en la memtable y escritura del WAL | fuera de `mu_`; solo el escritor activo |
| Secuencia visible | `last_sequence_` atómica, publicada después de insertar |
| Lectores | toman referencias (`shared_ptr`) bajo `mu_` y leen sin bloqueo |
| Flush y compactación | un único hilo de fondo con `std::condition_variable` |

## Servidor

- Un hilo acepta conexiones con `poll`/`WSAPoll` (100 ms) para poder detenerse
  sin cerrar un socket que otro hilo está usando.
- Un hilo por cliente, hasta `--max-clients`; por encima se responde un error
  y se cierra.
- El analizador RESP es incremental: acepta comandos partidos en varios
  paquetes y varios comandos en un mismo paquete (*pipelining*). Limita el
  tamaño de cada argumento (64 MB), la cantidad de argumentos y el largo de
  un comando en línea (64 KB) para no agotar memoria con entradas maliciosas.
