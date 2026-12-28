#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderTerrainDesc.h>

// 지형 시험 장면 둘(장면 TR — Docs/Design/Renderer 45.2.10절, 장면 TW — Docs/Design/Terrain
// 3.10.4절)이 나눠 쓰는 절차 지형이다: 높이 식, component heightmap mip 사슬, component 렌더 값.
// 지형은 2×2 component(subsection 7칸 둘)이고 격자 좌표는 지형 원점부터의 칸이다.
//
// 사용 예(component 하나를 packet에 넣기):
//   FillTerrainSceneHeightmap(cx, cy, pixels);
//   auto texture = device.CreateTexture(TerrainSceneHeightmapDesc(), pixels.View());
//   add.desc = TerrainSceneDesc(cx, cy, heightmap, materials, lodToMaterial);
namespace sandbox {

inline constexpr rocks::uint32 TerrainSceneSubsectionQuads = 7;
inline constexpr rocks::uint32 TerrainSceneSubsections = 2;
inline constexpr rocks::uint32 TerrainSceneComponentQuads =
    TerrainSceneSubsectionQuads * TerrainSceneSubsections;
inline constexpr rocks::uint32 TerrainSceneComponentGrid = 2;
inline constexpr rocks::int32 TerrainSceneLastLod = 2;
// local → world 배율이다(칸 하나와 높이 1 단위의 cm).
inline constexpr double TerrainSceneQuadSize = 50.0;
// 산마루 heightmap(FillTerrainSceneRidgeHeightmap)의 가운데 높이(local 단위)다.
inline constexpr double TerrainSceneRidgeHeight = 10.0;
// 평평한 heightmap(FillTerrainSceneFlatHeightmap)의 높이(local 단위)다.
inline constexpr double TerrainSceneFlatHeight = 2.0;
// 지형 원점(격자 (0, 0) 꼭짓점의 높이 0)이다(카메라 앞 아래 — 화면 아래쪽).
inline const rocks::Vec3d TerrainSceneOrigin(200.0, -700.0, -350.0);

// 격자 좌표(칸)의 16 bit 높이다(UE DecodePackedHeight의 역 — local 0이 32768, 단위당 128).
rocks::uint16 TerrainScenePackedHeight(double x, double y) noexcept;

// component heightmap 텍스처(BGRA8 16 × 16, mip 5)다.
rocks::graphics::TextureDesc TerrainSceneHeightmapDesc() noexcept;

// component (cx, cy)의 heightmap mip 사슬이다(BGRA8 — B 법선 x, G 높이 아래 byte, R 높이 위 byte,
// A 법선 y, 지형 2.2절). 이웃 component의 경계 정점은 같은 식을 같은 좌표에서 읽어 값이 같다.
// 실패: 할당 실패면 거짓이다.
bool FillTerrainSceneHeightmap(rocks::uint32 cx, rocks::uint32 cy,
                               rocks::Array<rocks::uint8>& out) noexcept;

// 산마루 component heightmap의 mip 사슬이다(장면 TO). local 높이는 양 끝(x = 0, 14)이 0이고
// 가운데(x = 7)가 TerrainSceneRidgeHeight인 곧은 지붕이다. 꺾임이 subsection 경계라 LOD가 바뀌어도
// 마루가 낮아지지 않는다. 실패: 할당 실패면 거짓이다.
bool FillTerrainSceneRidgeHeightmap(rocks::Array<rocks::uint8>& out) noexcept;

// 평평한 component heightmap의 mip 사슬이다(장면 GT·CD). 실패: 할당 실패면 거짓이다.
bool FillTerrainSceneFlatHeightmap(rocks::Array<rocks::uint8>& out) noexcept;

// component (cx, cy)의 렌더 값이다(component마다 제 heightmap). materials·lodToMaterial은 빌린다
// (packet을 적용할 때까지 산다).
rocks::render::TerrainRenderDesc
TerrainSceneDesc(rocks::uint32 cx, rocks::uint32 cy, rocks::render::RenderHandle heightmap,
                 rocks::Span<const rocks::render::RenderMaterialId> materials,
                 rocks::Span<const rocks::uint8> lodToMaterial) noexcept;

// 평평한 heightmap을 읽는 component 하나다. PlaceTerrainSceneFlat이나 PlaceTerrainSceneUpright로
// 자리를 정한다.
rocks::render::TerrainRenderDesc
TerrainSceneFlatDesc(rocks::render::RenderHandle heightmap,
                     rocks::Span<const rocks::render::RenderMaterialId> materials,
                     rocks::Span<const rocks::uint8> lodToMaterial) noexcept;

// desc의 component를 눕힌다. local 상자의 중심이 center이고 칸 하나와 높이 1 단위가 quad cm다.
void PlaceTerrainSceneFlat(const rocks::Vec3d& center, double quad,
                           rocks::render::TerrainRenderDesc& desc) noexcept;

// desc의 component를 카메라(+X를 본다) 앞에 세운다: local X는 위(+Z), Y는 +Y, 높이는 카메라 쪽(−X)
// 이다. 상자의 중심이 center이고 칸 하나와 높이 1 단위가 quad cm다. 변환과 world 경계만 바꾼다.
void PlaceTerrainSceneUpright(const rocks::Vec3d& center, double quad,
                              rocks::render::TerrainRenderDesc& desc) noexcept;

// 네 component가 나눠 읽는 heightmap 텍스처(BGRA8 32 × 32, mip 5)다. component (cx, cy)의 mip
// 사슬은 mip마다 (cx, cy) 번째 사분면에 있다.
rocks::graphics::TextureDesc TerrainSceneSharedHeightmapDesc() noexcept;

// 위 텍스처의 mip 사슬이다. 실패: 할당 실패면 거짓이다.
bool FillTerrainSceneSharedHeightmap(rocks::Array<rocks::uint8>& out) noexcept;

// TerrainSceneDesc와 같고 heightmap만 나눠 읽는 텍스처다(UV bias가 component마다 다르다).
rocks::render::TerrainRenderDesc
TerrainSceneSharedDesc(rocks::uint32 cx, rocks::uint32 cy, rocks::render::RenderHandle heightmap,
                       rocks::Span<const rocks::render::RenderMaterialId> materials,
                       rocks::Span<const rocks::uint8> lodToMaterial) noexcept;

// component (cx, cy)의 높이 묶음(TerrainRenderDesc::heightBlocks — 배치는
// TerrainHeightBlocks.h)이다. 그리는 LOD의 정점을 모두 센다. 실패: 할당 실패면 거짓이다.
bool FillTerrainSceneHeightBlocks(rocks::uint32 cx, rocks::uint32 cy,
                                  rocks::Array<rocks::Vec2>& out) noexcept;

} // namespace sandbox
