#pragma once

#include "MotionWarpDrawnTarget.h"
#include "MotionWarpPathLine.h"
#include "MotionWarpPlacement.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>
#include <World/Debug/DebugDrawSource.h>
#include <World/Debug/DebugTextSource.h>

namespace rocks {

class MotionWarpingComponent;
class World;
struct RootMotionModifierContext;

namespace detail {

// MotionWarpingComponent의 경로와 목표를 그리는 공급자다(Docs/Design/MotionWarping 4.5절).
// 컴포넌트가 World에 등록된 동안만 있다. 진행할 때 받은 기록을 그리므로 World가 멈춰도 보인다.
// 기록할 메모리가 없으면 그만큼 그리지 않는다.
class MotionWarpDrawSource final : public DebugDrawSource, public DebugTextSource {
public:
    MotionWarpDrawSource(World& world, ObjectHandle component, Allocator& allocator) noexcept;
    // World의 공급자 목록에서 빠진다.
    ~MotionWarpDrawSource();

    MotionWarpDrawSource(const MotionWarpDrawSource&) = delete;
    MotionWarpDrawSource& operator=(const MotionWarpDrawSource&) = delete;

    // World의 공급자 목록에 든다. 그리는 Subsystem이 없는 World에서는 그만큼 빠진다.
    void Attach() noexcept;

    // 구간을 지나는 진행 하나를 적는다. before는 움직이기 전의 자리고, animated는 애니메이션의,
    // warped는 고친 움직임이다. 앞의 진행에서 지나던 구간이 없으면 startsPath가 참이고,
    // 애니메이션의 길이 before에서 다시 시작한다. 앞 진행의 목표를 지운다.
    void BeginAdvance(const MotionWarpPlacement& before, const Transform3f& animated,
                      const Transform3f& warped, const RootMotionModifierContext& context,
                      bool startsPath) noexcept;
    // 구간을 지나지 않거나 고치지 않은 진행이다. 목표를 지우고, 다음 길은 새로 시작한다.
    void EndPath() noexcept;
    // 이번 진행이 지난 구간의 목표를 더한다. 이름이 같은 것은 나중 것만 남는다.
    void AddTarget(const MotionWarpDrawnTarget& target) noexcept;

    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override;
    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override;

private:
    double Now() const noexcept;
    // component가 지금 그리는지다. 그리지 않으면 모아 둔 것을 버린다.
    bool IsDrawing(const MotionWarpingComponent& component) noexcept;
    void RemoveOldLines() noexcept;
    Vec3d LocationOf(ObjectHandle scene) const noexcept;
    void DrawTarget(const MotionWarpDrawnTarget& target, LineBatcher& out) const noexcept;
    void WriteTarget(const MotionWarpDrawnTarget& target, DebugTextBatch& out) const noexcept;

    World& world_;
    ObjectHandle component_;
    // 오래된 것이 앞에 있다.
    Array<MotionWarpPathLine> lines_;
    Array<MotionWarpDrawnTarget> targets_;
    // 구간에 들어선 뒤로 애니메이션을 그대로 따라갔을 때의 자리다.
    MotionWarpPlacement animated_;
    bool hasPath_ = false;
    bool drawsLines_ = false;
    bool drawsText_ = false;
};

} // namespace detail

} // namespace rocks
