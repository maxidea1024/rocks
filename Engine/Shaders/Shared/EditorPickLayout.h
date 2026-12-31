// 편집 picking 결과 텍스처 배치다(Docs/Design/Renderer 49.4절 SP-RN2a). HLSL(EditorPick.rsf)과 C++
// 해석(RenderData DecodeEditorPickResult)이 같은 번호를 쓴다. texel 하나가 uint32 하나다(RGBA8 byte
// 순 R·G·B·A = little endian). 배치를 바꾸면 형식 번호를 올린다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_EDITOR_PICK_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_EDITOR_PICK_CONSTANT inline constexpr rocks::uint32
#endif

// 결과 텍스처 폭(texel)이다. 높이는 ceil((헤더 + 항목 × 5) / 폭)이다.
ROCKS_EDITOR_PICK_CONSTANT EditorPickResultWidth = 1024;
// 헤더 texel 수와 항목 하나의 texel 수(인스턴스 id index, generation, 묶음의 자리, 자리 세대,
// 섹션과 LOD)다. 묶음의 인스턴스가 아니면 자리와 세대가 0이다. 섹션과 LOD는 점 항목에만
// 있다(49.10절): 아래 16 bit가 섹션 + 1, 그 위 4 bit가 LOD + 1이다.
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderTexels = 16;
ROCKS_EDITOR_PICK_CONSTANT EditorPickEntryTexels = 5;
// "GPU 행 → id" 버퍼의 행 하나가 쓰는 uint 수다(항목의 앞 넷).
ROCKS_EDITOR_PICK_CONSTANT EditorPickInstanceIdWords = 4;
// 헤더 첫 값("PICK")과 형식 번호다(형식 6 — 묶음의 자리(55.5절 RSI3a), 섹션과 LOD 번호(49.10절)를
// 함께 싣는다).
ROCKS_EDITOR_PICK_CONSTANT EditorPickMagic = 0x4B434950u;
ROCKS_EDITOR_PICK_CONSTANT EditorPickFormatVersion = 6;
// 헤더 texel 번호다.
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderMagic = 0;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderVersion = 1;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderRequestLow = 2;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderRequestHigh = 3;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderViewIndex = 4;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderViewGeneration = 5;
// kind | status << 8이다.
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderKindStatus = 6;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderOriginX = 7;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderOriginY = 8;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderSizeX = 9;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderSizeY = 10;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderCount = 11;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderDepthValid = 12;
// 장면 깊이(view 거리 cm)의 float bit다.
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderSceneDepth = 13;
// 판정 packet의 프레임 번호 하위·상위다(요소 id는 그 packet 기준 — 호스트가 그 프레임 표를 찾는다).
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderFrameLow = 14;
ROCKS_EDITOR_PICK_CONSTANT EditorPickHeaderFrameHigh = 15;
// 편집 요소 hit proxy(49.8절 SP-RN2c)다. hit proxy 픽셀 값의 bit 31이 요소 마커이고 아래 bit가 요소
// id(1부터)다. 결과 항목은 (요소 id, 요소 generation)이다 — 인스턴스 generation은 이 값이 되지
// 않는다.
ROCKS_EDITOR_PICK_CONSTANT EditorPickElementMarker = 0x80000000u;
ROCKS_EDITOR_PICK_CONSTANT EditorPickElementIdMask = EditorPickElementMarker - 1u;
ROCKS_EDITOR_PICK_CONSTANT EditorPickElementGenerationValue =
    EditorPickElementMarker | EditorPickElementIdMask;
// 지형 항목 마커다(45.2.13절 TNR1e). 결과 항목의 index bit 31이 서 있고 generation이 요소 값이
// 아니면 아래 bit가 지형 id index다. 행 → id 버퍼가 이 비트를 담고 모음 CS는 값을 그대로 옮긴다.
ROCKS_EDITOR_PICK_CONSTANT EditorPickTerrainMarker = 0x80000000u;
// packet 하나의 요소 id 상한이다(1–2^20).
ROCKS_EDITOR_PICK_CONSTANT EditorPickMaxElementProxiesValue = 1u << 20;
// 섹션 번호(49.10절 SP-RN2d)다. hit proxy pass의 둘째 대상과 결과 항목 다섯째 texel이 섹션 + 1을
// 쓴다(0 = 섹션 없음 — 빈 칸·편집 요소·사각형 결과). 16 bit라 가장 큰 값이 이것이다.
ROCKS_EDITOR_PICK_CONSTANT EditorPickMaxSectionValue = 0xFFFFu;
// LOD 번호다. hit proxy pass의 둘째 대상 B와 결과 항목 다섯째 texel이 LOD + 1을 쓴다(0 = LOD 없음 —
// 카메라가 인스턴스마다 LOD를 고른 묶음만 있다, 55.6절). 가장 큰 값이 이것이다(C++
// RenderMaxInstanceLods).
ROCKS_EDITOR_PICK_CONSTANT EditorPickMaxLodValue = 8;
ROCKS_EDITOR_PICK_CONSTANT EditorPickEntryLodShift = 16;
// hit proxy 드로우가 섹션 + 1과 LOD + 1을 싣는 MeshDraw.drawFlags의 시작 bit다(LOD는 4 bit, 아래 12
// bit는 MeshDrawFlag*).
ROCKS_EDITOR_PICK_CONSTANT EditorPickDrawSectionShift = 16;
ROCKS_EDITOR_PICK_CONSTANT EditorPickDrawLodShift = 12;
ROCKS_EDITOR_PICK_CONSTANT EditorPickDrawLodMask = 0xFu;
// 요청 종류·상태 값(EditorPickKind·EditorPickStatus와 같다)이다.
ROCKS_EDITOR_PICK_CONSTANT EditorPickKindPointValue = 0;
ROCKS_EDITOR_PICK_CONSTANT EditorPickKindRectValue = 1;
ROCKS_EDITOR_PICK_CONSTANT EditorPickStatusOkValue = 0;
ROCKS_EDITOR_PICK_CONSTANT EditorPickStatusRejectedValue = 1;
// 모음 CS 묶음 크기다(점·사각형 표시는 8×8, 사각형 모으기는 64).
ROCKS_EDITOR_PICK_CONSTANT EditorPickGroupSize = 8;
ROCKS_EDITOR_PICK_CONSTANT EditorPickCompactGroupSize = 64;

// 선택 코드(R8 — UE EditorSelection stencil 식, SceneHitProxyRendering.cpp:1112–1186)다: 색 index 3
// bit(위) + 고유 id 5 bit. 선택(색 0)은 예약값(UE EEditorSelectionStencilValues::COUNT 4) 위 id를
// 쓴다.
ROCKS_EDITOR_PICK_CONSTANT EditorSelectionColorShift = 5;
ROCKS_EDITOR_PICK_CONSTANT EditorSelectionUniqueIds = 32;
ROCKS_EDITOR_PICK_CONSTANT EditorSelectionReservedIds = 4;
ROCKS_EDITOR_PICK_CONSTANT EditorSelectionColorSelected = 0;
ROCKS_EDITOR_PICK_CONSTANT EditorSelectionColorSubdued = 1;

#undef ROCKS_EDITOR_PICK_CONSTANT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
