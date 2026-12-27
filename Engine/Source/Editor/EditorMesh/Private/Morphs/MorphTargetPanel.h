#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Button;
class SearchBox;
class StackPanel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class MorphTargetEdits;
class MorphTargetImport;
class MorphTargetList;
class MorphTargetState;

// Morph Target Previewer 탭의 내용이다(Docs/Design/MeshEditor 17.10절 MX9f1 1): 위에서부터 메시
// 이름, "Import Morph Target" 단추(MX9f3), 찾기 칸, 목록이다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto panel = SharedPtr<MorphTargetPanel>::TryMake(allocator, allocator);
//   auto ready = panel.Value()->Initialize({.state = state, .meshName = Text::FromValue("Body"),
//                                           .shaper = shaper, .platform = platform});
class MorphTargetPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(MorphTargetPanel, ui::Element)

public:
    struct Args {
        SharedPtr<MorphTargetState> state{};
        SharedPtr<MorphTargetEdits> edits{};
        SharedPtr<MorphTargetImport> import{};
        // F2·Delete의 명령이다. 요소보다 오래 산다. null이면 키가 없다(Warning).
        const EditorCommands* commands = nullptr;
        Text meshName{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    explicit MorphTargetPanel(Allocator& allocator) noexcept;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑·구독의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 상태를 그만 듣는다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    MorphTargetList* List() const noexcept;
    ui::Button* ImportButton() const noexcept;
    ui::SearchBox* Search() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // list에 새 morph를 넣는 단추를 column 끝에 더한다.
    Result<void> AddImportButton(ui::StackPanel& column, const SharedPtr<MorphTargetList>& list,
                                 const SharedPtr<ui::TextShaper>& shaper) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::Button> import_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<MorphTargetList> list_;
};

} // namespace rocks::editor
