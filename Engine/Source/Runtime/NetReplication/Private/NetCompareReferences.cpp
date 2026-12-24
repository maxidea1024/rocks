#include "NetCompareReferences.h"

namespace rocks::net {

NetObjectReference NetCompareReferences::FindObject(ObjectHandle object) noexcept {
    static_assert(sizeof(object.slot) == sizeof(uint32) &&
                      sizeof(object.generation) == sizeof(uint32),
                  "a reference state holds the whole handle");
    NetObjectReference reference;
    reference.object.value = object.slot;
    reference.part = object.generation;
    return reference;
}

} // namespace rocks::net
