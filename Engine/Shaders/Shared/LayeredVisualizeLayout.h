// 다층 표면 시각화의 종류, 표의 줄, 글자 자리다(Docs/Design/LayeredSurface 13장). 셰이더
// (Layered/LayeredVisualize.rsf)와 C++의 글자(Renderer/LayeredVisualizeLabels.h)가 같은 값을 쓴다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_LAYERED_VISUALIZE_UINT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_LAYERED_VISUALIZE_UINT inline constexpr rocks::uint32
#endif

// ---- 종류(LayeredVisualization과 같은 값) ----
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeProperties = 1;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeClosureCount = 2;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeByteCount = 3;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeStorageKind = 4;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeClosures = 5;

// ---- 화소의 배치 ----
// 0–7은 LayeredKind*와 같다. 9–13은 LayeredDedicated*에 8을 더한 것이다.
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeKindSpecial = 8;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeKindDedicated = 8;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeKindRoughRefraction = 14;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeKindGBuffer = 15;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeKindCount = 16;

// ---- 글자 자리(픽셀) ----
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeTextX = 20;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeTitleY = 20;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeTableY = 56;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowStep = 12;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeGlyphSize = 8;
// 색 표본 한 변과 그 이름의 x다.
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeSwatchSize = 9;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeLegendNameX = 36;
// 표의 값이 시작하는 x와, closure 열 하나의 글자 수, 숫자 하나의 글자 수다.
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeValueX = 188;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeColumnGlyphs = 22;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeNumberGlyphs = 7;
// 열이 화면 폭을 넘으면 아래 묶음으로 간다.
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeMaxBlocks = 2;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeBlockGap = 12;

// ---- 표의 화소 줄 ----
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowPixel = 0;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowStorage = 1;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowClosures = 2;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowBytes = 3;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowSharedNormals = 4;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowOcclusion = 5;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowTopRoughness = 6;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowTopNormal = 7;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizePixelRows = 8;

// ---- 표의 closure 줄 ----
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowClosure = 0;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowWeight = 1;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowDiffuse = 2;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowF0 = 3;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowF90 = 4;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowNormal = 5;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowRoughness = 6;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowAnisotropy = 7;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowHaze = 8;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowTransmittanceAbove = 9;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowCoverageAbove = 10;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowScattering = 11;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowMeanFreePath = 12;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowScatterProfile = 13;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowPhase = 14;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowThin = 15;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowFuzzColor = 16;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowFuzz = 17;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowGlintDensity = 18;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowSpecularProfile = 19;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeRowModelValues = 20;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeClosureRows = 21;

// ---- Closures의 칸 ----
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeTileColumns = 3;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeTileRows = 3;

// 첫 closure 묶음의 y와 묶음 하나의 높이다.
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeBlockY =
    LayeredVisualizeTableY + LayeredVisualizePixelRows * LayeredVisualizeRowStep +
    LayeredVisualizeBlockGap;
ROCKS_LAYERED_VISUALIZE_UINT LayeredVisualizeBlockHeight =
    LayeredVisualizeClosureRows * LayeredVisualizeRowStep + LayeredVisualizeBlockGap;

ROCKS_SHADER_STATIC_ASSERT(LayeredVisualizeGlyphSize < LayeredVisualizeRowStep,
                           "a table row holds one line of text");
ROCKS_SHADER_STATIC_ASSERT(LayeredVisualizeNumberGlyphs * 3 < LayeredVisualizeColumnGlyphs,
                           "a closure column holds three numbers");

#undef ROCKS_LAYERED_VISUALIZE_UINT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
