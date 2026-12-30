#pragma once

#include "../MeshDialog.h"
#include "../MeshEditTarget.h"

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetShownState.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class StaticMesh;

} // namespace rocks

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;
class EditorAssetSession;
class StaticMeshViewTool;

// 보고 있는 UV 채널을 지울 수 있는지다.
enum class UvRemovalState : uint8 {
    // 보고 있는 채널이 없거나, 고칠 수 없거나, 원본에 지울 채널이 없다.
    Unavailable,
    // 저장하지 않은 원본을 화면에 보일 수 없어, 저장된 메시를 보이는 화면의 채널이 원본의 어느
    // 것인지 모른다.
    Unsaved,
    // 화면이 아직 지금 메시로 바뀌지 않았다.
    Outdated,
    Ready,
};

// 정적 메시 viewport가 보고 있는 UV 채널을 메시의 원본에서 지운다(Docs/Design/MeshEditor 16.8절 —
// UE FStaticMeshEditor::RemoveCurrentUVChannel). UV 콤보의 "Remove Selected"가 부른다. 정적 메시
// 창이 하나를 갖는다. UI 스레드 전용이다.
//
// 사용 예:
//   removal->Start({.document = document, .commands = commands, .mesh = mesh, .assets = assets,
//                   .window = window, .view = viewTool, .shaper = shaper, .docks = docks});
//   if (removal->State() == UvRemovalState::Ready) { removal->Ask(); }
class StaticMeshUvRemoval final : public EnableSharedFromThis<StaticMeshUvRemoval> {
public:
    // 대화상자 대신 물음을 받는 hook이다(시험). 알리기만 하는 글이면 type이 Ok다.
    using DialogHook =
        Delegate<void(ui::AppMessageType type, const Text& message, MeshDialogReply&& reply)>;

    // 화면이 보이는 메시가 문서와 같은지 묻는 함수다. 비면 화면은 저장된 메시다.
    using ShownStateHook = Delegate<AssetShownState()>;

    // 포인터는 Release까지 산다. window는 없어도 된다(알림을 띄우지 않는다).
    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        EditorAssetSession* assets = nullptr;
        AssetEditorWindow* window = nullptr;
        StaticMeshViewTool* view = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        WeakPtr<ui::DockManager> docks{};
        ShownStateHook shownState{};
    };

    explicit StaticMeshUvRemoval(Allocator& allocator) noexcept;
    ~StaticMeshUvRemoval() noexcept;

    StaticMeshUvRemoval(const StaticMeshUvRemoval&) = delete;
    StaticMeshUvRemoval& operator=(const StaticMeshUvRemoval&) = delete;

    // 오류: 재료가 모자라거나 에셋 문서가 아님 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(StartArgs&& args) noexcept;
    // 열린 물음을 닫고 재료를 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    UvRemovalState State() const noexcept;
    // 화면이 보이는 메시가 문서와 같은가다. 물을 곳이 없으면 화면은 저장된 메시다(SavedOnly).
    AssetShownState ShownState() const noexcept;
    // 지울지 묻고, 그러라면 지우고 UV 보기를 끈다. 라이트맵 UV 만들기가 쓰는 채널이면 까닭만
    // 알린다. State가 Ready가 아니거나 이미 묻고 있으면 아무것도 하지 않는다.
    void Ask() noexcept;

    void SetDialogHook(DialogHook&& hook) noexcept {
        dialogHook_ = Move(hook);
    }

private:
    // 지울 채널이다.
    struct Target {
        // 원본 LOD 번호다.
        uint32 lod = 0;
        uint32 channel = 0;
    };

    // 지금 보고 있는 채널이다. Ready일 때만 out을 채운다.
    UvRemovalState FindTarget(Target& out) const noexcept;
    UvRemovalState FindTargetIn(const StaticMesh& mesh, Target& out) const noexcept;
    Result<Text> Question(const Target& target, ui::AppMessageType& type) const noexcept;
    Result<void> Show(ui::AppMessageType type, Text&& message, MeshDialogReply&& reply) noexcept;
    void Answer(const Target& target, uint64 revision, bool accepted) noexcept;
    Result<void> Remove(const Target& target) noexcept;
    void Fail(ErrorCode error) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    AssetId asset_{};
    MeshEditTarget target_;
    ui::Platform platform_;
    SharedPtr<ui::MessageDialog> dialog_;
    DialogHook dialogHook_;
    bool started_ = false;
};

} // namespace rocks::editor
