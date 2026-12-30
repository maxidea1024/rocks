#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Controls/Button.h>

namespace rocks {

namespace ui {

class Application;
class Image;
struct InputPreview;
class TextLabel;
class TextShaper;

} // namespace ui

// 지형의 높이를 viewport에서 고르기 시작하고 끝내는 스포이드 단추다(Docs/Design/Terrain 8.9.3절 —
// UE SFlattenHeightEyeDropperButton). 고르는 동안 아이콘이 어두워지고 그 위에 "Esc"가 보인다. 그때
// 자기 창의 입력을 먼저 보아 Esc와 단추 밖의 왼쪽 누름을 알린다. Esc는 먹고, 누름은 먹지 않는다.
//
// 사용 예:
//   auto button = SharedPtr<TerrainHeightDropperButton>::TryMake(allocator, allocator, shaper);
//   (void)button.Value()->Initialize(fontSize);
//   button.Value()->SetOnClicked(...);        // 고르기를 켜고 끈다
//   button.Value()->SetOnEscape(...);         // 취소
//   button.Value()->SetPicking(mode.PickedFlattenHeight().HasValue());
//
// 수명: 콜백이 이 단추를 없애도 된다(알린 뒤에는 자기 값을 보지 않는다). UI 스레드 전용이다.
class TerrainHeightDropperButton final : public ui::Button {
    ROCKS_UI_ELEMENT(TerrainHeightDropperButton, ui::Button)

public:
    TerrainHeightDropperButton(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~TerrainHeightDropperButton() noexcept override;

    // 아이콘, "Esc", 툴팁을 만든다. 한 번만 부른다. 오류: 두 번째 호출 AlreadyExists, 셰이퍼 없음
    // InvalidArgument, 요소 만들기의 것.
    Result<void> Initialize(float fontSize) noexcept;
    void SetOnEscape(Delegate<void()>&& callback) noexcept;
    void SetOnPressOutside(Delegate<void()>&& callback) noexcept;
    // 고르는 중의 모양과 입력 보기를 켜고 끈다. 실패는 Warning 로그를 남긴다.
    void SetPicking(bool isPicking) noexcept;
    bool IsPicking() const noexcept {
        return isPicking_;
    }

protected:
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;

private:
    Result<void> ShowState() noexcept;
    // 고르는 동안에만 지금 창의 입력 전처리기로 붙어 있게 한다.
    void SyncHook() noexcept;
    void Unhook() noexcept;
    bool Preview(const ui::InputPreview& input) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Image> icon_;
    SharedPtr<ui::TextLabel> escape_;
    Delegate<void()> onEscape_;
    Delegate<void()> onPressOutside_;
    // 전처리기를 붙인 창과 그 번호다. 창이 먼저 사라질 수 있다.
    WeakPtr<ui::Application*> hookedApp_;
    uint64 hookId_ = 0;
    bool isPicking_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
