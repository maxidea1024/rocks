#pragma once

#include "PlumePortVmShared.h"
#include "SkeletalMeshPortInstanceData.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/SkinVertexCpu.h>
#include <AnimationRuntime/SkinningMatrix.h>
#include <Base/Types.h>
#include <Core/Assert.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <EnginePlume/PlumeSkeletalMeshSkinningMode.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRegionSampling.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>
#include <PlumeVm/PlumeVmExternal.h>

// SkeletalMesh 포트 VM 함수가 같이 쓰는 읽기 도구다(Docs/Design/Plume/09-DataPorts/
// 09.21.6-Pu8g4SkeletalMeshFunctions.ko.md 공통·뼈·소켓 — UE FSkinnedPositionAccessorHelper·
// FNDITransformHandler).
namespace rocks::skeletal_mesh_port_vm {

// 단위 축이다(표면·정점 함수의 메시 없음 기저 — UE FVector3f::{XAxis, YAxis, ZAxis}).
inline constexpr Vec3 AxisX(1.0f, 0.0f, 0.0f);
inline constexpr Vec3 AxisY(0.0f, 1.0f, 0.0f);
inline constexpr Vec3 AxisZ(0.0f, 0.0f, 1.0f);

using plume_port_vm::Barycentric;
using plume_port_vm::Basis;
using plume_port_vm::ClampIndex;
using plume_port_vm::CountRows;
using plume_port_vm::InputVec3;
using plume_port_vm::SafeNormal;
using plume_port_vm::SetBool;
using plume_port_vm::SetColor;
using plume_port_vm::SetQuat;
using plume_port_vm::SetSurface;
using plume_port_vm::SetVec2;
using plume_port_vm::SetVec3;
using plume_port_vm::Space;
using plume_port_vm::Surface;
using plume_port_vm::VmFalse;
using plume_port_vm::VmTrue;

using Handler = plume_port_vm::TransformHandler<SkeletalMeshPortInstanceData>;

inline const SkeletalMeshPortInstanceData& StateOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const SkeletalMeshPortInstanceData*>(context.UserData());
}

// 9.21.6절 "dt 역수": World 프레임 dt의 역수(0이면 0)다.
inline float InvDeltaSeconds(const SkeletalMeshPortInstanceData& state) noexcept {
    return state.frameDeltaSeconds > 0.0f ? 1.0f / state.frameDeltaSeconds : 0.0f;
}

// 메시 검사를 통과해 뼈 목록이 있다(UE AreBonesAccessible — 9.21.6절 공통 "정점 창 없음").
inline bool HasMesh(const SkeletalMeshPortInstanceData& state) noexcept {
    return state.meshValid && static_cast<bool>(state.bones);
}

// 뼈 수 B다(메시가 없으면 0).
inline int32 BoneTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasMesh(state) ? static_cast<int32>(state.bones->BoneCount()) : 0;
}

// 필터 소켓 수다(메시가 없으면 0 — 9.21.6절 소켓 함수 "소켓 수").
inline int32 SocketTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasMesh(state) ? static_cast<int32>(state.filteredSockets.Size()) : 0;
}

inline int32 FilteredBoneTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasMesh(state) ? state.filteredBoneCount : 0;
}

inline int32 UnfilteredBoneTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasMesh(state) ? state.unfilteredBoneCount : 0;
}

// 뼈 bone(0 ≤ bone < B)의 component 공간 값이다(9.21.6절 공통 "skinning 모드"): 공유 skinning이
// 있으면 그 지금(previous 거짓)·이전 값, 없으면(`None`·컴포넌트 없음·등록 실패) 기준 pose(이전 =
// 지금). 공유 값 길이는 등록이 B로 맞춰 둔다(9.21.5절).
inline const Transform3f& ComponentBone(const SkeletalMeshPortInstanceData& state, int32 bone,
                                        bool previous) noexcept {
    const usize index = static_cast<usize>(bone);
    if (state.skinning) {
        const PlumeSkinningData& data = *state.skinning;
        return data.componentSpace[previous ? data.Previous() : data.Current()][index];
    }

    return state.bones->ReferenceComponent()[index];
}

// 필터 소켓 socket(0 ≤ socket < 소켓 수)의 component 공간 값이다(9.21.6절 "소켓 값" — local ×
// 뼈 값, 뼈 −1이면 local 그대로).
inline Transform3f ComponentSocket(const SkeletalMeshPortInstanceData& state, int32 socket,
                                   bool previous) noexcept {
    const SkeletalMeshPortSocket& entry = state.filteredSockets[static_cast<usize>(socket)];
    if (entry.bone < 0) {
        return entry.local;
    }

    return Transform3f::MultiplyDiscardShear(entry.local,
                                             ComponentBone(state, entry.bone, previous));
}

// 정점 창이 있다(9.21.6절 공통 "정점 창 없음"의 반대 — 메시 검사를 통과했고 CPU 정점이 있다).
inline bool HasVertices(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasMesh(state) && state.lod.HasValue();
}

inline int32 VertexTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasVertices(state) ? static_cast<int32>(state.lod->VertexCount()) : 0;
}

