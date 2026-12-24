#pragma once
#include <string>
#include <vector>
#include "type.h"

// The shapes behind type::Symbol. Each symbol is centred on 0,0 in hundredths of the text size, y down.
namespace som::icons {

struct Op {
  enum Kind { Fill, Stroke, Erase, EraseFill } kind;
  std::string path;  // as in SVG
  float width = 1;   // Stroke, Erase: of the weight's own line
  float round = 0;   // Fill: how far its edges are pushed out, round at the corners
};
const std::vector<Op>& Ops(type::Icon icon);

} // namespace som::icons
