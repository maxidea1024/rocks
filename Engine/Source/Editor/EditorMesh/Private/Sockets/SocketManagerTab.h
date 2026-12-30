#pragma once

#include <EditorFramework/Shell/AssetDetailsExtension.h>

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks::ui {

class CommandList;
class Element;

} // namespace rocks::ui

namespace rocks::editor {

class MeshSocketEditing;
class ShellExtensions;
class SocketDetailsLayout;
class SocketManagerPanel;

// 정적 메시 창의 Socket Manager 탭이다(Docs/Design/MeshEditor 16.5절 2): 탭을 처음 놓을 때 내용을
// 만들고, 탭을 닫아도 창이 살아 있는 동안 같은 내용을 쥔다. 창과 탭 생성기가 함께 쥔다. 소유
// 스레드 전용이다.
//
// 사용 예(탭 생성기):
//   auto content = tab->Content();
class SocketManagerTab final {
public:
    // 포인터 재료는 Release까지 산다. commands는 없어도 된다(목록의 키와 문맥 메뉴가 없다).
    struct StartArgs {
        AssetDetailsArgs details{};
        ShellExtensions* extensions = nullptr;
        SharedPtr<MeshSocketEditing> editing{};
        SharedPtr<ui::CommandList> commands{};
    };

    explicit SocketManagerTab(Allocator& allocator) noexcept;
    ~SocketManagerTab() noexcept;

    SocketManagerTab(const SocketManagerTab&) = delete;
    SocketManagerTab& operator=(const SocketManagerTab&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(const StartArgs& args) noexcept;
    // 내용을 놓는다. 그 뒤 문서와 명령을 쓰지 않는다. 편집은 준 쪽이 놓는다.
    void Release() noexcept;

    // 탭 내용이다. 처음 부를 때 만들고 그 뒤에는 같은 요소다. 실패하면 다음에 다시 만든다. 오류:
    // Start 전·Release 뒤 NotReady, 세부 공장·내용 짓기의 오류.
    Result<SharedPtr<ui::Element>> Content() noexcept;

    // 만든 내용이다(아직 없으면 null).
    SocketManagerPanel* Panel() const noexcept;
    ui::Element* Details() const noexcept;
    SocketDetailsLayout* DetailsLayout() const noexcept;

private:
    Result<void> Build() noexcept;
    void ReleaseContent() noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    bool started_ = false;
    // 요소의 코드(Inspector)를 요소보다 오래 보존하게 먼저 둔다.
    AssetDetailsContent details_{};
    InspectorInstanceLayout instanceLayouts_[1]{};
    SharedPtr<SocketDetailsLayout> layout_;
    SharedPtr<SocketManagerPanel> panel_;
};

} // namespace rocks::editor
