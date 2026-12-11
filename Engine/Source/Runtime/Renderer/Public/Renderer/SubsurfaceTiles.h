#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 화면 공간 산란 타일 분류의 CPU 쪽이다(Docs/Design/Renderer 32.8.3절 RS9b3a — UE ClassifySSSTiles·
// PostProcessSubsurfaceTile.usf, PostProcessSubsurfaceCommon.ush). 산란 viewport·타일 차원·결정적
// 목록 순서·Burley 중심 표본 CDF를 GPU 분류 CS(SubsurfaceTile.rsf)와 같은 식으로 계산한다. 렌더러가
// pass 크기를 정하고, 시험이 GPU 목록의 기준으로 쓴다.
//
// 사용 예(view 하나):
//   const render::SubsurfaceViewport viewport =
//       render::ComputeSubsurfaceViewport(view.viewRectMin, view.renderSize, extent, halfRes);
//   const IntVec2 tiles = render::SubsurfaceTileDimension(viewport);
//   render::SubsurfaceTileLists lists(allocator);
//   (void)render::BuildSubsurfaceTileLists(flags.View(), tiles, lists);
namespace rocks::render {

// 타일 종류 수다(엔진 셰이더 Shared/SubsurfaceTileLayout.h SubsurfaceTileTypeCount와 같다 — 공개
// 머리는 셰이더 Shared를 include하지 않는다. 종류 번호도 그 파일의 SubsurfaceTileType*이다).
inline constexpr uint32 SubsurfaceTileKinds = 5;
// 종류 번호(UE ETileType 순)와 타일 표지 비트다(같은 파일의 SubsurfaceTileType*·SubsurfaceTileFlag*
// 값).
inline constexpr uint32 SubsurfaceTileKindAfis = 0;
inline constexpr uint32 SubsurfaceTileKindSeparable = 1;
inline constexpr uint32 SubsurfaceTileKindPassthrough = 2;
inline constexpr uint32 SubsurfaceTileKindAllNonPassthrough = 3;
inline constexpr uint32 SubsurfaceTileKindAll = 4;
inline constexpr uint32 SubsurfaceTileScatterBit = 1;
inline constexpr uint32 SubsurfaceTilePassthroughBit = 2;

// 산란 텍스처의 viewport다(UE GetDownscaledViewport): 사각형 왼쪽 위·크기와 텍스처 extent(픽셀)다.
struct SubsurfaceViewport {
    IntVec2 rectMin;
    IntVec2 rectSize;
    IntVec2 extent;
};

// view 사각형(viewRectMin·renderSize)과 장면 extent에서 산란 viewport를 만든다. FullRes는 그대로,
// HalfRes는 사각형 min ⌊÷ 2⌋·max ⌈÷ 2⌉(UE GetDownscaledRect)와 extent ⌈÷ 2⌉(UE
// FIntPoint::DivideAndRoundUp)다.
ROCKS_RENDERER_API SubsurfaceViewport ComputeSubsurfaceViewport(IntVec2 viewRectMin,
                                                                IntVec2 renderSize,
                                                                IntVec2 sceneExtent,
                                                                bool halfRes) noexcept;

// 타일 차원(⌈viewport 크기 ÷ SubsurfaceTileSize⌉)이다.
ROCKS_RENDERER_API IntVec2 SubsurfaceTileDimension(const SubsurfaceViewport& viewport) noexcept;

// compaction 블록 안 번호 index(0 ≤ index < 블록 한 변²)의 타일 offset이다(UE ZOrder2D — 짝수
// 비트가 x, 홀수 비트가 y).
ROCKS_RENDERER_API IntVec2 SubsurfaceTileZOrder(uint32 index) noexcept;

// 목록 원소(x | y << 12 — UE PackTileCoord12bits)다.
ROCKS_RENDERER_API uint32 PackSubsurfaceTileCoord(uint32 x, uint32 y) noexcept;

// 타일 목록이다: lists는 종류마다 타일 수 칸(SubsurfaceTileType* 순)이고 counts는 종류별 개수다.
struct SubsurfaceTileLists {
    explicit SubsurfaceTileLists(Allocator& allocator) noexcept : lists(allocator) {
    }

    Array<uint32> lists;
    uint32 counts[SubsurfaceTileKinds] = {};
};

// 타일 표지(행 우선, 비트 SubsurfaceTileFlag*)에서 목록을 만든다. 순서는 GPU
// SubsurfaceTileListCompute와 같다: 블록(한 변 SubsurfaceTileBlockSize 타일)은 행 우선, 블록 안은
// Z-order다. 종류: 산란 → All, 산란 ∧ passthrough → Passthrough, 산란 ∧ ¬passthrough →
// AllNonPassthrough(AFIS·Separable은 0 — RS9b4). 실패: flags 크기가 타일 수와 다름
// InvalidArgument, 할당 실패 OutOfMemory.
ROCKS_RENDERER_API Result<void> BuildSubsurfaceTileLists(Span<const uint32> flags,
                                                         IntVec2 tileDimension,
                                                         SubsurfaceTileLists& out) noexcept;

// Burley 산란 입력이다(UE FBurleyParameter — GBuffer 판 GetBurleyParameters): 표면 albedo, 표본용
// DMFP(mm, opacity를 곱한 값), world unit scale(mm), opacity다.
struct SubsurfaceBurleyParameters {
    Vec4d surfaceAlbedo;
    Vec4d diffuseMeanFreePath;
    double worldUnitScale = 0.0;
    double surfaceOpacity = 0.0;
};

// atlas 행의 Tint·scale 열(a = world unit scale 인코딩), 표면 albedo 열, DMFP 열(인코딩)과 GBuffer
// D opacity로 Burley 입력을 만든다(UE GetBurleyParameters — DMFP 해독 × opacity, world unit scale
// 해독 × 10).
ROCKS_RENDERER_API SubsurfaceBurleyParameters
MakeSubsurfaceBurleyParameters(const Vec4d& tintScale, const Vec4d& surfaceAlbedo,
                               const Vec4d& encodedDiffuseMeanFreePath, double opacity) noexcept;

// 중심 표본 CDF다(UE CalculateBurleyScale·CalculateCenterSampleRadiusInMM·
// CalculateCenterSampleCdf — 산란 텍스처의 viewport 크기·extent, 선형 깊이 depth > 0,
// sssScaleX = 투영 M[0][0] × 산란 배율 ÷ 커널 크기 × 0.5). 산란이 한 픽셀 안에 다 들어갈수록 1에
// 가깝다. opacity 0이면 1이다.
ROCKS_RENDERER_API double SubsurfaceCenterSampleCdf(const SubsurfaceBurleyParameters& parameters,
                                                    double depth, double sssScaleX,
                                                    Vec2d viewportSize, Vec2d extent) noexcept;

// 효과 있는 산란인가다(UE IsEffectiveSSS): 깊이 > 0이고 중심 CDF < 문턱이다.
ROCKS_RENDERER_API bool IsEffectiveSubsurface(const SubsurfaceBurleyParameters& parameters,
                                              double depth, double sssScaleX, Vec2d viewportSize,
                                              Vec2d extent, double subpixelThreshold) noexcept;

// 산란 상수 SSSScaleX(UE GetSubsurfaceCommonParameters)다.
ROCKS_RENDERER_API double SubsurfaceScaleX(double projection00, double subsurfaceScale) noexcept;

} // namespace rocks::render
