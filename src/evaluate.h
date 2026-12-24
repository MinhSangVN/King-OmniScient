#pragma once
#include "position.h"
namespace omni {
// Hand-written evaluation. Used to bootstrap generation 0 of the NNUE pipeline and as a
// fallback when no network is loaded. Side-to-move relative.
int classical_eval(const Position& pos);
}
