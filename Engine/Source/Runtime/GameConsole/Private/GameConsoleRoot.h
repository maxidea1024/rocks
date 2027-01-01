#pragma once

#include <Core/Delegate.h>
#include <UiCore/Element.h>

namespace rocks::detail {

// 콘솔 창의 뿌리다(Docs/Design/GameConsole.ko.md 4.1절). 화면 전체를 덮어 아래의 게임 UI가 누름을
// 받지 못하게 하고, 위쪽의 heightRatio만큼에 자식 하나를 놓는다. 나머지는 투명하다.
//
// 사용 예:
//   auto root = SharedPtr<GameConsoleRoot>::TryMake(allocator, allocator);
//   root.Value()->SetOnEscape(onEscape);
//   REQUIRE(root.Value()->TryAddChild(panel));
class ROCKS_GAMECONSOLE_API GameConsoleRoot final : public ui::Element {
    ROCKS_UI_ELEMENT(GameConsoleRoot, ui::Element)

public:
    static constexpr float MinimumHeightRatio = 0.2f;
    static constexpr float MaximumHeightRatio = 1.0f;

    explicit GameConsoleRoot(Allocator& allocator) noexcept;

    // 자식은 하나다(둘째는 AlreadyExists).
    Result<void> TryAddChild(const SharedPtr<ui::Element>& child) noexcept override;
    // 안의 요소가 처리하지 않은 Esc 누름이다. 반복은 부르지 않는다.
    void SetOnEscape(Delegate<void()> onEscape) noexcept;
    // 범위를 벗어난 값은 가까운 끝으로 맞춘다. 유한하지 않으면 무시한다.
    void SetHeightRatio(float ratio) noexcept;
    // 창의 아래 끝이 화면 자리 position에 오게 한다.
    void SetBottomAt(Vec2 position) noexcept;

    float HeightRatio() const noexcept {
        return heightRatio_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    Delegate<void()> onEscape_;
    float heightRatio_ = 0.45f;
};

} // namespace rocks::detail
