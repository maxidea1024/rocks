#pragma once

#include <Object/AssetId.h>

// 엔진 기본 머티리얼의 고정 AssetId다(Docs/Design/MaterialSystem 11.3절 EC4b, AssetSystem 10.4절
// EC4). 에셋은 `/Engine/Materials/M_DefaultSurface`(원본 Engine/SourceArt/Materials/
// M_DefaultSurface.rmaterial)이고 `Engine/Config/EngineContent.json`의 필수 항목이라 모든 쿠킹에
// 든다. 시험 MaterialCook_EngineDefaultMaterialAsset이 이 상수와 표 항목을 대조한다.
//
// 사용 예(렌더러 — 엔진 시작 gate 뒤 기본 머티리얼 lease, Renderer 23.6절 RS0b5):
//   auto material = assets.Find(EngineDefaultSurfaceMaterialId);
namespace rocks {

// Surface 영역 기본 머티리얼이다(Unlit 격자 — lit pass가 생기면 DefaultLit로 바뀐다).
inline constexpr AssetId EngineDefaultSurfaceMaterialId{
    Guid{0x4d1fee80428d460aull, 0x83e63fc9d6fc8202ull}};

} // namespace rocks
