#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// DebugDraw 시험이 같이 쓰는 할당 실패 allocator다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.11절 — 포트 시험과 World 시험).
namespace rocks::engine_plume_debug_draw_test {

// failing이 참이면 할당을 거절하는 allocator다(놓기는 늘 안쪽으로).
class DebugDrawSwitchAllocator final : public Allocator {
public:
    explicit DebugDrawSwitchAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (failing) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    void TrimMemory() noexcept override {
        inner_.TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        inner_.MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        inner_.MarkThreadActive();
    }

    bool failing = false;

private:
    Allocator& inner_;
};

} // namespace rocks::engine_plume_debug_draw_test
