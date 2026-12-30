#include <Core/Memory/BinnedAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {

namespace {

// 네트워크 할당기가 예약하는 주소 범위다. 주소만 잡고 commit하지 않는다. 넘치는 요청은 상위
// 할당기로 간다(BinnedAllocator 계약).
constexpr usize NetReserveBytes = usize{256} << 20;

// 정적 저장소에 만들고 소멸자를 부르지 않는다. 정적 소멸 순서와 무관하게 다른 정적 객체의 네트워크
// 자료가 끝까지 해제될 수 있어야 한다.
struct NetAllocatorStorage {
    NetAllocatorStorage() noexcept {
        auto* system = InitializeAt<SystemAllocator>(systemBytes);
        BinnedAllocatorConfig config;
        config.reserveBytes = NetReserveBytes;
        binned = InitializeAt<BinnedAllocator>(binnedBytes, *system, config);
    }

    alignas(SystemAllocator) unsigned char systemBytes[sizeof(SystemAllocator)];
    alignas(BinnedAllocator) unsigned char binnedBytes[sizeof(BinnedAllocator)];
    BinnedAllocator* binned = nullptr;
};

NetAllocatorStorage& NetStorage() noexcept {
    static NetAllocatorStorage storage;
    return storage;
}

thread_local constinit Allocator* netAllocatorOverride = nullptr;

} // namespace

Allocator& NetAllocator() noexcept {
    if (netAllocatorOverride != nullptr) {
        return *netAllocatorOverride;
    }

    return *NetStorage().binned;
}

AllocationStats NetAllocationStats() noexcept {
    return NetStorage().binned->Stats();
}

ScopedNetAllocatorOverride::ScopedNetAllocatorOverride(Allocator& allocator) noexcept
    : previous_(netAllocatorOverride) {
    netAllocatorOverride = &allocator;
}

ScopedNetAllocatorOverride::~ScopedNetAllocatorOverride() noexcept {
    netAllocatorOverride = previous_;
}

} // namespace rocks::net
