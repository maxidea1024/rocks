#pragma once

#include "SkyCarrierGraphicsOptions.h"
#include "SkyCarrierHudText.h"

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Effects/GlassSurface.h>
#include <UiFramework/Effects/ShadowBox.h>
#include <UiFramework/Layout/AnchorCanvas.h>

namespace sandbox {

class SkyCarrierGraphics;

namespace screen {

class ScreenHost;

} // namespace screen

// 오른쪽 아래의 톱니 단추와 그래픽스 옵션창이다(Docs/Design/SkyCarrierDemo.ko.md "그래픽스
// 옵션"). 값은 SkyCarrierGraphics가 읽고 바꾼다: 고른 값은 APPLY를 누를 때 한꺼번에 적용하고,
// CANCEL로 닫으면 버린다. 누른 일은 기록만 하고 Update가 처리한다: 창
// 표면을 다시 만드는 값이 입력 처리 안에서 실행되지 않는다.
//
// 사용 예:
//   SkyCarrierGraphicsMenu menu(allocator, graphics, screenHost);
//   if (menu.Build(*viewport.FullScreenLayer(), letters)) { ... }
//   menu.Update();   // 프레임마다
//
// 수명: 받은 것과 Build의 layer는 이 객체보다 오래 산다. 스레드: UI를 다루는 게임 스레드 전용이다.
class SkyCarrierGraphicsMenu final {
public:
    SkyCarrierGraphicsMenu(rocks::Allocator& allocator, SkyCarrierGraphics& graphics,
                           const screen::ScreenHost& screen) noexcept;
    ~SkyCarrierGraphicsMenu() noexcept;
    SkyCarrierGraphicsMenu(const SkyCarrierGraphicsMenu&) = delete;
    SkyCarrierGraphicsMenu& operator=(const SkyCarrierGraphicsMenu&) = delete;

    // 요소를 만들어 layer에 붙인다. letters는 글자 그림 텍스처다. 오류: 요소 생성 실패.
    rocks::Result<void> Build(rocks::ui::AnchorCanvas& layer, rocks::AssetId letters) noexcept;

    bool IsOpen() const noexcept {
        return open_;
    }

    void SetOpen(bool open) noexcept;
    // 톱니 단추를 보이거나 숨긴다. 숨겨도 F10으로 열 수 있다.
    void SetGearShown(bool shown) noexcept;
    void ShowTab(SkyCarrierGraphicsTab tab) noexcept;
    // 누른 일을 처리하고 값과 프레임률을 다시 쓴다. 프레임마다 한 번 부른다.
    void Update() noexcept;

private:
    static constexpr rocks::usize MaxRows = 11;

    // 옵션 한 줄이다. 줄 전체를 누르면 다음 값이다.
    struct Row {
        rocks::SharedPtr<rocks::ui::Button> body;
        rocks::SharedPtr<rocks::ui::Button> previous;
        rocks::SharedPtr<rocks::ui::Button> next;
        SkyCarrierHudLine label;
        SkyCarrierHudLine value;
    };

    enum class Command : rocks::uint8 {
        None,
        Toggle,
        Tab,
        Step,
        Reset,
        Apply,
        Cancel
    };

    rocks::Result<void> BuildGear() noexcept;
    rocks::Result<void> BuildPanel() noexcept;
    rocks::Result<void> BuildRows() noexcept;
    // 누르면 command를 남기는 단추다. icon이 있으면 가운데에 size 크기로 그린다.
    rocks::Result<void> AddButton(rocks::ui::AnchorCanvas& canvas,
                                  const rocks::ui::CanvasSlot& slot, float radius, Command command,
                                  rocks::usize index, rocks::int32 step,
                                  rocks::SharedPtr<rocks::ui::Button>& button) noexcept;
    rocks::Result<void> AddIcon(rocks::ui::AnchorCanvas& canvas, const rocks::ui::CanvasSlot& slot,
                                const SkyCarrierLetter& icon,
                                rocks::SharedPtr<rocks::ui::Image>& image) noexcept;
    rocks::Result<void> AddRule(rocks::ui::AnchorCanvas& canvas, const rocks::ui::CanvasSlot& slot,
                                const rocks::LinearColor& color, float radius,
                                rocks::SharedPtr<rocks::ui::Image>& rule) noexcept;
    rocks::Result<void> AddLine(rocks::ui::AnchorCanvas& canvas, rocks::usize count,
                                const rocks::Vec2& anchor, float align,
                                SkyCarrierHudLine& line) noexcept;
    void Execute() noexcept;
    void Step(rocks::usize row, rocks::int32 step) noexcept;
    void MeasureFrame() noexcept;
    // 화면 표시(OSD)와 창 위쪽의 수치를 쓴다.
    void WriteStats() noexcept;
    void WriteOsd(rocks::StringView sizes) noexcept;
    void WriteTabs() noexcept;
    void WriteRows() noexcept;
    void WriteHint() noexcept;
    void WriteApply() noexcept;
    // 탭에서 지금 뜻을 갖는 옵션을 줄에 차례로 놓는다.
    void FindRows() noexcept;

    rocks::Allocator& allocator_;
    SkyCarrierGraphics& graphics_;
    const screen::ScreenHost& screen_;
    rocks::ui::AnchorCanvas* layer_ = nullptr;
    rocks::AssetId letters_;
    rocks::SharedPtr<rocks::ui::AnchorCanvas> root_;
    rocks::SharedPtr<rocks::ui::Button> gear_;
    rocks::SharedPtr<rocks::ui::Image> gearIcon_;
    rocks::SharedPtr<rocks::ui::GlassSurface> gearGlass_;
    SkyCarrierHudLine osdRate_;
    SkyCarrierHudLine osdSizes_;
    rocks::SharedPtr<rocks::ui::AnchorCanvas> panel_;
    rocks::SharedPtr<rocks::ui::Image> tabMark_;
    SkyCarrierHudLine tabs_[SkyCarrierGraphicsTabCount];
    SkyCarrierHudLine stats_;
    SkyCarrierHudLine sizes_;
    SkyCarrierHudLine hint_;
    rocks::SharedPtr<rocks::ui::Image> applyFill_;
    Row rows_[MaxRows];
    SkyCarrierGraphicsTab tab_ = SkyCarrierGraphicsTab::Display;
    // 줄마다 보이는 옵션(표의 자리)과 그 수다.
    rocks::usize options_[MaxRows] = {};
    rocks::usize optionCount_ = 0;
    bool open_ = false;
    // 단추를 마지막으로 칠한 상태다.
    bool applyWaits_ = false;
    // 입력 처리가 남긴 일이다.
    Command command_ = Command::None;
    rocks::usize commandIndex_ = 0;
    rocks::int32 commandStep_ = 0;
    // 프레임률은 구간의 평균이다.
    rocks::uint64 rateStart_ = 0;
    rocks::uint32 rateFrames_ = 0;
    float framesPerSecond_ = 0.0f;
    // 생성 프레임까지 센 프레임률과, 잴 때까지 화면에 나간 생성 프레임 수다.
    float shownPerSecond_ = 0.0f;
    rocks::uint64 rateGenerated_ = 0;
};

} // namespace sandbox
