#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Renderer/GlobalDistanceFieldClipmaps.h>

// 전역 거리장 표본의 CPU 짝이다(Docs/Design/Renderer 37.5c절 —
// DistanceField/GlobalDistanceFieldCommon.rsh와 같은 식을 double로 계산한다). 시험이 GPU에서 되읽은
// 자원과 CPU로 만든 자원을 읽는 데 쓴다. GPU 샘플러는 보간 계수를 8비트로 줄이므로 이웃 voxel
// 차이의 1/256쯤 다를 수 있다.
//
// 사용 예:
//   GlobalDistanceFieldData field;
//   field.layout = clipmaps.Layout();
//   field.clipmaps = placed;                   // clipmap마다의 자리
//   field.pageTable = table;                   // 읽는 표
//   ...
//   const double cm = DistanceToGlobalSurface(field, worldPosition);
namespace rocks::render {

// 전역 거리장의 내용이다. 배열은 X가 가장 빠르고 그다음 Y, Z다.
struct GlobalDistanceFieldData {
    GlobalDistanceFieldLayout layout;
    Span<const GlobalDistanceFieldClipmap> clipmaps;
    // 읽는 page 표(clipmap마다 page 수만큼)다.
    Span<const uint32> pageTable;
    // R8 atlas 둘과 clipmap을 Z로 쌓은 mip이다.
    Span<const uint8> pageAtlas;
    Span<const uint8> coverageAtlas;
    Span<const uint8> mip;
};

// 위치가 놓인 page의 표 자리(clipmap의 표 안 번호)다. page는 축마다의 번호다.
ROCKS_RENDERER_API uint32 GlobalDistanceFieldPageSlot(const GlobalDistanceFieldLayout& layout,
                                                      const GlobalDistanceFieldClipmap& placed,
                                                      const uint32 (&page)[3]) noexcept;

// world 위치를 가장자리에서 반 voxel 넘게 안에 담는 가장 작은 clipmap이다. 없으면 clipmap 수다.
ROCKS_RENDERER_API uint32 GlobalDistanceFieldClipmapOf(const GlobalDistanceFieldData& field,
                                                       const Vec3d& position) noexcept;

// 위치에 거리를 담은 page가 있는가다. 없으면 표면이 영향 반경보다 멀다(안쪽도 비어 있다).
ROCKS_RENDERER_API bool HasGlobalDistanceFieldPage(const GlobalDistanceFieldData& field,
                                                   const Vec3d& position, uint32 clipmap) noexcept;

// clipmap 하나에서 표면까지의 거리(cm)다. 안쪽이 음수이고 영향 반경으로 잘린다.
ROCKS_RENDERER_API double SampleGlobalDistanceField(const GlobalDistanceFieldData& field,
                                                    const Vec3d& position, uint32 clipmap) noexcept;

// 가까운 표면이 두꺼운 것(1)인가 양면의 얇은 것뿐(0)인가다.
ROCKS_RENDERER_API double SampleGlobalDistanceFieldCoverage(const GlobalDistanceFieldData& field,
                                                            const Vec3d& position,
                                                            uint32 clipmap) noexcept;

// 거친 거리(cm)다. 영향 반경 × mip 배율로 잘린다.
ROCKS_RENDERER_API double SampleGlobalDistanceFieldMip(const GlobalDistanceFieldData& field,
                                                       const Vec3d& position,
                                                       uint32 clipmap) noexcept;

// 가장 가까운 표면까지의 거리(cm)다. 어디에도 없으면 마지막 clipmap의 영향 반경이고, 모든 clipmap의
// 밖이면 0이다.
ROCKS_RENDERER_API double DistanceToGlobalSurface(const GlobalDistanceFieldData& field,
                                                  const Vec3d& position) noexcept;

// 표면의 바깥을 향하는 방향이다. 기울기가 없으면 +Z다.
ROCKS_RENDERER_API Vec3d GlobalDistanceFieldNormal(const GlobalDistanceFieldData& field,
                                                   const Vec3d& position, uint32 clipmap) noexcept;

} // namespace rocks::render
