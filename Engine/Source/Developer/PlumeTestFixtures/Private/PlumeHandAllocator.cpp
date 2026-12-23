#include <PlumeTestFixtures/PlumeHandSystem.h>

#include <Core/Memory/SystemAllocator.h>

namespace rocks::plume_hand_test {

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

} // namespace rocks::plume_hand_test
