#include "LocalizationInternal.h"
#include <Core/Memory/BinnedAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextAllocatorOverride.h>

namespace rocks::detail {

namespace {

// 문구 allocator가 예약하는 주소 범위다. 주소만 잡고 commit하지 않는다. 넘치는 요청은 상위
// allocator로 간다(BinnedAllocator 계약).
constexpr usize TextReserveBytes = usize{256} << 20;

// 기본 문구 allocator의 앞단이다. 할당 실패를 Fatal로 바꾼다(Docs/Design/Localization 4.8절 —
// 문구 노드는 작고 수명이 길어 실패를 화면 문구까지 끌고 갈 자리가 없다).
class FatalOnFailureAllocator final : public Allocator {
public:
    explicit FatalOnFailureAllocator(Allocator& backing) noexcept : backing_(backing) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        auto allocated = backing_.Allocate(bytes, alignment, tag);
        if (!allocated) {
            platform::Fatal("Out of memory in the text allocator");
        }

        return allocated;
    }

    Result<void> Deallocate(void* address) noexcept override {
        return backing_.Deallocate(address);
    }

    void TrimMemory() noexcept override {
        backing_.TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        backing_.MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        backing_.MarkThreadActive();
    }

private:
    Allocator& backing_;
};

// 문구 allocator 세 겹을 정적 저장소에 만든다. 소멸자를 부르지 않는다 — 프로세스 끝까지 살아야
// 하고(정적 소멸 순서와 무관하게 다른 정적 객체의 Text가 끝까지 해제될 수 있도록), 남은 노드가
// 있어도 Fatal이 나지 않게 한다.
struct TextAllocatorStorage {
    TextAllocatorStorage() noexcept {
        auto* system = InitializeAt<SystemAllocator>(systemBytes);
        BinnedAllocatorConfig config;
        config.reserveBytes = TextReserveBytes;
        auto* binned = InitializeAt<BinnedAllocator>(binnedBytes, *system, config);
        facade = InitializeAt<FatalOnFailureAllocator>(facadeBytes, *binned);
    }

    alignas(SystemAllocator) unsigned char systemBytes[sizeof(SystemAllocator)];
    alignas(BinnedAllocator) unsigned char binnedBytes[sizeof(BinnedAllocator)];
    alignas(FatalOnFailureAllocator) unsigned char facadeBytes[sizeof(FatalOnFailureAllocator)];
    FatalOnFailureAllocator* facade = nullptr;
};

thread_local constinit Allocator* textAllocatorOverride = nullptr;

} // namespace

Allocator& CurrentTextAllocator() noexcept {
    if (textAllocatorOverride) {
        return *textAllocatorOverride;
    }

    static TextAllocatorStorage storage;
    return *storage.facade;
}

} // namespace rocks::detail

namespace rocks {

ScopedTextAllocatorOverride::ScopedTextAllocatorOverride(Allocator& allocator) noexcept
    : previous_(detail::textAllocatorOverride) {
    detail::textAllocatorOverride = &allocator;
}

ScopedTextAllocatorOverride::~ScopedTextAllocatorOverride() noexcept {
    detail::textAllocatorOverride = previous_;
}

} // namespace rocks
