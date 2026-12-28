// df-lighting: lets a fort of any civilisation make and build the lights. Core
// thread only.
#pragma once

namespace DFHack {
class color_ostream;
}

namespace permissions {

// Cheap to call every frame: the work is done once per loaded fort.
void update(DFHack::color_ostream &out);

// Call when the map unloads.
void reset();

} // namespace permissions
