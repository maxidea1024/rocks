#pragma once

#include <Base/Guid.h>
#include <Object/AssetId.h>

namespace sandbox {

// Sandbox 맵이 쓰는 시험 콘텐츠 에셋이다(Programs/Sandbox/TestContent/Content). 쿠킹에 없으면(엔진
// 전용 쿠킹) 메시 로드가 Warning을 남기고 그리지 않는다. 지형 프로젝트(TestContentTerrain)에도 같은
// id의 사본이 있다(Docs/Design/Terrain 12.1.1절).

// 한 변 100 cm 정육면체와 정사각형 평면이다(Meshes/SM_Cube·SM_Plane).
inline constexpr rocks::AssetId SandboxCubeMesh{
    rocks::Guid{0x47af4bbbfb354535ull, 0x956f52a01b8ca40aull}};
inline constexpr rocks::AssetId SandboxPlaneMesh{
    rocks::Guid{0x74d9c9a9762f436aull, 0xaa3460b541a78ff7ull}};

// DefaultLit 상수 머티리얼이다(Materials/M_LitConstant — Renderer 24.5절 RS1d·RS1e).
inline constexpr rocks::AssetId SandboxLitMaterial{
    rocks::Guid{0x11402a51dd1d41ebull, 0x9a5307fe364c439dull}};

// 구멍을 뚫을 수 있는 지형 머티리얼이다(Materials/M_TerrainHoles — Docs/Design/Terrain 14.7.4절).
inline constexpr rocks::AssetId SandboxTerrainHolesMaterial{
    rocks::Guid{0x7c1f9a523d844e6bull, 0xb0a75e2d91c8f463ull}};

} // namespace sandbox
