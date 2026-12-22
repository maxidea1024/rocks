#pragma once

#include <Base/Types.h>

namespace sandbox {

// 기본 맵 대신 채우는 쇼케이스다(`--showcase <name>`).
enum class SandboxShowcase : rocks::uint8 {
    // 기본 맵(PlayerStart·cube·바닥·광원)이다.
    None,
    // 머티리얼 쇼케이스(`--showcase materials` — Docs/Design/MaterialSystem 20장)다.
    Materials,
    // 지형 구멍 장면(`--showcase terrain-holes` — Docs/Design/Terrain 14.7.4절)이다. 에디터 에셋
    // 소스로만 돈다(SandboxSource 타깃).
    TerrainHoles,
};

} // namespace sandbox
