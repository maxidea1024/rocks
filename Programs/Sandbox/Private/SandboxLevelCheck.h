#pragma once

#include <Base/Types.h>

namespace sandbox {

// 열린 레벨에 돌릴 레벨 검사다(`--level-check=<이름>` — Docs/Design/Plume/10-Renderers/
// 10.20-Pu6eSandboxScene.ko.md 10.20.4절).
enum class SandboxLevelCheck : rocks::uint8 {
    // 검사하지 않는다.
    None,
    // Plume 스프라이트 장면(`plume-sprites` — `/Game/Maps/PlumeSprites`)이다.
    PlumeSprites,
};

} // namespace sandbox
