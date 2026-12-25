#pragma once

#include <Core/Containers/Span.h>

// 자동 LOD 화면 크기다(Docs/Design/MeshAnimationAssets 5.5.2절 8, UE
// FStaticMeshRenderData::ResolveSectionInfo).
namespace rocks {

// 자동 화면 크기의 LOD 0 값과 거듭제곱 밑이다(UE UE::StaticMesh::Private::Constants
// LOD0ScreenSize·AutoComputeLODPowerBase — StaticMesh.cpp).
inline constexpr float StaticMeshLod0ScreenSize = 2.0f;
inline constexpr float StaticMeshAutoLodPowerBase = 0.75f;

// LOD 하나의 축소 오차와 허용 오차다.
struct StaticMeshLodScreenError {
    // 축소가 만든 오차(cm)다(StaticMeshBuildResult maxDeviation). 0 이하면 줄이지 않은 LOD다.
    float maxDeviation = 0.0f;
    // 그 오차가 화면에서 몇 픽셀까지 보여도 되는지다(MeshReductionSettings pixelError).
    float pixelError = 8.0f;
};

// 자동 LOD 화면 크기를 out에 채운다. LOD 0은 StaticMeshLod0ScreenSize다. LOD i는
// - 줄인 LOD면 1920×1080·시야각 90도에서 오차가 pixelError 픽셀로 보이는 거리의 화면 크기,
// - 아니면 0.75^i다.
// 앞 LOD보다 크면 앞 값의 절반이다. errors가 out보다 짧으면 나머지는 줄이지 않은 LOD로 본다.
//
// 사용 예:
//   const StaticMeshLodScreenError errors[] = {{}, {lod1.maxDeviation, 8.0f}};
//   float sizes[2] = {};
//   StaticMeshAutoScreenSizes(errors, bounds.sphereRadius, sizes);
ROCKS_MESHTOOLS_API void StaticMeshAutoScreenSizes(Span<const StaticMeshLodScreenError> errors,
                                                   double sphereRadius, Span<float> out) noexcept;

// 줄인 LOD가 없는 메시의 자동 화면 크기다(LOD 번호만으로 정해진다).
//
// 사용 예:
//   float sizes[StaticMeshMaxLods] = {};
//   StaticMeshAutoScreenSizes(Span<float>(sizes, lodCount));
ROCKS_MESHTOOLS_API void StaticMeshAutoScreenSizes(Span<float> out) noexcept;

} // namespace rocks
