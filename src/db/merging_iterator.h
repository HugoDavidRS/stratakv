#pragma once

#include <memory>
#include <vector>

#include "db/format.h"

namespace stratakv {

// Une varios iteradores ordenados en uno solo, también ordenado.
//
// `children` va de la fuente más nueva a la más vieja (memtable, memtable
// inmutable, L0 del más nuevo al más viejo, L1, L2...). Si varias fuentes
// tienen la misma clave, gana la más nueva y las demás se saltan: así una
// lápida en L0 tapa el valor viejo que sigue en L3.
//
// Usa un montículo mínimo con desempate por antigüedad, así que Next cuesta
// O(log k) por entrada con k fuentes.
std::unique_ptr<InternalIterator> NewMergingIterator(
    std::vector<std::unique_ptr<InternalIterator>> children);

}  // namespace stratakv
