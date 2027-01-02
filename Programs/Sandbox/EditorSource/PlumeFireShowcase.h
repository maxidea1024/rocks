#pragma once

#include "SourceShowcase.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace sandbox {

// Plume 불 장면이다(`--showcase plume-fire` — Docs/Design/Plume/10-Renderers/
// 10.22-FireShowcase.ko.md). 어두운 unlit 바닥·벽 앞에 모닥불 효과(PS_Campfire — 연기·불꽃·불티)
// 하나를 두고, 시점은 view 태그 `PlumeView`인 PlayerStart다. 판정은 없다(사람이 보는 화면).
//
// `--save-level`은 SaveAssets로 시스템 패키지를 `/Game/Plume/PS_Campfire`에 먼저 저장하고, 그다음
// 레벨을 저장한다. 실행 모드는 저장된 패키지를 읽는다(없으면 Populate가 Error로 실패한다).
// `--capture <png>`가 있으면 불이 준비된 뒤 PlumeFireSettleFrames 프레임을 기다려 화면 셋을
// PlumeFireShotGap 프레임 간격으로 남긴다. 첫 장은 호스트가 그 경로에 쓰고, 둘째·셋째는 이 객체가
// `<경로>-1.png`·`-2.png`로 쓴다(움직임을 보는 연속 화면).
class PlumeFireShowcase final : public SourceShowcase {
public:
    // allocator와 packages(소스 프로젝트의 에디터 패키지 집합)는 이 객체보다 오래 산다.
    // capturePath는 null이거나 이 객체보다 오래 사는 `--capture` 경로다.
    PlumeFireShowcase(rocks::Allocator& allocator, rocks::EditorPackageSet& packages,
                      const char* capturePath) noexcept;

    rocks::Result<void> SaveAssets(const rocks::AssetDatabaseLock& lock) noexcept override;
    rocks::Result<void> Populate(rocks::World& world) noexcept override;
    bool Update(const SourceShowcaseFrame& frame) noexcept override;
    bool Finish(const screen::ScreenRenderer& renderer) noexcept override;

private:
    bool IsReady(const SourceShowcaseFrame& frame) const noexcept;

    rocks::Allocator& allocator_;
    rocks::EditorPackageSet& packages_;
    const char* capturePath_ = nullptr;
    bool failed_ = false;
    bool captureRequested_ = false;
    // 불이 준비된 프레임(0이면 아직)과 남긴 화면 수다.
    rocks::uint64 readyFrame_ = 0;
    rocks::uint32 shots_ = 0;
    bool captured_ = false;
};

} // namespace sandbox
