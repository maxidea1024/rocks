## 1. 한눈에 보기

정의는 사용하는 곳(.cpp) 근처에 한 문장으로 쓰고, 모듈 등록 함수에 한 줄로 올린다. 읽기는 `.Get()`이다.

```cpp
#include <Config/CVar.h>

namespace rocks::render {

// 정의: 이름·기본값·도움말이 필수이고, 나머지는 필요한 것만 잇는다.
CVar<float> ShadowDistance = cvar::Var("render.shadow.distance", 8000.f)
    .Help("Max shadow distance (cm)").Range(500, 20000).Clamp();

CVar<ShadowQuality> ShadowQualityLevel = cvar::Var("render.shadow.quality", ShadowQuality::High)
    .Help("Shadow quality level");

BootCVar<String> GraphicsBackend = cvar::Boot("render.backend", "vulkan")
    .Help("Graphics backend");

CVar<bool> GodMode = cvar::Var("game.god", false).Help("Invulnerable player").Cheat();

// 모듈 등록 함수(모듈마다 이미 있는 자리)에 한 줄.
Result<void> RegisterRenderVars(ConfigContext& config) noexcept {
    return config.Register(ShadowDistance, ShadowQualityLevel, GraphicsBackend, GodMode);
}

// 사용: 어느 lane에서든 같은 모양이다. 잠금·할당·문자열 비교가 없다.
void SetupShadows(const World& world) noexcept {
    const float distance = ShadowDistance.Get();
    const float worldDistance = ShadowDistance.Get(world.CVarScope());
    ...
}

} // namespace rocks::render
```

치트 명령도 같은 모양이다. 인자는 함수 매개변수 타입에서 읽는다.

```cpp
Result<void> Teleport(cvar::CommandContext& context, Vec3 location) noexcept;

ConsoleCommand TeleportCommand = cvar::Command<&Teleport>("cheat.teleport")
    .Help("Teleport the local player").Cheat();
```

콘솔에서는 `render.shadow.distance 3000`, `render.shadow.distance ?`, `cheat.teleport 0 0 100`처럼 쓴다(14절).
