#pragma once

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshReductionSettings.h>
#include <Mesh/MeshBuildSettings.h>

// 메시 LOD 설정 편집 공용 함수다(Docs/Design/MeshEditor 9·18장). 메시 편집기 Details가 쓴다.
namespace rocks {

class StaticMesh;

// 정적 메시 LOD를 축소로 만들 수 있는지다(UE IsAutoMeshReductionAvailable). 쿠킹의 축소기는
// ReduceStaticMeshLod다. 편집기는 이 값이 참인 메시에만 LOD 수 칸과 축소 묶음을 연다(MeshEditor
// 18.1절 1).
//
// 사용 예:
//   layoutArgs.reductionAvailable = IsStaticMeshReductionAvailable();
ROCKS_MESHTOOLS_API bool IsStaticMeshReductionAvailable() noexcept;

// 스킨 메시 LOD를 축소로 만들 수 있는지다. 쿠킹의 축소기는 ReduceSkinnedMeshLod다. 편집 함수는
// SkeletalMeshLodEditing.h에 있다.
ROCKS_MESHTOOLS_API bool IsSkeletalMeshReductionAvailable() noexcept;

// 원본 LOD 하나에 쓸 설정이다. 비운 쪽은 그대로 둔다.
struct StaticMeshLodChange {
    uint32 lod = 0;
    Optional<MeshBuildSettings> build;
    Optional<MeshReductionSettings> reduction;
};

// 한 번에 적용할 LOD 설정이다.
struct StaticMeshLodSettingsEdit {
    // 새 LOD 수(1–StaticMeshMaxLods)다. 비우면 그대로다.
    Optional<uint32> lodCount;
    // LOD마다의 변경이다. 같은 LOD가 여러 번이면 마지막 것이 남는다.
    Span<const StaticMeshLodChange> changes;
};

// edit를 메시에 쓴다(UE FLevelOfDetailSettingsLayout::ApplyChanges). 차례는 LOD마다의 설정, LOD
// 수, 화면 크기다. 바꾼 것이 있으면 참이다(같은 값만이면 거짓 — EditFields 쓰기 함수 계약).
// - 축소 설정이 바뀐 LOD의 baked 원본(교환 경로가 가져온 축소 결과)은 지운다. 남기면 쿠킹이 그것을
//   먼저 써서 고친 설정이 나타나지 않는다. 그 LOD의 섹션 정보가 일부만 있으면 모든 섹션을 적어,
//   고쳤던 값이 기준 LOD의 값으로 바뀌지 않게 한다.
// - LOD를 줄이면 뒤 LOD와 그 섹션 정보를 지운다.
// - LOD를 늘리면 원본 없는 LOD를 더한다. 바로 앞의 직접 만든 LOD를 0.5^(번호 차)로 줄인다. 줄일
//   원본이 없는 메시(LOD 0개)의 수는 바꾸지 못한다.
// - 화면 크기를 손으로 정하는 메시(autoComputeLodScreenSize가 거짓)면 LOD 기본 화면 크기도 맞춘다.
//   LOD 0은 1.0이고, 앞 LOD(맞춘 값)보다 작지 않은 LOD는 1 − 0.01 × LOD 번호다. 늘린 LOD는 자동 값
//   (StaticMeshAutoScreenSizes)이고, 앞 LOD보다 작지 않으면 앞 값의 절반이다. 플랫폼별 값은
//   그대로다.
//
// 사용 예:
//   const StaticMeshLodChange change{.lod = 1, .build = edited, .reduction = {}};
//   auto changed = ApplyStaticMeshLodSettings(
//       mesh, {.lodCount = 3, .changes = Span<const StaticMeshLodChange>(&change, 1)});
//
// 오류(아무것도 쓰지 않는다): 없는 LOD 번호나 범위 밖 LOD 수면 InvalidArgument, 할당 실패
// OutOfMemory.
ROCKS_MESHTOOLS_API Result<bool>
ApplyStaticMeshLodSettings(StaticMesh& mesh, const StaticMeshLodSettingsEdit& edit) noexcept;

// 화면 크기 자동 계산(StaticMesh::autoComputeLodScreenSize)을 켜거나 끈다(UE
// FLevelOfDetailSettingsLayout::OnAutoLODChanged). 끄면 LOD 0의 기본값은 1.0, 뒤 LOD는 자동으로
// 정하던 값이 되어 LOD가 바뀌는 거리가 그대로다. 켤 때는 값을 두고 플래그만 바꾼다. 이미 그 상태면
// 거짓이고 아무것도 쓰지 않는다.
//
// builtSizes는 이 메시를 쿠킹한 결과의 LOD 화면 크기다(StaticMeshRenderLod::screenSize). 줄인 LOD의
// 값은 축소 오차에서 나와 쿠킹 결과가 있어야 안다. LOD 수와 개수가 다르면 결과가 없는 것으로 보고,
// 줄인 LOD가 없는 메시만 LOD 번호로 구한다.
//
// 사용 예:
//   auto changed = SetStaticMeshAutoScreenSize(mesh, false, builtSizes);
//
// 오류: 줄인 LOD가 있는데 결과가 없으면 NotReady(아무것도 쓰지 않는다).
ROCKS_MESHTOOLS_API Result<bool> SetStaticMeshAutoScreenSize(StaticMesh& mesh, bool automatic,
                                                             Span<const float> builtSizes) noexcept;

// 원본 LOD lod를 지운다(UE UStaticMesh::RemoveSourceModel). 뒤 LOD는 번호가 하나씩 당겨진다:
// - 그 LOD의 섹션 정보를 지우고 뒤 LOD의 섹션 정보 번호를 하나 줄인다.
// - 뒤 LOD의 축소 기준(reduction.baseLod)이 지운 LOD보다 뒤면 하나 줄이고, 지운 LOD면 바로 앞의
//   직접 만든 LOD(없으면 LOD 0)로 바꾼다. 결과는 0 이상, 그 LOD 번호 이하다.
// - 지운 LOD를 줄이던 LOD는 결과의 크기가 남도록 종료 기준이 쓰는 비율에 (지운 LOD의 수 ÷ 새
//   기준의 수)를 곱한다(1에서 자른다). 줄인 LOD의 수는 기준의 수에 비율과 최대 수를 적용해
//   어림한다.
// minLod·numStreamedLods·lodForCollision과 최대 삼각형·정점 수는 고치지 않는다.
//
// 사용 예:
//   if (auto removed = RemoveStaticMeshLod(mesh, 2); !removed) { return removed; }
//
// 오류: LOD 0이거나 없는 번호면 InvalidArgument(아무것도 쓰지 않는다).
ROCKS_MESHTOOLS_API Result<void> RemoveStaticMeshLod(StaticMesh& mesh, uint32 lod) noexcept;

} // namespace rocks
