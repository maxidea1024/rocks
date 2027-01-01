#include <Foliage/Cells/FoliageEditBlock.h>

namespace rocks {

usize FoliageEditBlock::Find(uint32 id) const noexcept {
    usize first = 0;
    usize last = instances.Size();
    while (first < last) {
        const usize middle = first + (last - first) / 2;
        if (instances[middle].id < id) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    return first < instances.Size() && instances[first].id == id ? first : instances.Size();
}

} // namespace rocks
