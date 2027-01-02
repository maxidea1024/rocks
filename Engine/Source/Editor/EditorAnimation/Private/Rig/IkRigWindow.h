#pragma once

#include "../Details/AnimationCells.h"
#include "IkRigState.h"
#include "Preview/IkRigGoalDrag.h"
#include "Questions/IkRigAddTask.h"

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Object/AssetId.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class CommandList;
class CommandSet;
class DockManager;
class TextShaper;
class ToolBarBuilder;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationSkeletonPreferences;
class AssetEditorWindow;
class EditorAssetSession;
class EditorViewportModuleApi;
class IkRigActions;
class IkRigBoneSource;
class IkRigChainPanel;
class IkRigDetails;
class IkRigEdits;
class IkRigHierarchyCommands;
class IkRigHierarchyPanel;
class IkRigPreview;
class IkRigSolverStack;
class IkRigTreeSource;
class MessageLogListView;
class PreviewSceneTab;
class ShellExtensions;
struct IkRigNotice;

// 창을 만들 재료다. editor의 값들은 release까지, 나머지는 Build 동안 산다.
struct IkRigWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    ShellExtensions* extensions = nullptr;
    ui::Platform platform{};
    SharedPtr<ui::CommandSet> commandSet{};
    // 미리 보기의 조명 설정을 맡은 모듈이다. 없으면 Preview Scene Settings 탭이 없다.
    EditorViewportModuleApi* viewports = nullptr;
    AnimationSkeletonPreferences* skeletons = nullptr;
};

// IK Rig 편집기 창의 내용이다(Docs/Design/IkRig 6.6절 — UE FIKRigEditorToolkit). 탭들이 IkRigState
// 하나를 함께 보고, IkRigEdits로만 고친다. 프레임마다 문서가 바뀌었는지 보고 탭을 맞춘다. UI
// 스레드 전용이다.
//
// 수명: 독 영역과 탭 내용은 셸 창이 쥔다. 이 객체는 host가 부를 release가 쥐고, 그 뒤 부서진다.
//
// 사용 예(등록의 창 공장):
//   auto window = SharedPtr<IkRigWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build(args); !built) { return ...; }
//   content.docks = window.Value()->Docks();
//   content.release = ...([window] { window->Release(); });
class IkRigWindow final : public EnableSharedFromThis<IkRigWindow> {
public:
    explicit IkRigWindow(Allocator& allocator) noexcept;
    ~IkRigWindow() noexcept;

