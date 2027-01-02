#pragma once

#include "../Details/AnimationCells.h"
#include "AnimationCompositionEdits.h"
#include "../Curves/AnimationCurveTracks.h"
#include "../Events/AnimationEventTracks.h"
#include "../Slots/AnimationSlotSaveQuestion.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineRowStack.h"
#include "AnimationCompositionCurveEditing.h"
#include "AnimationCompositionEventEditing.h"
#include "AnimationCompositionStatus.h"
#include "AnimationCompositionTimingNumbers.h"
#include "AnimationCompositionTimingTracks.h"
#include "AnimationCompositionTracks.h"
#include "Preview/AnimationCompositionDragFollower.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetPickerConfig.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class CommandList;
class CommandSet;
class DockManager;
class Element;
class MenuBuilder;
class TextShaper;
class ToolBarBuilder;
struct TrackHit;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCompositionCommands;
class AnimationCompositionDetails;
class AnimationCompositionDropTarget;
class AnimationCompositionItemDetails;
class AnimationCompositionParentDocument;
class AnimationCompositionPreview;
class AnimationCompositionSectionsPanel;
class AnimationCurveEditorPanel;
class AnimationSlotManagerPanel;
struct AnimationCompositionWorkspace;
struct AnimationTimelineOptions;
class AnimationSkeletonPreferences;
class AnimationSkeletonTreeTab;
class AnimationTimelinePreferences;
class AnimationTimelineView;
class AssetEditorWindow;
class AssetKindRegistry;
class EditorAssetSession;
class EditorViewportModuleApi;
class PreviewSceneTab;
class RelatedAssetBar;
class RelatedAssetHistory;
class ShellAssetBrowsing;
class ShellExtensions;
struct PanelSelfCheckContext;

// 컴포지션 편집기 창 하나를 지을 재료다. 포인터가 가리키는 것은 Release까지 산다. editor는 Build
// 동안만 쓴다.
struct AnimationCompositionWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    ShellExtensions* extensions = nullptr;
    // 글자 칸의 클립보드다.
    ui::Platform platform{};
    // 붙을 곳과 시간의 표시다. 열린 창이 나눠 쓴다.
    AnimationTimelinePreferences* preferences = nullptr;
    // DefineAnimationCompositionCommands를 한 셋이다.
    SharedPtr<ui::CommandSet> commandSet{};
    // 미리 보기의 조명 설정을 맡은 모듈이다. 없으면 Preview Scene Settings 탭이 없다.
    EditorViewportModuleApi* viewports = nullptr;
    // 스켈레톤 보기의 사용자 설정이다. 없으면 처음 값만 보이고 고칠 수 없다.
    AnimationSkeletonPreferences* skeletons = nullptr;
    // 연 에셋의 기록이다. 없으면 관련 에셋 줄이 없다.
    RelatedAssetHistory* relatedAssets = nullptr;
};

// 컴포지션 편집기 창의 내용이다(Docs/Design/AnimationComposition 13.3, 13.14절 — UE
// FAnimationEditor). 독 영역에 미리 보기, 타임라인과 재생 줄, Asset Details, 고른 것의 Details,
// Preview Scene Settings, 놓을 수 있는 클립의 Asset Browser, Composition Sections를 두고 편집
// 클래스와 트랙을 잇는다. Curve Editor와 Slot Manager 탭은 처음에 닫혀 있다. UI 스레드 전용이다.
//
// 수명: 독 영역과 탭 내용은 셸 창이 쥔다. 이 객체는 host가 부를 release가 쥐고, 그 뒤 부서진다.
//
// 사용 예(등록의 창 공장):
//   auto window = SharedPtr<AnimationCompositionWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build({.editor = &args, ...}); !built) { ... }
//   // Docks()를 창 내용으로 넘긴다
class AnimationCompositionWindow final : public EnableSharedFromThis<AnimationCompositionWindow> {
public:
    explicit AnimationCompositionWindow(Allocator& allocator) noexcept;
    ~AnimationCompositionWindow() noexcept;

    AnimationCompositionWindow(const AnimationCompositionWindow&) = delete;
    AnimationCompositionWindow& operator=(const AnimationCompositionWindow&) = delete;

