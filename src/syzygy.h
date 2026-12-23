// OmniScient - Syzygy tablebase access (through the Fathom library in third_party/).
#pragma once
#include <string>
#include <vector>
#include "position.h"
namespace omni {
struct RootMove;
namespace syzygy {
extern int Largest;  // number of men covered by the files found, 0 when disabled
bool init(const std::string& path);
bool probe_wdl(const Position& p, int& wdl);  // -2 loss .. 2 win, side to move
// If the root is a tablebase position keep only moves that preserve its value, and among
// winning moves only those that make the fastest progress to the next zeroing move.
bool filter_root(const Position& p, std::vector<RootMove>& moves);
}  // namespace syzygy
}  // namespace omni
