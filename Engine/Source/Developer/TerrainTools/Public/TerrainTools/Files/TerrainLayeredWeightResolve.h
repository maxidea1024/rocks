#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

struct TerrainLayeredWeights;

// "나머지" 방식의 weight 파일들을 보통의 weight로 푼다(Docs/Design/Terrain 8.10.6절 — UE
// ELandscapeImportAlphamapType::Layered). 이 방식에서 layer의 값은 위 layer들이 남긴 자리 가운데
// 차지하는 비율이다. 위에서부터 0.5, 0.6, 1.0이면 50%, 30%, 20%다:
// 값 = 파일의 값 · ∏(1 − 위 layer들의 파일의 값 / 255)(반올림). 맨 아래가 255면 합은 255에서
// layer마다의 반올림만큼만 다르다.
//
// 인자: layers는 아래에서 위로의 순서다(지형 목록의 순서 — 마지막이 맨 위). 값을 제자리에서 바꾼다.
// 오류: 값의 수가 서로 다르면 InvalidArgument이고 아무것도 바꾸지 않는다. 비었으면 성공이다.
//
// 사용 예:
//   TerrainLayeredWeights layers[] = {{.values = grass.View()}, {.values = snow.View()}};
//   auto resolved = ResolveLayeredWeights(Span<const TerrainLayeredWeights>(layers));
//
// 수명: layers와 그 값은 호출 동안만 쓴다.
ROCKS_TERRAINTOOLS_API Result<void>
ResolveLayeredWeights(Span<const TerrainLayeredWeights> layers) noexcept;

} // namespace rocks
