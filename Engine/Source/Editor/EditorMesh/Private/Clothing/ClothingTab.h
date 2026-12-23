#pragma once

#include <EditorFramework/Shell/AssetDetailsExtension.h>

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class ClothDetailsLayout;
class ClothingPanel;
class ClothingState;
class EditorCommands;
class ShellExtensions;

// 스킨 메시 창의 Clothing 탭이다(Docs/Design/MeshEditor 12.5절 1): 탭을 처음 열 때 내용을 만들고,
// 탭을 닫아도 창이 살아 있는 동안 같은 내용과 고르기를 쥔다. 창과 탭 생성기가 함께 쥔다. 소유
// 스레드 전용이다.
//
// 사용 예(스킨 메시 창):
//   clothing_ = Move(made.Value());
//   clothing_->Start({.details = editor.details, .extensions = args.extensions,
//                     .window = editor.window, .commands = args.commands});
//   // 탭 생성기에서
//   auto content = clothing->Content();
class ClothingTab final {
public:
    // 포인터 재료는 Release까지 산다. window와 commands는 없어도 된다.
    struct StartArgs {
        AssetDetailsArgs details{};
        ShellExtensions* extensions = nullptr;
        AssetEditorWindow* window = nullptr;
        const EditorCommands* commands = nullptr;
    };

    explicit ClothingTab(Allocator& allocator) noexcept;
    ~ClothingTab() noexcept;

    ClothingTab(const ClothingTab&) = delete;
    ClothingTab& operator=(const ClothingTab&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(const StartArgs& args) noexcept;
    // 내용을 놓는다: Details, 상태 차례다. 그 뒤 문서와 명령을 쓰지 않는다.
    void Release() noexcept;

    // 탭 내용이다. 처음 부를 때 만들고 그 뒤에는 같은 요소다. 실패하면 다음에 다시 만든다. 오류:
    // Start 전·Release 뒤 NotReady, 세부 공장·내용 짓기의 오류.
    Result<SharedPtr<ui::Element>> Content() noexcept;

    // 만든 내용이다(아직 없으면 null — 시험·self-test).
    ClothingPanel* Panel() const noexcept;
    ClothingState* State() const noexcept;
    ui::Element* Details() const noexcept;

private:
    Result<void> Build() noexcept;
    void ReleaseContent() noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    bool started_ = false;
    // 요소의 코드(Inspector)를 요소보다 오래 보존하게 먼저 둔다.
    AssetDetailsContent details_{};
    InspectorInstanceLayout instanceLayouts_[1]{};
    SharedPtr<ClothingState> state_;
    SharedPtr<ClothDetailsLayout> layout_;
    SharedPtr<ClothingPanel> panel_;
};

} // namespace rocks::editor