    // 한 번만 부른다. 오류: 재료가 모자람 InvalidArgument, 에셋을 읽거나 부품을 만드는 오류(만든
    // 것은 모두 놓는다).
    Result<void> Build(const AnimationCompositionWindowArgs& args) noexcept;
    // 문서와 셸을 놓는다. 두 번째는 아무것도 하지 않는다.
    void Release() noexcept;

    // Release가 끝났는지다. 화면 나무가 쥔 창은 놓은 뒤에도 남는다.
    bool IsReleased() const noexcept {
        return isReleased_;
    }

    // 상태 아이콘을 더한다. 놓였으면 아무것도 더하지 않는다.
    Result<void> FillToolBar(ui::ToolBarBuilder& bar) noexcept;
    // 재생할 수 없는 컴포지션이면 알리고, 쓰는 슬롯이 스켈레톤의 파일에 아직 없으면 그것을 먼저
    // 저장할지 묻는다(AssetEditorContent::confirmSave).
    Result<void> AskBeforeSave(AssetEditorCloseReply&& reply) noexcept;

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    AnimationCompositionEdits& Edits() noexcept {
        return edits_;
    }

    AnimationCompositionTracks& Tracks() noexcept {
        return tracks_;
    }

    AnimationEventTracks& EventTracks() noexcept {
        return eventTracks_;
    }

    AnimationCompositionTimingTracks& TimingTracks() noexcept {
        return timingTracks_;
    }

    AnimationTimelineRowStack& Rows() noexcept {
        return rows_;
    }

    // Build가 성공한 뒤에만 부른다.
    AnimationTimelineView& Timeline() const noexcept {
        return *timeline_;
    }

    // Release 뒤에는 null이다.
    AnimationCompositionCommands* Commands() const noexcept {
        return commands_.Get();
    }

    // 창 전체가 듣는 명령 목록이다(미리 보기의 재생). 놓은 뒤에는 모든 명령이 꺼져 있다.
    const SharedPtr<ui::CommandList>& WindowCommands() const noexcept {
        return windowCommands_;
    }

    const SharedPtr<AnimationCompositionPreview>& Preview() const noexcept {
        return preview_;
    }

    // 툴바 오른쪽 끝에 놓는 관련 에셋 줄이다(Docs/Design/AnimationBlend 10.11.7절). 기록이나 종류
    // 등록부가 없거나, Build 전이거나 Release 뒤면 null이다.
    const SharedPtr<RelatedAssetBar>& RelatedAssets() const noexcept {
        return relatedAssets_;
    }

    // Skeleton Tree 탭이다. Release 뒤에도 요소는 남지만 비어 있다.
    AnimationSkeletonTreeTab* SkeletonTree() const noexcept {
        return skeletonTree_.Get();
    }

    // Composition Sections 탭의 내용이다. 요소는 Release 뒤에도 남는다.
    const SharedPtr<AnimationCompositionSectionsPanel>& Sections() const noexcept {
        return sections_;
    }

    // Curve Editor 탭의 내용이다. 요소는 Release 뒤에도 남는다.
    const SharedPtr<AnimationCurveEditorPanel>& CurveEditor() const noexcept {
        return curveEditor_;
    }

    // Slot Manager 탭의 내용이다. 요소는 Release 뒤에도 남는다.
    const SharedPtr<AnimationSlotManagerPanel>& SlotManager() const noexcept {
        return slotManager_;
    }

    // 저장 전의 물음이다.
    AnimationSlotSaveQuestion& SaveQuestion() noexcept {
        return saveQuestion_;
    }

    // Release 뒤에는 Empty다.
    AnimationCompositionStatus Status() noexcept;

    // 문제가 있는 자리로 간다(13.14.9절). 세그먼트와 섹션과 이벤트는 고르고 첫째가 보이게 옮긴다.
    // 줄은 보이게 넘긴다. 고칠 자리가 없으면 아무 일도 하지 않고, 나머지는 Asset Details를 보인다.
    void ShowProblem(const AnimationCompositionProblem& problem) noexcept;

    // 프레임마다 하는 일이다(시험이 바로 부른다): 길이와 상태와 클립 목록을 에셋에 맞춘다.
    void Update() noexcept;

