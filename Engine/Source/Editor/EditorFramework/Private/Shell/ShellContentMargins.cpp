#include "ShellContentMargins.h"

#include <ToolElements/Drawers/SideDrawerArea.h>
#include <UiCore/Brush.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::editor {

namespace {

// 내용 둘레다(UE SLevelEditor.cpp 1853행, SStandaloneAssetEditorToolkitHost.cpp).
constexpr Vec4 ContentMargin{4.0f, 2.0f, 4.0f, 2.0f};
// 툴바 아래와 상태 표시줄 위다(UE 툴바 칸 (0, 0, 0, 2), 상태 표시줄 칸 (0, 2, 0, 0)).
constexpr Vec4 BetweenBarsMargin{0.0f, 2.0f, 0.0f, 2.0f};

// 바탕을 그리지 않고 입력도 받지 않는 여백 틀이다.
Result<SharedPtr<ui::Element>> MakeMargin(Allocator& allocator, SharedPtr<ui::Element> content,
                                          Vec4 margin) noexcept {
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!frame) {
        return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
    }

    ui::Brush none;
    none.mode = ui::BrushMode::None;
    if (auto built =
            frame.Value()->Construct({.content = Move(content), .brush = none, .padding = margin});
        !built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    frame.Value()->SetVisibility(ui::Visibility::SelfHitTestInvisible);
    return Result<SharedPtr<ui::Element>>::Success(Move(frame.Value()));
}

} // namespace

Result<SharedPtr<ui::Element>>
PlaceShellContent(Allocator& allocator, const SharedPtr<ui::Element>& content,
                  const SharedPtr<ui::SideDrawerArea>& side) noexcept {
    auto inner = MakeMargin(allocator, content, ContentMargin);
    if (!inner) {
        return inner;
    }

    if (auto placed = side->SetContent(inner.Value()); !placed) {
        return Result<SharedPtr<ui::Element>>::Failure(placed.Error());
    }

    return MakeMargin(allocator, side, BetweenBarsMargin);
}

} // namespace rocks::editor
