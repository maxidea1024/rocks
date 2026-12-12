#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <GameplayTasks/GameplayTaskAllocator.h>

namespace rocks {

namespace {

// 기본 task allocator를 정적 저장소에 만든다. 소멸자를 부르지 않는다 — 다른 정적 객체가 쥔 task가
// 정적 소멸 순서와 무관하게 끝까지 풀릴 수 있어야 한다.
struct GameplayTaskAllocatorStorage {
    GameplayTaskAllocatorStorage() noexcept {
        system = InitializeAt<SystemAllocator>(systemBytes);
    }

    alignas(SystemAllocator) unsigned char systemBytes[sizeof(SystemAllocator)];
    SystemAllocator* system = nullptr;
};

GameplayTaskAllocatorStorage& GameplayTaskAllocatorStore() noexcept {
    static GameplayTaskAllocatorStorage storage;
    return storage;
}

thread_local constinit Allocator* gameplayTaskAllocatorOverride = nullptr;

} // namespace

Allocator& CurrentGameplayTaskAllocator() noexcept {
    if (gameplayTaskAllocatorOverride != nullptr) {
        return *gameplayTaskAllocatorOverride;
    }

    return *GameplayTaskAllocatorStore().system;
}

ScopedGameplayTaskAllocatorOverride::ScopedGameplayTaskAllocatorOverride(
    Allocator& allocator) noexcept
    : previous_(gameplayTaskAllocatorOverride) {
    gameplayTaskAllocatorOverride = &allocator;
}

ScopedGameplayTaskAllocatorOverride::~ScopedGameplayTaskAllocatorOverride() noexcept {
    gameplayTaskAllocatorOverride = previous_;
}

} // namespace rocks
