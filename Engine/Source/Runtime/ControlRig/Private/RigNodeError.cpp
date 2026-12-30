#include <ControlRig/RigNodeError.h>

namespace rocks {

const char* DescribeRigNodeError(RigNodeError error) noexcept {
    switch (error) {
    case RigNodeError::MissingElement:
        return "the rig has no such item";
    case RigNodeError::WrongElementKind:
        return "the item is of another kind";
    case RigNodeError::NotFinite:
        return "a value is not finite";
    case RigNodeError::IndexOutOfRange:
        return "the index is outside the array";
    case RigNodeError::NotAllowed:
        return "this works only in the construction event";
    case RigNodeError::ParentCycle:
        return "the parent follows this item";
    case RigNodeError::LimitExceeded:
        return "a limit is reached";
    case RigNodeError::OutOfMemory:
        return "out of memory";
    case RigNodeError::InvalidValue:
        return "a value cannot be used";
    }

    return "";
}

} // namespace rocks
