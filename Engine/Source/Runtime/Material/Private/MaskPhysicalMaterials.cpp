#include <Core/Assert.h>
#include <Material/MaskPhysicalMaterials.h>

namespace rocks {

const ObjectRef<PhysicalMaterial>&
MaskPhysicalMaterials::At(MaterialMaskColor color) const noexcept {
    switch (color) {
    case MaterialMaskColor::Red:
        return red;
    case MaterialMaskColor::Green:
        return green;
    case MaterialMaskColor::Blue:
        return blue;
    case MaterialMaskColor::Cyan:
        return cyan;
    case MaterialMaskColor::Magenta:
        return magenta;
    case MaterialMaskColor::Yellow:
        return yellow;
    case MaterialMaskColor::White:
        return white;
    case MaterialMaskColor::Black:
        return black;
    }

    ROCKS_ASSERT(false && "The mask color must be one of the eight colors");
    return red;
}

} // namespace rocks
