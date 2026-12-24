#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>

namespace rocks::ui {

class CommandList;
class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class MeshCollisionTools;
class MeshSocketEditing;
class ShellExtensions;
class SocketManagerTab;

// 정적 메시 창의 소켓 도구 묶음이다(Docs/Design/MeshEditor 16.5절 7–9): 편집, Socket Manager 탭,
// 그리고 고른 소켓과 충돌 형상을 함께 다루는 공용 편집 명령(Delete·Duplicate·Copy·Paste·Rename)의
// 목록이다. 목록은 소켓 목록의 키·문맥 메뉴와 창의 Edit 메뉴가 쓴다. 소켓을 고르면 고른 충돌
// 형상을 비운다. 창이 하나를 갖는다. UI 스레드 전용이다.
//
// 사용 예:
//   auto tools = SharedPtr<MeshSocketTools>::TryMake(allocator, allocator);
//   (void)tools.Value()->Start({.editor = &args, .extensions = extensions, .commands = shell});
//   tools.Value()->SetDocks(docks);
class MeshSocketTools final : public EnableSharedFromThis<MeshSocketTools> {
public:
    // editor와 extensions는 Release까지 산다. commands가 없으면 공용 편집 명령이 없다(Warning).
    // collision은 없어도 된다.
    struct StartArgs {
        const AssetEditorArgs* editor = nullptr;
        ShellExtensions* extensions = nullptr;
        const EditorCommands* commands = nullptr;
        SharedPtr<MeshCollisionTools> collision{};
    };

    explicit MeshSocketTools(Allocator& allocator) noexcept;
    ~MeshSocketTools() noexcept;

    MeshSocketTools(const MeshSocketTools&) = delete;
    MeshSocketTools& operator=(const MeshSocketTools&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 편집·명령·탭의 오류.
    Result<void> Start(const StartArgs& args) noexcept;
    // 창의 독 영역이다. 이름을 바꿀 때 탭을 여는 데 쓴다.
    void SetDocks(const SharedPtr<ui::DockManager>& docks) noexcept;
    // 탭 내용, 편집 차례로 놓는다. 그 뒤 명령은 모두 꺼진다.
    void Release() noexcept;

    MeshSocketEditing& Editing() const noexcept {
        return *editing_;
    }

    const SharedPtr<SocketManagerTab>& Tab() const noexcept {
        return tab_;
    }

    // 공용 편집 명령의 목록이다(commands를 주지 않았으면 null).
    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

private:
    Result<void> MapCommands(const EditorCommands* shell) noexcept;
    bool CanRun(Guid command) const noexcept;
    void Run(Guid command) noexcept;
    // 고른 소켓 하나의 이름 칸을 연다. 탭이 닫혀 있거나 뒤에 있으면 앞으로 가져온다.
    void RenameSelected() noexcept;
    bool HasShapes() const noexcept;

    Allocator& allocator_;
    // 요소가 함께 쥔다. Release 뒤에는 소켓이 없는 편집이다.
    SharedPtr<MeshSocketEditing> editing_;
    SharedPtr<SocketManagerTab> tab_;
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<MeshCollisionTools> collision_;
    WeakPtr<ui::DockManager> docks_;
    AssetEditorWindow* window_ = nullptr;
    bool started_ = false;
};

} // namespace rocks::editor
