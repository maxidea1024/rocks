#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MotionWarpingWorld/MotionWarpTarget.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::detail {

// 움직이는 목표를 옮기는 컴포넌트가 이 Actor를 옮기는 컴포넌트보다 먼저 Tick하게 하는
// 간선이다(Docs/Design/MotionWarping 2.2절).
//
// 수명: 없애기 전에 Clear를 부른다. 스레드: World의 게임 스레드 전용이다.
class MotionWarpTargetEdges {
public:
    explicit MotionWarpTargetEdges(Allocator& allocator) noexcept
        : edges_(allocator), wanted_(allocator), before_(allocator), after_(allocator) {
    }

    // actor의 간선을 targets에 맞춘다. 순환이 되는 간선은 World가 경고하고 걸지 않는다. 오류: 할당
    // 실패. 그때 걸려 있던 간선은 그대로다.
    Result<void> Update(World& world, ObjectHandle actor,
                        Span<const MotionWarpTarget> targets) noexcept;
    void Clear(World& world) noexcept;

private:
    struct Edge {
        ObjectHandle after;
        ObjectHandle before;

        friend bool operator==(const Edge&, const Edge&) noexcept = default;
    };

    Result<void> CollectWanted(World& world, ObjectHandle actor,
                               Span<const MotionWarpTarget> targets) noexcept;

    Array<Edge> edges_;
    // 아래는 작업 버퍼다.
    Array<Edge> wanted_;
    Array<ObjectHandle> before_;
    Array<ObjectHandle> after_;
};

// scene을 옮길 수 있는 컴포넌트를 out 뒤에 덧붙인다: scene을 갱신 대상으로 갖는 이동 컴포넌트와,
// scene이 root이고 Actor가 root motion을 스스로 가져가지 않으면(또는 그런 이동 컴포넌트가 없으면)
// 스켈레탈 메시다. 오류: 할당 실패.
Result<void> CollectMotionWarpMovers(World& world, ObjectHandle scene,
                                     Array<ObjectHandle>& out) noexcept;

} // namespace rocks::detail
