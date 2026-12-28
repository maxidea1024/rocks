#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/RetargetRunInfo.h>
#include <World/Debug/DebugDrawSource.h>
#include <World/Debug/DebugTextSource.h>
#include <World/World.h>

namespace rocks {

class PoseRetargetComponent;
class SkeletalMeshComponent;
struct PoseRetargetDebugView;

// 옮기는 두 뼈대와 IK 목표, 쉬는 까닭을 그린다(Docs/Design/PoseRetarget 5.3절). 콘솔 변수
// animation.pose_retarget.draw를 켜면 World의 모든 메시를, 컴포넌트의 drawsRetarget을 켜면 그
// 컴포넌트가 값을 주는 메시를 그린다. 그릴 때 노드의 상태를 읽으므로 World가 멈춰도 보인다. 디버그
// 그리기가 없는 빌드의 World에는 없다.
class ROCKS_POSERETARGETANIMATION_API PoseRetargetDebugSubsystem final : public WorldSubsystem,
                                                                         public DebugDrawSource,
                                                                         public DebugTextSource {
public:
    explicit PoseRetargetDebugSubsystem(Allocator& allocator) noexcept;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "PoseRetargetDebug").
    static WorldSubsystemType Type() noexcept;

    void PostInitialize(World& world) noexcept override;
    void PreDeinitialize(World& world) noexcept override;

    // PoseRetargetComponent가 World에 등록된 동안 여기 있다.
    void Add(ObjectHandle component) noexcept;
    void Remove(ObjectHandle component) noexcept;

    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override;
    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override;

private:
    // 지금 그릴 메시마다 function(mesh)를 부른다.
    template <class Function>
    void ForEachShownMesh(Function&& function) noexcept;
    // actor의 메시 가운데 giver가 값을 주는 것을 meshes_에 더한다. giver가 nullptr이면 모두 더한다.
    void AddMeshes(ObjectHandle actor, const PoseRetargetComponent* giver) noexcept;
    void DrawNode(const SkeletalMeshComponent& mesh, const PoseRetargetDebugView& node,
                  LineBatcher& out) noexcept;
    void DrawNames(const SkeletalMeshComponent& mesh, const PoseRetargetDebugView& node,
                   DebugTextBatch& out) noexcept;
    void AppendNode(const PoseRetargetDebugView& node, StringBuilderBase& out) noexcept;
    void AppendRun(const PoseRetargetDebugView& node, StringBuilderBase& out) const noexcept;

    World* world_ = nullptr;
    Array<ObjectHandle> components_;
    // 아래 둘은 그리는 동안만 쓴다.
    Array<ObjectHandle> meshes_;
    RetargetRunInfo info_;
};

} // namespace rocks
