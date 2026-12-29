#pragma once

#include "ControlRigInputWriter.h"
#include "ControlRigLinkTable.h"
#include "ControlRigMeshPose.h"
#include "ControlRigSolvedInput.h"

#include <AnimationRuntime/PoseChannels.h>
#include <Base/Types.h>
#include <ControlRigAnimation/ControlRigLink.h>
#include <ControlRigAnimation/ControlRigLinkSpace.h>
#include <ControlRigAnimation/ControlRigMeshLink.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ControlRigInstance;
class World;
struct SkinnedMeshShared;

namespace detail {

// 요소에 넣을 커브의 값이다.
struct ControlRigCurveInput {
    uint32 element = 0;
    double value = 0.0;
    float weight = 1.0f;
    // null이면 섞지 않는다.
    ControlRigBlendBase<double>* base = nullptr;
    ControlRigSolvedInput* solved = nullptr;
};

// 메시의 본이나 커브 하나와 rig의 요소 하나다.
struct ControlRigMeshRow {
    // 본의 번호다. 커브면 쓰지 않는다.
    uint32 bone = 0;
    // 메시의 커브다. 본이면 비었다.
    Name curve;
    uint32 element = 0;
    ControlRigLinkSpace space = ControlRigLinkSpace::World;
    float weight = 1.0f;
    Transform3d offset;
    // 어느 잇기에서 왔는지다. 하나만 NoLink가 아니다.
    uint32 link = ControlRigElementInput::NoLink;
    uint32 meshLink = ControlRigElementInput::NoLink;
    // 출력: 요소의 rig 기준 자리다.
    Transform3d place;
    double value = 0.0;
    // 출력: 마지막으로 쓸 때 쓸 수 없는 자리였다.
    bool isRefused = false;
    // 입력이고 meshLink에서 왔을 때 쓴다.
    ControlRigSolvedInput solved;
};

// 잇기의 표에서 메시와 주고받을 본과 커브를 이름으로 짝지은 것이다(Docs/Design/ControlRig 12.2절).
// 표의 번호가 바뀔 때만 다시 짝짓는다.
//
// 스레드: World의 게임 스레드 전용이다.
class ControlRigMeshRows {
public:
    explicit ControlRigMeshRows(Allocator& allocator) noexcept
        : inputs_(allocator), outputs_(allocator), claimed_(allocator), places_(allocator),
          local_(allocator), posed_(allocator) {
    }

    // 표가 바뀌었으면 다시 짝짓는다. 더는 자세를 주지 않는 메시는 놓는다. 놓으면 메시가 재생을
    // 다시 시작하므로 게임의 코드가 돌 수 있다. 오류: OutOfMemory. 그때는 앞의 것이 남고 다음에
    // 다시 한다.
    Result<void> Refresh(World& world, ObjectHandle self, const ControlRigInstance& rig,
                         ControlRigLinkTable& table, Span<const ControlRigLink> links,
                         Span<const ControlRigMeshLink> meshLinks) noexcept;
    // 자세를 주던 메시를 모두 놓는다. 다음 Write가 다시 잡는다.
    void Release(World& world, ObjectHandle self) noexcept;

    // 메시의 지금 자세를 inputs와 curves에 더한다. 오류: OutOfMemory.
    Result<void> Read(World& world, const Transform3d& rigToWorld, ControlRigLinkTable& table,
                      Array<ControlRigElementInput>& inputs,
                      Array<ControlRigCurveInput>& curves) noexcept;
    // 입력 줄의 기억을 지운다.
    void ForgetSolved() noexcept;
    // 마지막 풀이에 넣었던 입력의 수다.
    usize SolvedCount() const noexcept;

    // 푼 rig에서 내보낼 것을 적어 둔다. isSolved는 이번 프레임에 풀었는지다.
    void Keep(const ControlRigInstance& rig, bool isSolved) noexcept;

    usize OutputCount() const noexcept {
        return outputs_.Size();
    }

    // 적어 둔 것으로 index번째 메시의 자세를 만들어 준다. 지난번과 같으면 아무것도 하지 않는다.
    // 메시가 재생하던 것을 끝내며 게임의 코드가 돌 수 있다. 오류: OutOfMemory.
    Result<void> Write(World& world, ObjectHandle self, usize index,
                       const Transform3d& rigToWorld) noexcept;

    Span<const ControlRigMeshRow> OutputRows(usize index) const noexcept {
        return outputs_[index].bones.View();
    }

    // body(ObjectHandle&)
    template <class Body>
    void ForEachComponent(Body&& body) noexcept {
        for (Mesh& mesh : inputs_) {
            body(mesh.component);
        }

        for (Mesh& mesh : outputs_) {
            body(mesh.component);
        }

        for (ObjectHandle& component : claimed_) {
            body(component);
        }
    }

private:
    // 메시 하나다.
    struct Mesh {
        explicit Mesh(Allocator& allocator) noexcept
            : bones(allocator), curves(allocator), given(allocator) {
        }

        ObjectHandle component;
        SharedPtr<const SkinnedMeshShared> shared;
        // 출력이면 본의 번호 순이다.
        Array<ControlRigMeshRow> bones;
        Array<ControlRigMeshRow> curves;

        // 아래는 출력에만 쓴다.
        // 속성은 늘 비어 있다.
        PoseChannels given;
        bool hasValues = false;
        // 마지막으로 준 뒤로 값이 바뀌지 않았다.
        bool isCurrent = false;
        // World 공간으로 잇는 본이 있다.
        bool usesWorld = false;
        // 줄 때의 rig와 메시의 자리다.
        Transform3d givenRig;
        Transform3d givenMesh;
    };

    // component의 자리를 찾거나 더한다. 메시가 없으면 NotFound다.
    static Result<uint32> MeshOf(World& world, ObjectHandle component,
                                 Array<Mesh>& meshes) noexcept;
    static Result<void> AddLink(World& world, const ControlRigLink& link, uint32 index,
                                const ControlRigLinkSlot& slot, Array<Mesh>& meshes) noexcept;
    // 이름이 같은 것을 모두 더한다. 이미 있는 줄이 이긴다. 이름이 같은 것이 있었는지 돌려준다.
    static Result<bool> AddMeshLink(World& world, const ControlRigInstance& rig,
                                    const ControlRigLinkTable& table,
                                    Span<const ControlRigLink> links,
                                    const ControlRigMeshLink& link, uint32 index,
                                    Array<Mesh>& meshes) noexcept;
    // 자세를 주지 않을 메시를 빼고, 본을 번호 순으로 놓는다.
    static Result<void> FinishOutputs(Array<Mesh>& meshes) noexcept;
    // 자세를 주던 component가 새 메시를 읽는 중인지다. 놓으면 읽은 뒤에 자기 재생을 시작한다.
    static bool IsWaiting(const ControlRigLinkTable& table, Span<const ControlRigLink> links,
                          Span<const ControlRigMeshLink> meshLinks,
                          ObjectHandle component) noexcept;
    static void ReleaseMesh(World& world, ObjectHandle self, ObjectHandle component) noexcept;

    Array<Mesh> inputs_;
    Array<Mesh> outputs_;
    // 자세를 주는 메시다. outputs_의 것과, 새 메시를 읽는 동안 놓지 않는 것이다.
    Array<ObjectHandle> claimed_;
    uint64 serial_ = 0;
    // 아래는 작업 버퍼다.
    Array<Transform3d> places_;
    Array<Transform3f> local_;
    Array<ControlRigPosedBone> posed_;
};

} // namespace detail
} // namespace rocks
