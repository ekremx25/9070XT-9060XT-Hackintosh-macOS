#include "modelist.hpp"
#include <cassert>
int main() {
    using namespace rdna4modes;
    const auto modes = list_x(3, sizes(2, 3, true));
    assert(modes.count == 28);
    for (unsigned i = 0; i < modes.count; ++i) {
        const auto id = modes.ids[i];
        assert(known_x(3, 6, id));
        const auto draw = draw_size(size_index(id));
        assert(draw.width <= largest_size().width && draw.height <= largest_size().height);
        for (unsigned j = 0; j < i; ++j) assert(id != modes.ids[j]);
    }
    assert(sizes(2, 3, false) == 0);
}
