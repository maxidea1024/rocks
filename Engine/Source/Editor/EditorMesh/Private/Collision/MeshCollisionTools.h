#pragma once

#include "ConvexDecompositionTab.h"
#include "MeshCollisionEditing.h"

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class DockManager;
class MessageDialog;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class AssetWindowReimport;
class CollisionWorker;

// 정적 메시 창의 충돌 도구 묶음이다(Docs/Design/MeshEditor 16.4절): 편집(MeshCollisionEditing),
// 볼록 나누기 탭, 그리고 창 밖을 보는 명령(클립보드, 에셋 창의 고름, 소스 파일, 묻기). 메뉴 명령이
// 이것을 부른다. 창이 하나를 갖는다. UI 스레드 전용이다.
//
// 사용 예:
//   auto tools = SharedPtr<MeshCollisionTools>::TryMake(allocator, allocator);
//   tools->Start(*args.editor, worker);
//   tools->SetDocks(docks);
//   tools->Paste();
class MeshCollisionTools final : public EnableSharedFromThis<MeshCollisionTools> {
public:
    // 묻기의 답이다.
    using ConfirmReply = Delegate<void(bool accepted)>;

    explicit MeshCollisionTools(Allocator& allocator) noexcept;
    ~MeshCollisionTools() noexcept;

    MeshCollisionTools(const MeshCollisionTools&) = delete;
    MeshCollisionTools& operator=(const MeshCollisionTools&) = delete;

    // args의 포인터와 worker는 Release까지 산다. 오류: 재료가 모자람 InvalidArgument, 두 번
    // AlreadyExists, 편집·탭의 오류.
    Result<void> Start(const AssetEditorArgs& args, CollisionWorker& worker) noexcept;
    // 창의 독 영역이다. 탭을 열고 묻는 창을 띄우는 데 쓴다.
    void SetDocks(const SharedPtr<ui::DockManager>& docks) noexcept;
    // 열린 물음을 닫고 도는 나누기를 취소하고 재료를 놓는다.
    void Release() noexcept;

    MeshCollisionEditing& Editing() noexcept {
        return editing_;
    }

    const SharedPtr<ConvexDecompositionTab>& Decomposition() const noexcept {
        return decomposition_;
    }

    // 클립보드, 에셋 창, 디스크를 본다. 메뉴 항목은 열릴 때 한 번 묻는다.
    bool CanPaste() const noexcept;
    bool CanCopyFromSelected() const noexcept;
    bool CanFindSource() const noexcept;

    // 고른 형상을 클립보드에 쓴다.
    void CopySelected() noexcept;
    // 클립보드의 형상을 더한다. 충돌 글이 아니면 아무것도 하지 않는다.
    void Paste() noexcept;
    // 에셋 창에서 고른 정적 메시의 충돌을 가져온다.
    void CopyFromSelected() noexcept;
    // 소스 파일을 파일 관리자에서 보인다.
    void FindSource() noexcept;
    // 상자를 모두 convex로 바꿀지 묻고, 그러라면 바꾼다. 묻는 동안 메시가 바뀌면 하지 않는다.
    void AskConvertBoxes() noexcept;
    // Convex Decomposition 탭을 열고 앞으로 가져온다.
    void OpenDecomposition() noexcept;

    // 시험이 바깥을 바꿔 끼우는 자리다. 비우면 진짜를 쓴다.
    void SetPlatform(const ui::Platform& platform) noexcept {
        platform_ = platform;
    }

    void SetConfirmHook(Delegate<void(const Text& message, ConfirmReply&& reply)>&& hook) noexcept {
        confirmHook_ = Move(hook);
    }

    void SetRevealHook(Delegate<void(StringView path)>&& hook) noexcept {
        revealHook_ = Move(hook);
    }

private:
    // 에셋 창에서 고른 것이 이 메시가 아닌 정적 메시 하나이면 그 id다(아니면 빈 id).
    AssetId SelectedMesh() const noexcept;
    Result<void> ShowConfirm(Text&& message, ConfirmReply&& reply) noexcept;
    void AnswerConvertBoxes(uint64 revision, bool accepted) noexcept;
    // 사용자가 부른 동작의 실패를 Warning과 알림으로 알린다.
    void Fail(TextLiteral text, StringView what, ErrorCode error) noexcept;

    Allocator& allocator_;
    AssetDetailsArgs details_{};
    AssetWindowReimport* reimport_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    AssetId asset_{};
    ui::Platform platform_;
    MeshCollisionEditing editing_;
    SharedPtr<ConvexDecompositionTab> decomposition_;
    WeakPtr<ui::DockManager> docks_;
    SharedPtr<ui::MessageDialog> dialog_;
    Delegate<void(const Text& message, ConfirmReply&& reply)> confirmHook_;
    Delegate<void(StringView path)> revealHook_;
    bool started_ = false;
};

} // namespace rocks::editor
