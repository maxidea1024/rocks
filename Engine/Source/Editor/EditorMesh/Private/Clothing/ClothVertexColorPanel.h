#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <MeshTools/Clothing/ClothColorChannel.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class Button;
class NumericEntryBox;
class TextComboBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 시뮬레이션 정점 색을 마스크로 옮기는 설정 판이다(Docs/Design/MeshEditor 15.3절 4 — UE
// SCopyVertexColorSettingsPanel): Color Channel(처음 Red), Scaling Factor(처음 1), Copy. 마스크
// 목록의 하위 메뉴 안에 놓는다. 메시는 바꾸지 않고 Copy를 누르면 onCopy가 값을 받는다.
//
// 사용 예:
//   auto panel = ClothVertexColorPanel::Make(
//       allocator, {.shaper = shaper,
//                   .platform = platform,
//                   .onCopy = Delegate<void(ClothColorChannel, float)>::CreateLambda(...)});
//   menu.AddWidget(Text(), panel.Value());
//
// 소유 스레드 전용이다.
class ClothVertexColorPanel final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(ClothVertexColorPanel, ui::StackPanel)

public:
    struct Args {
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 부르는 동안 판을 화면에서 떼어도 된다(메뉴 닫기).
        Delegate<void(ClothColorChannel, float)> onCopy{};
    };

    explicit ClothVertexColorPanel(Allocator& allocator) noexcept;

    // 판을 만든다. 오류: 셰이퍼나 onCopy가 없음 InvalidArgument, 할당·셰이핑의 오류.
    static Result<SharedPtr<ClothVertexColorPanel>> Make(Allocator& allocator,
                                                         Args&& args) noexcept;

    // 값을 onCopy에 넘긴다(Copy 단추).
    void Copy() noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;

    // 시험이 보는 칸이다.
    ui::TextComboBox* Channel() const noexcept;
    ui::NumericEntryBox* ScalingFactor() const noexcept;
    ui::Button* CopyButton() const noexcept;

private:
    Result<void> Build() noexcept;
    Result<void> AddChannelRow() noexcept;
    Result<void> AddScaleRow() noexcept;
    Result<void> AddCopyRow() noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<ui::TextComboBox> channel_;
    SharedPtr<ui::NumericEntryBox> scale_;
    SharedPtr<ui::Button> copy_;
};

} // namespace rocks::editor
