#pragma once

#include "SkyCarrierHudText.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/AnchorCanvas.h>

namespace sandbox {

// 투어를 시작하기 전의 화면이다(`--showcase-wait-start` — Docs/Design/SkyCarrierDemo.ko.md "시작
// 화면"). 제목과 START 단추만 있다. 녹화를 준비할 시간을 준다. 투어를 붙잡고 놓는 일은 호스트의
// SkyCarrierViewport가 한다.
//
// 사용 예:
//   SkyCarrierStartScreen start(allocator);
//   if (start.Build(*viewport.FullScreenLayer(), letters)) { ... }
//   if (start.IsPressed()) { ReleaseSkyCarrierTour(world); start.Hide(); }
//
// 수명: Build의 layer는 이 객체보다 오래 산다. 스레드: UI를 다루는 게임 스레드 전용이다.
class SkyCarrierStartScreen final {
public:
    explicit SkyCarrierStartScreen(rocks::Allocator& allocator) noexcept;
    ~SkyCarrierStartScreen() noexcept;
    SkyCarrierStartScreen(const SkyCarrierStartScreen&) = delete;
    SkyCarrierStartScreen& operator=(const SkyCarrierStartScreen&) = delete;

    // 요소를 만들어 layer에 붙인다. letters는 글자 그림 텍스처다. 오류: 요소 생성 실패.
    rocks::Result<void> Build(rocks::ui::AnchorCanvas& layer, rocks::AssetId letters) noexcept;

    // 시작을 눌렀는가다.
    bool IsPressed() const noexcept {
        return pressed_;
    }

    // 단추를 누른 것으로 한다(Enter·Space).
    void Press() noexcept {
        pressed_ = true;
    }

    // 화면에서 바로 치운다: 녹화의 첫 프레임에 남지 않는다.
    void Hide() noexcept;

private:
    rocks::Allocator& allocator_;
    rocks::ui::AnchorCanvas* layer_ = nullptr;
    rocks::SharedPtr<rocks::ui::AnchorCanvas> root_;
    rocks::SharedPtr<rocks::ui::Button> button_;
    SkyCarrierHudLine title_;
    SkyCarrierHudLine label_;
    SkyCarrierHudLine hint_;
    bool pressed_ = false;
};

} // namespace sandbox
