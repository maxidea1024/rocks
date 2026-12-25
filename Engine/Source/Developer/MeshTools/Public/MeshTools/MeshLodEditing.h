#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/MeshBuildSettings.h>

// 메시 LOD 설정 편집 공용 함수다(Docs/Design/MeshEditor 9장). 메시 편집기 Details가 쓴다.
namespace rocks {

class StaticMesh;

// 편집기에서 축소로 LOD를 만들 수 있는지다(UE IsAutoMeshReductionAvailable). 쿠킹은 이미 축소
// 설정을 쓰지만(ReduceStaticMeshLod), 편집기의 축소 묶음(MeshEditor 9.9절 MX2c4)이 생길 때까지는
// 늘 거짓이다. 그동안 편집기는 LOD 수를 바꾸는 칸과 축소 설정을 열지 않는다(MeshEditor 9.2절 1).
//
// 사용 예:
//   layoutArgs.reductionAvailable = IsMeshReductionAvailable();
ROCKS_MESHTOOLS_API bool IsMeshReductionAvailable() noexcept;

// 원본 LOD 하나에 쓸 빌드 설정이다.
struct StaticMeshLodBuildChange {
    uint32 lod = 0;
    MeshBuildSettings build{};
};

// changes를 원본 LOD에 쓴다(UE FLevelOfDetailSettingsLayout::ApplyChanges). 화면 크기를 손으로
// 정하는 메시(autoComputeLodScreenSize가 거짓)면 LOD 기본 화면 크기도 맞춘다:
// - LOD 0의 기본값은 1.0이다.
// - 뒤 LOD의 기본값이 앞 LOD(맞춘 값)보다 작지 않으면 1 − 0.01 × LOD 번호다. 플랫폼별 값은
// 그대로다. 자동이면 쓰이지 않는 값이라 건드리지 않는다. 바꾼 것이 있으면 참이다(같은 값만이면 거짓
// — EditFields 쓰기 함수 계약). 같은 LOD가 여러 번이면 마지막 것이 남는다.
//
// 사용 예:
//   const StaticMeshLodBuildChange change{.lod = 1, .build = edited};
//   auto changed = ApplyStaticMeshLodSettings(mesh, Span<const StaticMeshLodBuildChange>(&change,
//   1));
//
// 오류: 없는 LOD 번호가 있으면 InvalidArgument(아무것도 쓰지 않는다).
ROCKS_MESHTOOLS_API Result<bool>
ApplyStaticMeshLodSettings(StaticMesh& mesh, Span<const StaticMeshLodBuildChange> changes) noexcept;

// 화면 크기 자동 계산(StaticMesh::autoComputeLodScreenSize)을 켜거나 끈다(UE
// FLevelOfDetailSettingsLayout::OnAutoLODChanged). 끄면 LOD 0의 기본값은
// 1.0, 뒤 LOD는 자동으로 정하던 값(StaticMeshAutoScreenSizes)이 되어 LOD가 바뀌는 거리가
// 그대로다. 켤 때는 값을 두고 플래그만 바꾼다. 이미 그 상태면 거짓이고 아무것도 쓰지 않는다.
//
// 사용 예:
//   const bool changed = SetStaticMeshAutoScreenSize(mesh, false);
ROCKS_MESHTOOLS_API bool SetStaticMeshAutoScreenSize(StaticMesh& mesh, bool automatic) noexcept;

// 원본 LOD lod를 지운다(UE UStaticMesh::RemoveSourceModel). 뒤 LOD는 번호가 하나씩 당겨진다:
// - 그 LOD의 섹션 정보를 지우고 뒤 LOD의 섹션 정보 번호를 하나 줄인다.
// - 뒤 LOD의 축소 기준(reduction.baseLod)이 지운 LOD보다 뒤면 하나 줄이고, 지운 LOD면 바로 앞의
//   직접 만든 LOD(없으면 LOD 0)로 바꾼다. 결과는 0 이상, 그 LOD 번호 이하다.
// minLod·numStreamedLods·lodForCollision과 축소 비율은 고치지 않는다.
//
// 사용 예:
//   if (auto removed = RemoveStaticMeshLod(mesh, 2); !removed) { return removed; }
//
// 오류: LOD 0이거나 없는 번호면 InvalidArgument(아무것도 쓰지 않는다).
ROCKS_MESHTOOLS_API Result<void> RemoveStaticMeshLod(StaticMesh& mesh, uint32 lod) noexcept;

} // namespace rocks
