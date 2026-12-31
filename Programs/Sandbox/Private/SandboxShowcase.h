#pragma once

#include <Base/Types.h>

namespace sandbox {

// 기본 맵 대신 채우는 쇼케이스다(`--showcase <name>`).
enum class SandboxShowcase : rocks::uint8 {
    // 기본 맵(PlayerStart·cube·바닥·광원)이다.
    None,
    // 머티리얼 쇼케이스(`--showcase materials` — Docs/Design/MaterialSystem 20장)다.
    Materials,
    // 공중 항모 데모(`--showcase sky-carrier` — Docs/Design/SkyCarrierDemo.ko.md)다.
    SkyCarrier,
    // 조명 확인용 방(`--showcase lighting-room` — Docs/Design/LightingRoom.ko.md)이다.
    LightingRoom,
    // 텍스처 스트리밍 시험 장면(`--showcase texture-streaming` — Docs/Design/TextureStreaming
    // 5.9.2절)과, 스트리밍하지 않는 짝 텍스처로 그리는 같은 장면(`…-whole`)이다.
    TextureStreaming,
    TextureStreamingWhole,
    // 지형 구멍 장면(`--showcase terrain-holes` — Docs/Design/Terrain 14.7.4절)이다.
    TerrainHoles,
    // 산맥 장면(`--showcase terrain-mountain` — Docs/Design/Terrain 14.7.5절)이다.
    TerrainMountain,
    // 지형 편집 표시 장면(`--showcase terrain-display` — Docs/Design/Terrain 7.8.6절)이다.
    TerrainDisplay,
    // 공중 항모 데모가 활공하는 골짜기(`--showcase sky-carrier-valley` —
    // Docs/Design/SkyCarrierGlide.ko.md)다.
    // `--save-level`로 데모가 읽는 레벨을 만든다.
    SkyCarrierValley,
};

// SkyCarrierContent 쿠킹과 그래픽스 옵션창을 쓰는 데모인가다.
inline bool IsDemoShowcase(SandboxShowcase showcase) noexcept {
    return showcase == SandboxShowcase::SkyCarrier || showcase == SandboxShowcase::LightingRoom;
}

// 텍스처 스트리밍 시험 장면인가다.
constexpr bool IsTextureStreamingShowcase(SandboxShowcase showcase) noexcept {
    return showcase == SandboxShowcase::TextureStreaming ||
           showcase == SandboxShowcase::TextureStreamingWhole;
}

// 에디터 에셋 소스로만 도는 쇼케이스(SourceShowcase)인지다. SandboxSource 타깃에만 있다.
constexpr bool IsSourceShowcase(SandboxShowcase showcase) noexcept {
    return showcase == SandboxShowcase::TerrainHoles ||
           showcase == SandboxShowcase::TerrainMountain ||
           showcase == SandboxShowcase::TerrainDisplay ||
           showcase == SandboxShowcase::SkyCarrierValley;
}

} // namespace sandbox
