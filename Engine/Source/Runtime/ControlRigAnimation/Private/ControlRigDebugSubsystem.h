#pragma once

#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringBuilder.h>
#include <World/Debug/DebugDrawSource.h>
#include <World/Debug/DebugTextSource.h>
#include <World/World.h>

namespace rocks {

class ControlRigComponent;
class ControlRigDebugRecorder;
class SkeletalMeshComponent;
struct ControlRigDebugView;

// rig의 디버그 노드가 그린 것과 노드의 상태를 보인다(Docs/Design/ControlRig 11.9절). 콘솔 변수
// animation.control_rig.draw를 켜면 World의 모든 메시와 ControlRigComponent를 그린다. drawsDebug를
// 켠 컴포넌트는 그것만 그린다. 그릴 때 노드의 상태를 읽으므로 World가 멈춰도 보인다. 디버그
// 그리기가 없는 빌드의 World에는 없다.
class ROCKS_CONTROLRIGANIMATION_API ControlRigDebugSubsystem final : public WorldSubsystem,
                                                                     public DebugDrawSource,
                                                                     public DebugTextSource {
public:
    explicit ControlRigDebugSubsystem(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    // World Subsystem 목록에 넣을 생성 정보다(이름 "ControlRigDebug").
    static WorldSubsystemType Type() noexcept;

    void PostInitialize(World& world) noexcept override;
    void PreDeinitialize(World& world) noexcept override;

    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override;
    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override;

private:
    // 지금 그릴 메시마다 function(mesh)를 부른다.
    template <class Function>
    void ForEachShownMesh(Function&& function) noexcept;
    // World의 ControlRigComponent마다 function(rig)를 부른다.
    template <class Function>
    void ForEachRig(Function&& function) noexcept;
    static void DrawShapes(const Transform3d& toWorld, const ControlRigDebugRecorder& recorder,
                           LineBatcher& out) noexcept;
    // node의 글자를 out 뒤에 새 줄로 붙인다.
    static void AppendNode(const ControlRigDebugView& node, StringBuilderBase& out) noexcept;

    Allocator* allocator_;
    World* world_ = nullptr;
};

} // namespace rocks
