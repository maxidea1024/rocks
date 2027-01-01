#include <Base/Compiler.h>
#include <Platform/MachineInfo.h>
#include <Platform/Memory.h>

#if ROCKS_ARCH_X64
#include <cpuid.h>
#endif

namespace rocks::platform {

usize ReadCpuName(char* buffer, usize capacity) noexcept {
#if ROCKS_ARCH_X64
    constexpr unsigned FirstLeaf = 0x80000002;
    constexpr unsigned LeafCount = 3;
    unsigned text[LeafCount * 4] = {};
    for (unsigned leaf = 0; leaf < LeafCount; ++leaf) {
        unsigned* const part = text + usize{leaf} * 4;
        if (__get_cpuid(FirstLeaf + leaf, &part[0], &part[1], &part[2], &part[3]) == 0) {
            return 0;
        }
    }

    // 앞뒤를 빈칸이나 NUL로 채운 이름이다.
    const char* const name = reinterpret_cast<const char*>(text);
    const auto isPadding = [](char letter) noexcept { return letter == ' ' || letter == '\0'; };
    usize begin = 0;
    usize end = 0;
    while (end < sizeof(text) && name[end] != '\0') {
        ++end;
    }

    while (begin < end && isPadding(name[begin])) {
        ++begin;
    }

    while (end > begin && isPadding(name[end - 1])) {
        --end;
    }

    const usize bytes = end - begin < capacity ? end - begin : capacity;
    MemoryCopy(buffer, name + begin, bytes);
    return bytes;
#else
    (void)buffer;
    (void)capacity;
    return 0;
#endif
}

} // namespace rocks::platform
