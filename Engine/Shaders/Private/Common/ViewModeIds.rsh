// 편집 보기 모드 값이다(Docs/Design/Renderer 42절 RN6 — UE EViewModeIndex, C++ RenderViewMode와 같다). View 상수
// viewMode와 비교한다. 정점 입력(법선 재정의 — 42.5b절 RN6b)이 표면 셰이딩 없이 쓰도록 값만 둔다.
#pragma once

static const uint ViewModeLit = 0u;
static const uint ViewModeUnlitValue = 1u;
static const uint ViewModeWireframe = 2u;
static const uint ViewModeDetailLighting = 3u;
static const uint ViewModeLightingOnly = 4u;
static const uint ViewModeReflections = 5u;
static const uint ViewModeLightmapDensity = 6u;
static const uint ViewModeStationaryLightOverlap = 7u;
static const uint ViewModeLightmapTexels = 8u;
static const uint ViewModeVirtualTextureResidency = 9u;
static const uint ViewModeVirtualTexturePages = 10u;
