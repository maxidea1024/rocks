#pragma once

#include "AnimationBlendGridFields.h"
#include "AnimationBlendGridView.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class MenuBuilder;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 격자 화면에 보기 단추 셋, 고른 표본의 축 값 칸, 상태 줄을 붙인 위젯이다(Docs/Design/
// AnimationBlend 10.5절 — UE SBlendSpaceGridWidget). 고르기, 미리 보기, 메뉴 처리기는 View()에
// 단다. 다만 View()의 SetOnStateChanged와 SetOptions는 이 위젯이 쓰므로 밖에서 부르지 않는다.
//
// 읽기 전용이면 단추, 칸, 상태 줄이 없다. 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto grid = SharedPtr<AnimationBlendGrid>::TryMake(allocator, allocator, shaper);
//   (void)grid.Value()->Initialize({.source = &blend, .options = window.gridOptions,
//                                   .platform = window.platform});
//   grid.Value()->SetOnOptionsChanged(...);        // 창이 기억한다
//   grid.Value()->View().SetOnPreviewMoved(...);
//   grid.Value()->SetSource(nullptr);              // 소스가 사라지기 전에
class AnimationBlendGrid final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(AnimationBlendGrid, ui::StackPanel)

public:
    struct Args {
        AnimationBlendGridSource* source = nullptr;
        AnimationBlendGridOptions options{};
        // 축 값 칸의 클립보드다. 없는 함수의 조작(복사, 붙이기)은 칸에서 되지 않는다.
        ui::Platform platform{};
        bool readOnly = false;
    };

    using ChangedHandler = Delegate<void()>;

    AnimationBlendGrid(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AnimationBlendGrid() noexcept override;

    // 부품을 만든다. 한 번만 부른다(AlreadyExists). 오류: 셰이퍼가 없으면 InvalidArgument, 할당
    // 실패.
    Result<void> Initialize(const Args& args) noexcept;
    // 소스를 바꾼다. 앞 소스에 열린 편집을 취소하므로 앞 소스가 살아 있을 때 부른다.
    void SetSource(AnimationBlendGridSource* source) noexcept;

    void SetOptions(const AnimationBlendGridOptions& options) noexcept;
    const AnimationBlendGridOptions& Options() const noexcept;
    // 사용자가 단추를 눌러 보기 설정을 바꾼 뒤다.
    void SetOnOptionsChanged(ChangedHandler&& handler) noexcept;
    // AnimationBlendGridFields::SetOnMoveRefused와 같다. 읽기 전용이면 아무 일도 없다.
    void SetOnMoveRefused(AnimationBlendGridFields::RefusedHandler&& handler) noexcept;

    // 메뉴에 "View Options" 묶음을 더한다. 보이는 단추와 같은 토글이다. 메뉴는 이 위젯이 사는
    // 동안만 연다.
    void AddViewOptions(ui::MenuBuilder& menu) noexcept;

    // Initialize가 성공한 뒤에만 부른다.
    AnimationBlendGridView& View() const noexcept;
    // 읽기 전용이면 null이다.
    AnimationBlendGridFields* Fields() const noexcept;
    ui::TextLabel* StatusLabel() const noexcept;

    // 단추를 보이는지다: 격자로 섞거나 축이 하나면 삼각형이 없고, 축이 하나면 맞출 비율이 없다.
    bool HasTriangleOption() const noexcept;
    bool HasStretchOption() const noexcept;

private:
    Result<SharedPtr<ui::Element>> MakeToolRow(const ui::Platform& platform) noexcept;
    bool IsOptionVisible(bool AnimationBlendGridOptions::* option) const noexcept;
    void SetOption(bool AnimationBlendGridOptions::* option, bool value) noexcept;
    void OnStateChanged() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<AnimationBlendGridView> view_;
    SharedPtr<AnimationBlendGridFields> fields_;
    SharedPtr<ui::TextLabel> status_;
    ChangedHandler onOptionsChanged_;
};

} // namespace rocks::editor