    // 셸 self-test의 내용 검사다. 버려도 되는 프로젝트면 클립으로 채워 화면을 찍는다. 미리 보기
    // 메시를 적어 둔 컴포지션이면 재생까지 본다. 실패는 Error 로그와 거짓이다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

private:
    Result<void> BuildTimeline(const AnimationCompositionWindowArgs& args) noexcept;
    // 타임라인의 Options로 고른 것을 줄에 넘긴다.
    void ApplyTimelineOptions(const AnimationTimelineOptions& options) noexcept;
    Result<void> BuildCurveEditor(const AnimationCompositionWindowArgs& args) noexcept;
    // Curve Editor를 열거나 앞으로 가져와 커브를 보인다.
    void EditCurve(uint32 curve) noexcept;
    Result<void> BuildSlotManager(const AnimationCompositionWindowArgs& args) noexcept;
    // Slot Manager를 열거나 앞으로 가져와 슬롯을 고른다. None이면 고르지 않는다.
    void OpenSlotManager(Name slot) noexcept;

    // ---- 미리 보기(AnimationCompositionWindowPreview.cpp) ----

    Result<void> BuildPreview(const AnimationCompositionWindowArgs& args) noexcept;
    // Skeleton Tree 탭을 등록한다.
    Result<void> BuildSkeletonTree(const AnimationCompositionWindowArgs& args,
                                   ui::DockManager& area) noexcept;
    Result<void> BuildPreviewScene(const AnimationCompositionWindowArgs& args,
                                   ui::DockManager& area) noexcept;
    void ConnectPreviewScene() noexcept;
    // 명령을 지은 뒤에 부른다.
    Result<void> BuildSections() noexcept;
    // 타임라인에서 누른 섹션을 미리 본다.
    void OnItemClicked(const ui::TrackHit& hit) noexcept;
    // 미리 보기를 문서에 맞추고 그 시간을 눈금에 보인다.
    void UpdatePreview() noexcept;
    void ShowPreviewTime() noexcept;
    // 문서의 길이와 frame rate를 눈금에 준다.
    void UpdateTimeline() noexcept;
    // 타임라인과 미리 보기가 서로 부르지 않게 한다.
    void DisconnectPreview() noexcept;
    void ReleasePreview() noexcept;

    // ---- 화면 ----

    // 타임라인의 명령, 메뉴, 끌어 놓기다.
    Result<void> BuildCommands(const AnimationCompositionWindowArgs& args) noexcept;
    AnimationCompositionWorkspace MakeWorkspace(const ui::Platform& platform) noexcept;
    // 에셋의 속성 화면과, 고른 섹션과 세그먼트와 이벤트의 속성 화면이다.
    Result<void> BuildDetails(const AnimationCompositionWindowArgs& args) noexcept;
    // 고른 것과 바뀐 값을 두 속성 화면에 맞춘다.
    void UpdateDetails(bool isChanged) noexcept;
    // 두 속성 화면이 보일 객체를 맞춘다. 파생 컴포지션이면 부모를 고칠 수 없게 보인다(14.5절).
    void UpdateDetailsOwner() noexcept;
    // content가 object를 보이게 한다. null이면 비운다. 실패는 로그로 남기고 거짓이다.
    bool ShowDetails(const AssetDetailsContent& content, ObjectHandle object) noexcept;
    Result<void> OpenParentDocument(ObjectHandle parent) noexcept;
    // 앞에 읽은 것과 다르면 참이다.
    bool ReadSelectedItems() noexcept;
    void ReleaseDetails() noexcept;
    // 놓을 수 있는 클립만 보이는 에셋 선택기다.
    Result<void> BuildClips() noexcept;
    Result<void> BuildDocks(const AnimationCompositionWindowArgs& args) noexcept;
    Result<void> RegisterTabs(ui::DockManager& area) noexcept;
    Result<void> PlaceTabs(const AnimationCompositionWindowArgs& args,
                           ui::DockManager& area) noexcept;

    void StartWatching() noexcept;
    Result<void> FillStatusMenu(ui::MenuBuilder& menu) noexcept;

    // 클립의 문제면 그 클립을 쓰는 세그먼트 모두다.
    Result<void> CollectProblemItems(const AnimationCompositionProblem& problem,
                                     Array<ui::TrackItemId>& out) const noexcept;
    void ShowTab(StringView tab) noexcept;

