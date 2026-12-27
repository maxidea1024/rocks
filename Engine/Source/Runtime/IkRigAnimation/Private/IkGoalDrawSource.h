#pragma once

#include "IkGoalRecorder.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectHandle.h>
#include <World/Debug/DebugDrawSource.h>
#include <World/Debug/DebugTextSource.h>

namespace rocks {

class IkRigComponent;
class World;

namespace detail {

// IkRigComponent의 목표를 그리는 공급자다(Docs/Design/IkRig 5.3절). 컴포넌트가 World에 등록된
// 동안만 있다. 노드가 남긴 마지막 기록을 그리므로 World가 멈춰도 보인다.
class IkGoalDrawSource final : public DebugDrawSource, public DebugTextSource {
public:
    IkGoalDrawSource(World& world, ObjectHandle component, Allocator& allocator) noexcept;
    // World의 공급자 목록에서 빠진다.
    ~IkGoalDrawSource();

    IkGoalDrawSource(const IkGoalDrawSource&) = delete;
    IkGoalDrawSource& operator=(const IkGoalDrawSource&) = delete;

    // World의 공급자 목록에 든다. 그리는 Subsystem이 없는 World에서는 그만큼 빠진다.
    void Attach() noexcept;

    // 노드에 줄 기록이다. 지금 시각을 적어 돌려준다.
    IkGoalRecorder& Recorder() noexcept;

    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override;
    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override;

private:
    // 어느 노드도 풀지 않는 목표와 그것을 처음 본 시각이다.
    struct UnusedGoal {
        Name goal;
        double firstSeconds = 0.0;
    };

    double Now() const noexcept;
    // component가 지금 그리는지다. 그리지 않으면 모아 둔 것을 버린다.
    bool IsDrawing(const IkRigComponent& component) noexcept;
    bool IsRecorded(Name goal) const noexcept;
    // component의 목표마다 남은 기록을 준다.
    template <class Function>
    void ForEachRecord(const IkRigComponent& component, Function&& function) const noexcept;
    // unused_를 지금의 목표에 맞춘다.
    void FindUnusedGoals(const IkRigComponent& component) noexcept;
    // 오래 풀리지 않은 목표의 이름을 out에 이어 적고, 하나라도 있으면 참이다.
    bool AppendUnusedGoals(StringBuilderBase& out) const noexcept;

    World& world_;
    ObjectHandle component_;
    IkGoalRecorder recorder_;
    Array<UnusedGoal> unused_;
    bool drawsLines_ = false;
    bool drawsText_ = false;
};

} // namespace detail

} // namespace rocks
