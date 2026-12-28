#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <MotionWarping/MotionWarpWindowEnd.generated.h>
#include <MotionWarpingWorld/MotionWarpWindowInfo.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.h>

namespace rocks::test::motion_warping_fixture {

// 받은 알림 하나다. kind는 U(beforeUpdate), B(windowBegan), E(windowEnded)다.
struct SeenWarpNotice {
    char kind = 'U';
    MotionWarpWindowInfo window;
    MotionWarpWindowEnd reason = MotionWarpWindowEnd::Reached;
};

// MotionWarpingComponent의 알림을 받은 차례로 적는다. 컴포넌트가 사라진 뒤에도 읽을 수 있다.
struct WarpNoticeRecorder {
    explicit WarpNoticeRecorder(Allocator& allocator) noexcept : seen(allocator) {
    }

    bool Attach(MotionWarpingComponent& component) noexcept {
        return component.beforeUpdate
                   .TryAddLambda([this](WeakObjectRef<MotionWarpingComponent>) noexcept {
                       Add(SeenWarpNotice());
                   })
                   .IsOk() &&
               component.windowBegan
                   .TryAddLambda(
                       [this](WeakObjectRef<MotionWarpingComponent>,
                              const MotionWarpWindowInfo& window) noexcept { Add({'B', window}); })
                   .IsOk() &&
               component.windowEnded
                   .TryAddLambda(
                       [this](WeakObjectRef<MotionWarpingComponent>,
                              const MotionWarpWindowInfo& window,
                              MotionWarpWindowEnd reason) noexcept { Add({'E', window, reason}); })
                   .IsOk();
    }

    void Add(const SeenWarpNotice& notice) noexcept {
        ready = seen.TryPushBack(notice).IsOk() && ready;
    }

    // 받은 차례가 글자 그대로인지다.
    bool Is(StringView order) const noexcept {
        if (!ready || seen.Size() != order.ByteCount()) {
            return false;
        }

        for (usize index = 0; index < seen.Size(); ++index) {
            if (seen[index].kind != order.Data()[index]) {
                return false;
            }
        }

        return true;
    }

    // 마지막 알림이 reason으로 끝난 것인지다.
    bool EndsWith(MotionWarpWindowEnd reason) const noexcept {
        return !seen.IsEmpty() && seen.Last().kind == 'E' && seen.Last().reason == reason;
    }

    uint32 Count(char kind) const noexcept {
        uint32 count = 0;
        for (const SeenWarpNotice& notice : seen) {
            count += notice.kind == kind ? 1 : 0;
        }

        return count;
    }

    Array<SeenWarpNotice> seen;
    bool ready = true;
};

} // namespace rocks::test::motion_warping_fixture
