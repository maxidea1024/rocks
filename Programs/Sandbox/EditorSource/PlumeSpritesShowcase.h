#pragma once

#include "PlumeSpritesLevelCheck.h"
#include "SourceShowcase.h"

#include <Core/Memory/Allocator.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace sandbox {

// Plume 스프라이트 장면이다(`--showcase plume-sprites` — Docs/Design/Plume/10-Renderers/
// 10.20-Pu6eSandboxScene.ko.md 10.20.3절). unlit 벽 둘 사이에 효과 넷(PS_SpriteBasic·
// PS_SpriteDepthSort·PS_SpriteOrderHint·PS_SpriteMany)을 정한 차례로 두고, 시점은 view 태그
// `PlumeView`인 PlayerStart와 카메라 Actor 둘(태그 `PlumeCameraA`·`PlumeCameraB` — 배치는
// PlumeSpritesScene.h)이다. 효과마다 `Actor` 하나에 `EffectComponent`를 root로 둔다(`EffectActor`는
// 생성 함수 전용이라 저장되지 않는다 — PUD192). PS_SpriteMany는 자동 활성 거짓이다.
//
// `--save-level`은 SaveAssets로 시스템 패키지 넷을 `/Game/Plume/` 아래에 먼저 저장하고(같은
// AssetId로 덮어쓴다 — PUD451), 그다음 레벨을 저장한다. 실행 모드는 저장된 패키지를 읽는다. 없으면
// Populate가 Error("run --save-level first")로 실패한다. 단계 구동·캡처·판정은 쿠킹 Sandbox
// `--level-check=plume-sprites`와 같은 레벨 검사(PlumeSpritesLevelCheck)가 하고, 이 객체의 Update·
// LeaveWorld·Finish는 그것을 그대로 부른다(10.20.4절 PUD458).
class PlumeSpritesShowcase final : public SourceShowcase {
public:
    // allocator와 packages(소스 프로젝트의 에디터 패키지 집합)는 이 객체보다 오래 산다.
    // capturePath는 null이거나 이 객체보다 오래 사는 `--capture` 경로다(레벨 검사가 단계 화면을 그
    // 이름 뒤에 말을 붙여 쓴다).
    PlumeSpritesShowcase(rocks::Allocator& allocator, rocks::EditorPackageSet& packages,
                         const char* capturePath) noexcept;

    rocks::Result<void> SaveAssets(const rocks::AssetDatabaseLock& lock) noexcept override;
    rocks::Result<void> Populate(rocks::World& world) noexcept override;
    bool Update(const SourceShowcaseFrame& frame) noexcept override;
    void LeaveWorld() noexcept override;
    bool Finish(const screen::ScreenRenderer& renderer) noexcept override;

private:
    rocks::Allocator& allocator_;
    rocks::EditorPackageSet& packages_;
    PlumeSpritesLevelCheck check_;
};

} // namespace sandbox
