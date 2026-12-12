#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks {

// gameplay task를 만드는 allocator다(Docs/Design/AiRuntime 7.4절 — 쓰는 쪽이 allocator를 넘기지
// 않는다). 기본은 모듈이 소유한 프로세스 수명 allocator이고, ScopedGameplayTaskAllocatorOverride가
// 그 범위 동안 호출 스레드의 것을 바꾼다. task는 만든 allocator를 기억해 그것으로 풀린다.
ROCKS_GAMEPLAYTASKS_API Allocator& CurrentGameplayTaskAllocator() noexcept;

// 시험 전용이다: 이 범위 동안 호출 스레드가 만드는 task의 allocator를 바꾼다(실패 주입·누수
// 확인). 범위 안에서 만든 task는 그 allocator가 파괴되기 전에 모두 풀려야 한다. 중첩할 수 있다.
//
// 사용 예:
//   SystemAllocator counted;
//   {
//       ScopedGameplayTaskAllocatorOverride scope(counted);
//       auto task = GameplayTask::Create<MyTask>();
//   }
//   CHECK(counted.Stats().liveAllocations == 0);
class ROCKS_GAMEPLAYTASKS_API ScopedGameplayTaskAllocatorOverride {
public:
    explicit ScopedGameplayTaskAllocatorOverride(Allocator& allocator) noexcept;
    ~ScopedGameplayTaskAllocatorOverride() noexcept;

    ScopedGameplayTaskAllocatorOverride(const ScopedGameplayTaskAllocatorOverride&) = delete;
    ScopedGameplayTaskAllocatorOverride&
    operator=(const ScopedGameplayTaskAllocatorOverride&) = delete;

private:
    Allocator* previous_ = nullptr;
};

} // namespace rocks