// 정점 창 index 차례의 삼각형 수다(index 수 / 3 — 9.21.6절 공통 "삼각형 번호").
inline int32 TriangleTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasVertices(state) ? static_cast<int32>(state.lod->IndexCount() / 3) : 0;
}

// UV 채널 수다(정점 창이 없으면 0).
inline int32 UvChannelTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasVertices(state) ? static_cast<int32>(state.lod->TexCoordChannels()) : 0;
}

// 영역 slot(인스턴스 영역 목록 번호)의 쿠킹 값이다. 메시가 있을 때만 부른다.
inline const SkeletalMeshRegionSampling& RegionAt(const SkeletalMeshPortInstanceData& state,
                                                  usize slot) noexcept {
    ROCKS_ASSERT(state.renderData != nullptr);
    return state.renderData->samplingRegions[static_cast<usize>(state.samplingRegions[slot])];
}

// 삼각형 triangle(0 ≤ triangle < 삼각형 수)의 세 정점 번호다.
struct Corners {
    uint32 index[3] = {0, 0, 0};
};

inline Corners TriangleCorners(const SkinnedMeshLodVertices& lod, int32 triangle) noexcept {
    const usize first = static_cast<usize>(triangle) * 3;
    Corners corners;
    corners.index[0] = lod.Index(first);
    corners.index[1] = lod.Index(first + 1);
    corners.index[2] = lod.Index(first + 2);
    return corners;
}

// 정점의 bind 기저다(UE GetSkeletalMeshRefTangentBasis): X = Tangent, Z = Normal, Y = Cross(Z, X)
// × BinormalSign(9.21.7절 정점 창).
inline Basis ReferenceBasis(const SkinnedMeshLodVertices& lod, uint32 vertex) noexcept {
    const Vec3 x = lod.Tangent(vertex);
    const Vec3 z = lod.Normal(vertex);
    return Basis{x, Cross(z, x) * lod.BinormalSign(vertex), z};
}

// 정점 위치·기저 소스다(9.21.6절 공통 "skinning 모드" — UE FSkinnedPositionAccessorHelper).
// 정점 창이 있을 때만 만든다. 공유 skinning이 없거나 모드가 None이면 bind 값(이전 = 지금),
// SkinOnTheFly면 지금·이전 skinning 행렬로 그때 스키닝, PreSkin이면 공유 데이터의 미리 스키닝한
// 값이다. 등록은 정점 창이 있는 인스턴스의 LOD 행렬(PreSkin이면 PreSkin 값도)을 늘 올린다
// (9.21.5절 등록 2). 두 assert는 도달 불가다: 정점 창이 있으면 AcquireSkinning이 늘 request.lod를
// lodIndex로 정하고, Register가 참이면 늘 usage.lod·matrix를(PreSkin 요청이면 preSkin도) 정하며,
// 참이 아니면 state.skinning을 두지 않는다(PU8g4c 리뷰 R).
class SurfaceReader {
public:
    explicit SurfaceReader(const SkeletalMeshPortInstanceData& state) noexcept : lod_(&*state.lod) {
        if (!state.skinning || state.skinningMode == PlumeSkeletalMeshSkinningMode::None) {
            return;
        }

        const PlumeSkinningData& data = *state.skinning;
        ROCKS_ASSERT(state.registeredMatrix && state.registeredLod == state.lodIndex);
        const PlumeSkinningLod& entry = data.lods[static_cast<usize>(state.lodIndex)];
        sides_[0] = data.Current();
        sides_[1] = data.Previous();
        if (state.skinningMode == PlumeSkeletalMeshSkinningMode::PreSkin) {
            ROCKS_ASSERT(state.registeredPreSkin);
            preSkinned_ = &entry.preSkinned;
            return;
        }

        matrices_[0] = entry.matrices[sides_[0]].View();
        matrices_[1] = entry.matrices[sides_[1]].View();
        skinned_ = true;
    }

    const SkinnedMeshLodVertices& Lod() const noexcept {
        return *lod_;
    }

    Vec3 Position(uint32 vertex, bool previous) const noexcept {
        if (preSkinned_ != nullptr) {
            return preSkinned_->positions[sides_[previous ? 1 : 0]][vertex];
        }

        if (skinned_) {
            return SkinVertexPositionCpu(*lod_, vertex, matrices_[previous ? 1 : 0]);
        }

        return lod_->Position(vertex);
    }

    Basis BasisAt(uint32 vertex, bool previous) const noexcept {
        if (preSkinned_ != nullptr) {
            const uint32 side = sides_[previous ? 1 : 0];
            return Basis{preSkinned_->tangentX[side][vertex], preSkinned_->tangentY[side][vertex],
                         preSkinned_->tangentZ[side][vertex]};
        }

        if (skinned_) {
            Basis basis;
            SkinVertexBasisCpu(*lod_, vertex, matrices_[previous ? 1 : 0], basis.x, basis.y,
                               basis.z);
            return basis;
        }

        return ReferenceBasis(*lod_, vertex);
    }

private:
    const SkinnedMeshLodVertices* lod_;
    const PlumeSkinnedLod* preSkinned_ = nullptr;
    Span<const SkinningMatrix> matrices_[2];
    uint32 sides_[2] = {0, 0};
    bool skinned_ = false;
};

} // namespace rocks::skeletal_mesh_port_vm
