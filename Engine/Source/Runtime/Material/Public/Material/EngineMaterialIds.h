#pragma once

#include <Object/AssetId.h>

// 엔진 기본 머티리얼의 고정 AssetId다(Docs/Design/MaterialSystem 11.3절 EC4b, AssetSystem 10.4절
// EC4). 에셋은 `/Engine/Materials/M_DefaultSurface`(원본 Engine/SourceArt/Materials/
// M_DefaultSurface.rmaterial)이고 `Engine/Config/EngineContent.json5`의 필수 항목이라 모든 쿠킹에
// 든다. 시험 MaterialCook_EngineDefaultMaterialAsset이 이 상수와 표 항목을 대조한다.
// 패키지 형식 판을 올리면(옛 판은 하위 호환 없이 거부) 원본에서 이 id로 다시 임포트한다
// (`asset-import /Engine/Materials/M_DefaultSurface <원본> --asset-id=740a1bef-3301-4c55-bd57-
// 1e11ac78a5f3` — AssetSystem A2g). 이 값과 표 항목은 그대로 둔다.
//
// 사용 예(렌더러 — 엔진 시작 gate 뒤 기본 머티리얼 lease, Renderer 23.6절 RS0b5):
//   auto material = assets.Find(EngineDefaultSurfaceMaterialId);
namespace rocks {

// Surface 영역 기본 머티리얼이다(DefaultLit 100cm 격자).
inline constexpr AssetId EngineDefaultSurfaceMaterialId{
    Guid{0x740a1bef33014c55ull, 0xbd571e11ac78a5f3ull}};

// 정점 색을 그대로 보이는 머티리얼이다(`/Engine/Materials/M_VertexColor`, 원본
// Engine/SourceArt/Materials/M_VertexColor.rmaterial — Docs/Design/DynamicMesh 6.6절). 이것도
// 필수 항목이고, 다시 임포트할 때 이 id를 준다.
inline constexpr AssetId EngineVertexColorMaterialId{
    Guid{0xb954623906024339ull, 0x843c30b748eb1464ull}};

// 머티리얼을 정하지 않은 월드 글자(TextRenderComponent)의 머티리얼이다
// (`/Engine/Materials/M_TextOpaque`, 원본 Engine/SourceArt/Materials/M_TextOpaque.rmaterial —
// Docs/Design/Font 18.8절). 이것도 필수 항목이고, 다시 임포트할 때 이 id를 준다.
inline constexpr AssetId EngineTextMaterialId{Guid{0x4f0c7a5293de4b1bull, 0x8e642d9a51c6f037ull}};

} // namespace rocks