    IkRigWindow(const IkRigWindow&) = delete;
    IkRigWindow& operator=(const IkRigWindow&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 각 부분을 만들지 못함. 실패하면 Release한 것과 같다.
    Result<void> Build(const IkRigWindowArgs& args) noexcept;
    // 문서, 명령, 객체를 더 쓰지 않는다. 여러 번 불러도 된다.
    void Release() noexcept;

    bool IsReleased() const noexcept {
        return isReleased_;
    }

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    // 미리 보기다. 만들다 실패한 창이면 null이다.
    const SharedPtr<IkRigPreview>& Preview() const noexcept {
        return preview_;
    }

    // 툴바 오른쪽 끝의 Asset Settings다.
    const SharedPtr<ui::Element>& ToolBarEnd() const noexcept {
        return toolBarEnd_;
    }

    IkRigState& State() noexcept {
        return state_;
    }

    // rig를 고치는 일이다. 만들다 실패했거나 놓은 창이면 null이다.
    IkRigEdits* Edits() const noexcept {
        return edits_.Get();
    }

    // 목표를 끄는 일이다. viewport와 세부 창이 함께 쓴다.
    IkRigGoalDrag& GoalDrag() noexcept {
        return goalDrag_;
    }

    const IkRigDetails* Details() const noexcept {
        return details_.Get();
    }

    // Hierarchy, Solver Stack, IK Retargeting 탭의 내용이다. 만들다 실패한 창이면 null이다.
    IkRigHierarchyPanel* Hierarchy() const noexcept;
    IkRigSolverStack* SolverStack() const noexcept;
    IkRigChainPanel* Chains() const noexcept;

    // 새 목표와 새 사슬을 묻고 만드는 일이다.
    IkRigAddTask& Adding() noexcept {
        return add_;
    }

    // 툴바의 Reset과 자동 만들기 둘이다. 창을 프레임마다 맞추기 시작한다.
    Result<void> FillToolBar(ui::ToolBarBuilder& bar) noexcept;
    // 프레임 하나의 일이다. 타이머가 부른다.
    void Update() noexcept;
    // 셸 self-test가 부른다. 까닭은 Error 로그에 남는다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

private:
    Result<void> BuildDetails(const IkRigWindowArgs& args) noexcept;
    Result<void> BuildMessages(const IkRigWindowArgs& args) noexcept;
    Result<void> BuildActions() noexcept;
    Result<void> BuildCommands(const IkRigWindowArgs& args) noexcept;
    Result<void> BuildAdding(const IkRigWindowArgs& args) noexcept;
    Result<void> BuildHierarchy(const IkRigWindowArgs& args) noexcept;
    Result<void> BuildLists(const IkRigWindowArgs& args) noexcept;
    Result<void> BuildDocks(const IkRigWindowArgs& args) noexcept;
    Result<void> RegisterTabs(ui::DockManager& area) noexcept;
    Result<void> PlaceTabs(ui::DockManager& area) noexcept;
    void StartWatching() noexcept;

    // --- 미리 보기(IkRigWindowPreview.cpp) ---
    Result<void> BuildPreview(const IkRigWindowArgs& args) noexcept;
    // Asset Browser 탭의 목록이다.
    Result<void> BuildAnimations(const IkRigWindowArgs& args) noexcept;
    Result<void> BuildPreviewScene(const IkRigWindowArgs& args, ui::DockManager& area) noexcept;
    // viewport의 Preview Scene Settings 단추가 그 탭을 열게 한다. docks_가 있어야 한다.
    void ConnectPreviewScene() noexcept;
    void UpdatePreview() noexcept;
    void ReleasePreview() noexcept;
    // 지금 메시의 스켈레톤을 쓰는 애니메이션인지다.
    bool ShowsAnimation(AssetId animation) const noexcept;

    void Notify(const IkRigNotice& notice) noexcept;
    void NotifyEditFailed(StringView title, ErrorCode error) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    AssetEditorWindow* window_ = nullptr;

    // 탭과 명령이 빌린다. 먼저 선언해 나중에 부순다.
    IkRigState state_;
    UniquePtr<IkRigEdits> edits_;
    IkRigGoalDrag goalDrag_;
    AnimationCells cells_;
    SharedPtr<IkRigPreview> preview_;
    SharedPtr<IkRigDetails> details_;
    SharedPtr<IkRigActions> actions_;
    IkRigAddTask add_;
    SharedPtr<IkRigTreeSource> treeSource_;
    SharedPtr<IkRigHierarchyCommands> hierarchyCommands_;
    SharedPtr<IkRigHierarchyPanel> hierarchy_;
    SharedPtr<IkRigBoneSource> bones_;
    SharedPtr<IkRigSolverStack> solvers_;
    SharedPtr<IkRigChainPanel> chains_;
    SharedPtr<MessageLogListView> messagesView_;
    AssetDetailsContent content_{};
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<ui::Element> toolBarEnd_;
    SharedPtr<ui::DockManager> docks_;

    SharedPtr<PreviewSceneTab> previewScene_;
    SharedPtr<ui::Element> animations_;
    Delegate<void()> refreshAnimations_{};
    EditorAssetSession* assets_ = nullptr;
    // 마지막으로 거른 때의 색인 번호와 스켈레톤이다.
    uint64 listedIndex_ = 0;
    AssetId listedSkeleton_{};

    SharedPtr<ui::UiTimer> watch_;
    // 글 목록을 푼 언어의 번호다.
    uint64 textRevision_ = 0;
    bool isReleased_ = false;
};

} // namespace rocks::editor
