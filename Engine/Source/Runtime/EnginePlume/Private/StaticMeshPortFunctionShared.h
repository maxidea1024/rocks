#pragma once

#include "PlumePortVmShared.h"
#include "StaticMeshPortInstanceData.h"

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <PlumeVm/PlumeVmExternal.h>

// StaticMesh 포트 VM 함수가 같이 쓰는 읽기·변환 도구다(Docs/Design/Plume/09-DataPorts/
// 09.20.7-Pu8g3StaticMeshFunctions.ko.md 공통 규칙 — UE FStaticMeshCpuHelper·FNDITransformHandler).
namespace rocks::static_mesh_port_vm {

using plume_port_vm::Barycentric;
using plume_port_vm::Basis;
using plume_port_vm::ClampIndex;
using plume_port_vm::CountRows;
using plume_port_vm::InputVec3;
using plume_port_vm::SetBool;
using plume_port_vm::SetColor;
using plume_port_vm::SetQuat;
using plume_port_vm::SetSurface;
using plume_port_vm::SetVec2;
using plume_port_vm::SetVec3;
using plume_port_vm::Space;
using plume_port_vm::Surface;
using plume_port_vm::TransformAndEnsureValid;
using plume_port_vm::UnsafeNormal;
using plume_port_vm::VmFalse;
using plume_port_vm::VmTrue;

using Handler = plume_port_vm::TransformHandler<StaticMeshPortInstanceData>;

inline const StaticMeshPortInstanceData& StateOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const StaticMeshPortInstanceData*>(context.UserData());
}

inline StaticMeshPortInstanceData& MutableStateOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<StaticMeshPortInstanceData*>(context.UserData());
}

inline float InvDeltaSeconds(const StaticMeshPortInstanceData& state) noexcept {
    return state.deltaSeconds > 0.0f ? 1.0f / state.deltaSeconds : 0.0f;
}

// 수다(9.20.7절 공통 규칙 — 정점 창이 없으면 0).
inline int32 PositionCount(const StaticMeshPortInstanceData& state) noexcept {
    return state.lod.HasValue() ? static_cast<int32>(state.lod->VertexCount()) : 0;
}

// 렌더 LOD는 접선 stream이 늘 있다(쿠킹 검증) — 접선 수 = 정점 수.
inline int32 TangentCount(const StaticMeshPortInstanceData& state) noexcept {
    return PositionCount(state);
}

inline int32 ColorCount(const StaticMeshPortInstanceData& state) noexcept {
    return state.lod.HasValue() && state.lod->HasColors() ? PositionCount(state) : 0;
}

inline int32 UvChannelCount(const StaticMeshPortInstanceData& state) noexcept {
    return state.lod.HasValue() ? static_cast<int32>(state.lod->TexCoordChannels()) : 0;
}

inline int32 UvVertexCount(const StaticMeshPortInstanceData& state) noexcept {
    return UvChannelCount(state) > 0 ? PositionCount(state) : 0;
}

inline int32 TriangleCount(const StaticMeshPortInstanceData& state) noexcept {
    return state.lod.HasValue() ? static_cast<int32>(state.lod->IndexCount() / 3) : 0;
}

// LOD 섹션 수다(삼각형 0 섹션 포함 — 렌더 LOD 메타데이터라 정점 창이 없어도 센다).
inline int32 SectionCount(const StaticMeshPortInstanceData& state) noexcept {
    return state.renderLod != nullptr ? static_cast<int32>(state.renderLod->sections.Size()) : 0;
}

// 정점 vertex의 접선 기저다(Y = (Z × X) × binormal 부호).
inline Basis VertexBasis(const StaticMeshLodVertices& lod, uint32 vertex) noexcept {
    Basis basis;
    basis.x = lod.Tangent(vertex);
    basis.z = lod.Normal(vertex);
    basis.y = Cross(basis.z, basis.x) * lod.BinormalSign(vertex);
    return basis;
}

} // namespace rocks::static_mesh_port_vm