    bool CanUseClip(AssetId clip) noexcept;
    void OpenClip(AssetId clip) noexcept;
    // Asset Browser에서 보인다.
    void BrowseClip(AssetId clip) noexcept;
    void OpenParent(AssetId parent) noexcept;
    void BrowseParent(AssetId parent) noexcept;
    // 등록된 편집기로 연다. 열 수 없으면 title과 까닭을 알린다.
    void OpenAsset(TypeId type, AssetId asset, TextLiteral title, TextLiteral noEditor) noexcept;
    void BrowseAsset(AssetId asset, TextLiteral title) noexcept;
    void Notify(const Text& title, const Text& detail, bool isFailure) noexcept;
    Result<void> FillForSelfCheck() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    AssetEditorWindow* window_ = nullptr;
    ShellAssetBrowsing* browsing_ = nullptr;
    AssetKindRegistry* kinds_ = nullptr;
    EditorAssetSession* session_ = nullptr;
    ObjectHandle composition_{};

    // 트랙과 화면이 빌린다. 먼저 선언해 나중에 부순다.
    AnimationCompositionEdits edits_;
    AnimationCompositionTracks tracks_;
    AnimationCompositionEventEditing eventEditing_;
    AnimationEventTracks eventTracks_;
    AnimationCompositionCurveEditing curveEditing_;
    AnimationCurveTracks curveTracks_;
    AnimationCompositionTimingNumbers timingNumbers_;
    AnimationCompositionTimingTracks timingTracks_;
    // 화면이 보이는 소스다.
    AnimationTimelineRowStack rows_;
    // 화면이 편집 묶음을 알리는 곳이다. rows_에 전한다.
    AnimationCompositionDragFollower follower_;
    SharedPtr<AnimationTimelineView> timeline_;
    SharedPtr<AnimationCurveEditorPanel> curveEditor_;
    SharedPtr<AnimationSlotManagerPanel> slotManager_;
    AnimationSlotSaveQuestion saveQuestion_;
    SharedPtr<AnimationCompositionPreview> preview_;
    SharedPtr<PreviewSceneTab> previewScene_;
    SharedPtr<AnimationSkeletonTreeTab> skeletonTree_;
    // preview_의 화면을 읽는다. Release가 먼저 놓는다.
    SharedPtr<RelatedAssetBar> relatedAssets_;
    SharedPtr<AnimationCompositionSectionsPanel> sections_;
    SharedPtr<ui::CommandList> windowCommands_;
    // 눈금에 마지막으로 준 미리 보기의 시간이다. 같으면 다시 주지 않아 눈금만 옮길 수 있다.
    Optional<double> followedTime_;
    uint32 followedMoves_ = 0;
    // 그때의 눈금의 시간이다. 달라졌으면 사용자가 눈금만 옮긴 것이다.
    double shownTime_ = 0.0;
    SharedPtr<AnimationCompositionCommands> commands_;
    SharedPtr<AnimationCompositionDropTarget> drops_;
    // 두 속성 화면의 칸이다. 화면을 놓기 전에 비운다.
    AnimationCells cells_;
    SharedPtr<AnimationCompositionDetails> layout_;
    SharedPtr<AnimationCompositionItemDetails> itemLayout_;
    AssetDetailsContent details_{};
    AssetDetailsContent itemDetails_{};
    EditDocument* document_ = nullptr;
    EditCommands* editCommands_ = nullptr;
    // 파생 컴포지션일 때 부모를 담는다. 두 속성 화면보다 나중에 부순다.
    UniquePtr<AnimationCompositionParentDocument> parentDocument_;
    // 두 속성 화면이 읽는 객체다. 컴포지션 자신이거나 부모이고, 보일 것이 없으면 null이다.
    ObjectHandle detailsOwner_{};
    // 고른 것의 속성 화면이 대상을 보이는지다.
    bool showsItems_ = false;
    SharedPtr<ui::Element> clips_;
    AssetPickerRefresh refreshClips_{};
    SharedPtr<ui::DockManager> docks_;

    SharedPtr<ui::UiTimer> watch_;
    // 툴바가 보이는 상태와, 그것을 마지막으로 견준 edits_의 번호다.
    AnimationCompositionStatus shown_{};
    uint64 watched_ = 0;
    // 클립 목록을 마지막으로 거른 에셋 색인의 번호와 스켈레톤이다.
    uint64 listedIndex_ = 0;
    ObjectHandle listedSkeleton_{};
    bool isReleased_ = false;
};

} // namespace rocks::editor
