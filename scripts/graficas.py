"""Genera docs/img/rendimiento.png a partir del CSV de stratakv-bench.

Uso:
    python scripts/graficas.py docs/bench/resultados.csv docs/img/rendimiento.png
"""

import csv
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

BAR = "#257de0"
TEXT = "#191919"
MUTED = "#666666"
GRID = "#e6e6e6"

ESCRITURAS = [("fillseq", "Secuencial"), ("fillrandom", "Aleatoria"), ("overwrite", "Sobrescritura")]
LECTURAS = [
    ("readrandom", "Aleatoria"),
    ("readhot", "Claves calientes (1 %)"),
    ("readmissing", "Clave ausente"),
]


def leer(ruta):
    with open(ruta, newline="", encoding="utf-8") as f:
        return {fila["prueba"]: fila for fila in csv.DictReader(f)}


def panel(ax, datos, filas, titulo):
    etiquetas = [nombre for _, nombre in filas]
    valores = [float(datos[clave]["ops_por_s"]) / 1000 for clave, _ in filas]
    p99 = [float(datos[clave]["p99_us"]) for clave, _ in filas]
    y = range(len(filas))
    ax.barh(y, valores, height=0.55, color=BAR, edgecolor="white", linewidth=2)
    ax.set_yticks(list(y), etiquetas, color=TEXT, fontsize=11)
    ax.invert_yaxis()
    ax.set_title(titulo, loc="left", color=TEXT, fontsize=13, fontweight="bold", pad=10)
    tope = max(valores)
    for i, (v, lat) in enumerate(zip(valores, p99)):
        ax.text(v + tope * 0.02, i, f"{v:,.0f} mil ops/s  ·  p99 {lat:.1f} µs".replace(",", " "),
                va="center", color=TEXT, fontsize=10)
    ax.set_xlim(0, tope * 1.75)
    ax.xaxis.grid(True, color=GRID, linewidth=1)
    ax.set_axisbelow(True)
    ax.tick_params(axis="x", colors=MUTED, labelsize=9)
    ax.tick_params(axis="y", length=0)
    for lado in ("top", "right", "left"):
        ax.spines[lado].set_visible(False)
    ax.spines["bottom"].set_color(GRID)
    ax.set_xlabel("miles de operaciones por segundo", color=MUTED, fontsize=9)


def main():
    entrada, salida = sys.argv[1], sys.argv[2]
    datos = leer(entrada)
    fig, (a, b) = plt.subplots(2, 1, figsize=(9, 5.6), dpi=150)
    fig.patch.set_facecolor("white")
    panel(a, datos, ESCRITURAS, "Escrituras (incluye flush y compactación)")
    panel(b, datos, LECTURAS, "Lecturas puntuales (1 hilo)")
    fig.text(0.01, 0.005, "1 000 000 de claves de 16 B con valores de 100 B. Linux x86-64, 4 vCPU, GCC 13, Release.",
             color=MUTED, fontsize=8.5)
    fig.tight_layout(rect=(0, 0.03, 1, 1), h_pad=2.2)
    fig.savefig(salida, facecolor="white")


if __name__ == "__main__":
    main()
