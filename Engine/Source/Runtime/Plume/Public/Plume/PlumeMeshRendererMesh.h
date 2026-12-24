#pragma once

#include <Base/Compiler.h>

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeMeshLodMode.h>
#include <Plume/PlumeMeshPivotOffsetSpace.h>
#include <Plume/PlumeParameterBinding.h>
#include <Plume/PlumeParameterBindingWithValue.h>

namespace rocks {

// 메시 렌더러가 그리는 메시 하나다(UE FNiagaraMeshRendererMeshProperties·…Base — Docs/Design/Plume/
// 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절). 기본값은 UE 생성자 값이다.
// - mesh: 그릴 정적 메시다(meshParameterBinding이 풀리면 그 값이 먼저 — PU7d).
// - scale·rotation·pivotOffset(cm)·pivotOffsetSpace: 메시 변환이다. 경계 서술도 본다(10.14.6절).
// - lodMode·lodLevel·lodBias·lodDistanceFactor·useLodRange·lodRange: LOD 고르기다. lodLevel·
//   lodBias는 편집 binding(lodLevelBinding·lodBiasBinding)에서 PU7d가 채운 저장 값이다(UE
//   CacheFromCompiledData가 채워 직렬화).
//
// 사용 예:
//   PlumeMeshRendererMesh& entry = meshRenderer->meshes[0];
//   entry.mesh = rockMesh;
//   entry.scale = Vec3d(2.0, 2.0, 2.0);
//
// 수명: 문자열·값 byte는 allocator에서 빌린다.
ROCKS_STRUCT()
struct ROCKS_PLUME_API PlumeMeshRendererMesh {
    ROCKS_GENERATED_BODY()

    explicit PlumeMeshRendererMesh(Allocator& allocator) noexcept;

    ROCKS_PROPERTY() ObjectRef<StaticMesh> mesh;
    ROCKS_PROPERTY() Vec3d scale = Vec3d(1.0, 1.0, 1.0);
    ROCKS_PROPERTY() Rotator<double> rotation;
    ROCKS_PROPERTY() Vec3d pivotOffset = Vec3d(0.0, 0.0, 0.0);
    ROCKS_PROPERTY() PlumeMeshPivotOffsetSpace pivotOffsetSpace = PlumeMeshPivotOffsetSpace::Mesh;
    // StaticMesh 객체 매개변수 binding이다(빈 이름 — UE 기본 매개변수 없음).
    ROCKS_PROPERTY() PlumeParameterBinding meshParameterBinding;
    ROCKS_PROPERTY() PlumeMeshLodMode lodMode = PlumeMeshLodMode::LodLevel;
#if ROCKS_WITH_EDITOR_DATA
    // LOD level·bias 값 binding이다(기본 int static 0 — UE SetDefaultParameter).
    ROCKS_PROPERTY(EditorOnly) PlumeParameterBindingWithValue lodLevelBinding;
    ROCKS_PROPERTY(EditorOnly) PlumeParameterBindingWithValue lodBiasBinding;
#endif
    ROCKS_PROPERTY() int32 lodLevel = 0;
    ROCKS_PROPERTY() int32 lodBias = 0;
    // LOD 거리 계산 배율이다(클수록 낮은 품질 LOD).
    ROCKS_PROPERTY() float lodDistanceFactor = 1.0f;
    ROCKS_PROPERTY() bool useLodRange = false;
    // 고를 수 있는 LOD 범위(최소, 최대)다.
    ROCKS_PROPERTY() IntVec2 lodRange = IntVec2(0, static_cast<int32>(StaticMeshMaxLods));
};

} // namespace rocks
