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
};

// SkyCarrierContent 쿠킹과 그래픽스 옵션창을 쓰는 데모인가다.
inline bool IsDemoShowcase(SandboxShowcase showcase) noexcept {
    return showcase == SandboxShowcase::SkyCarrier || showcase == SandboxShowcase::LightingRoom;
}

} // namespace sandbox
