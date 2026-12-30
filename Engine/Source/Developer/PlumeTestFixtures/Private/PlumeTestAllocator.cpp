#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>

#include <Core/Memory/SystemAllocator.h>

namespace rocks::plume_compiler_test {

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

} // namespace rocks::plume_compiler_test
