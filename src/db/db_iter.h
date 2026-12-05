#pragma once

#include <memory>
#include <vector>

#include "db/format.h"
#include "stratakv/iterator.h"

namespace stratakv {

// Convierte el iterador interno (con lápidas) en el iterador público: salta
// las claves borradas. `keep_alive` retiene lo que el iterador necesita
// (memtables, versión) mientras exista.
std::unique_ptr<Iterator> NewDBIterator(std::unique_ptr<InternalIterator> internal,
                                        std::vector<std::shared_ptr<const void>> keep_alive);

}  // namespace stratakv
