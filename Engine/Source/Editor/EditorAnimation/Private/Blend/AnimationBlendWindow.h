#pragma once

#include "AnimationBlendAnalyzer.h"
#include "../Details/AnimationCells.h"
#include "AnimationBlendEdits.h"
#include "AnimationBlendMeasurements.h"
#include "AnimationBlendStatus.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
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
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendDetails;
class AnimationBlendDropTarget;
class AnimationBlendGrid;
class AnimationBlendGridCommands;
class AnimationBlendPreview;
class AnimationBlendSampleCells;
class AssetEditorWindow;
class AnimationSkeletonPreferences;
class AnimationSkeletonTreeTab;
class AssetKindRegistry;
class EditorViewportModuleApi;
class PreviewSceneTab;
class RelatedAssetBar;
class RelatedAssetHistory;
class ShellAssetBrowsing;
class ShellExtensions;
struct PanelSelfCheckContext;

// 블렌드 편집기 창 하나를 지을 재료다. 포인터가 가리키는 것은 Release까지 산다. editor는 Build
// 동안만 쓴다.
struct AnimationBlendWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    ShellExtensions* extensions = nullptr;
    // 클립보드다. 없는 함수의 명령은 꺼진다.
    ui::Platform platform{};
    // DefineAnimationBlendCommands를 한 셋이다.
    SharedPtr<ui::CommandSet> commandSet{};
    // 미리 보기의 조명 설정을 맡은 모듈이다. 없으면 Preview Scene Settings 탭이 없다.
    EditorViewportModuleApi* viewports = nullptr;
    // 스켈레톤 보기의 사용자 설정이다. 없으면 처음 값만 보이고 고칠 수 없다.
    AnimationSkeletonPreferences* skeletons = nullptr;
    // 연 에셋의 기록이다. 없으면 관련 에셋 줄이 없다.
    RelatedAssetHistory* relatedAssets = nullptr;
};

// 블렌드 편집기 창의 내용이다(Docs/Design/AnimationBlend 10.2, 10.11.5절 — UE
// FAnimationBlendSpaceEditorToolkit). 독 영역에 미리 보기, 격자 화면과 재생 막대, Asset Details,
// Preview Scene Settings, 놓을 수 있는 클립의 Asset Browser를 두고, 편집 클래스, 명령, 끌어 놓기를
// 잇는다. UI 스레드 전용이다.
//
// 수명: 독 영역과 탭 내용은 셸 창이 쥔다. 이 객체는 host가 부를 release가 쥐고, 그 뒤 부서진다.
//
// 사용 예(등록의 창 공장):
//   auto window = SharedPtr<AnimationBlendWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build({.editor = &args, ...}); !built) { ... }
//   // Docks()를 창 내용으로 넘긴다
class AnimationBlendWindow final : public EnableSharedFromThis<AnimationBlendWindow> {
public:
    explicit AnimationBlendWindow(Allocator& allocator) noexcept;
    ~AnimationBlendWindow() noexcept;

    AnimationBlendWindow(const AnimationBlendWindow&) = delete;
    AnimationBlendWindow& operator=(const AnimationBlendWindow&) = delete;

    // 한 번만 부른다. 오류: 재료가 모자람 InvalidArgument, 에셋을 읽거나 부품을 만드는 오류(만든
    // 것은 모두 놓는다).
    Result<void> Build(const AnimationBlendWindowArgs& args) noexcept;
    // 문서와 셸을 놓는다. 두 번째는 아무것도 하지 않는다.
    void Release() noexcept;

    // Release가 끝났는지다. 화면 나무가 쥔 창은 놓은 뒤에도 남는다.
    bool IsReleased() const noexcept {
        return isReleased_;
    }

    // 상태 아이콘을 더한다. 놓였으면 아무것도 더하지 않는다.
    Result<void> FillToolBar(ui::ToolBarBuilder& bar) noexcept;
    // 재생할 수 없는 블렌드면 알린 뒤 저장하게 한다(AssetEditorContent::confirmSave).
    Result<void> AskBeforeSave(AssetEditorCloseReply&& reply) noexcept;

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    AnimationBlendEdits& Edits() noexcept {
        return edits_;
    }

    AnimationBlendGrid& Grid() const noexcept {
        return *grid_;
    }

    // 창 전체가 듣는 명령 목록이다. 놓은 뒤에는 모든 명령이 꺼져 있다.
    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return windowCommands_;
    }

    // Build 전이면 null이다. 놓은 뒤에는 장면이 없다.
    const SharedPtr<AnimationBlendPreview>& Preview() const noexcept {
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

    AnimationBlendStatus Status() noexcept;

    // 셸 self-test의 내용 검사다. 버려도 되는 프로젝트면 표본 아홉 개로 채워 화면을 찍는다. 실패는
    // Error 로그와 거짓이다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

private:
    Result<void> BuildGrid(const AnimationBlendWindowArgs& args) noexcept;
    // 표본의 칸과 속성 화면의 배치다. 격자 화면보다 먼저 만든다.
    Result<void> BuildDetails() noexcept;
    // 놓을 수 있는 클립만 보이는 에셋 선택기다.
    Result<void> BuildClips() noexcept;
    // 미리 보기와 창의 명령을 만들고 격자 화면의 점을 잇는다.
    Result<void> BuildPreview(const AnimationBlendWindowArgs& args) noexcept;
    Result<void> BuildDocks(const AnimationBlendWindowArgs& args) noexcept;
    Result<void> RegisterTabs(ui::DockManager& area) noexcept;
    // 기본 배치다(10.11.5절).
    Result<void> PlaceTabs(ui::DockManager& area) noexcept;
    // 격자 화면과 그 아래의 재생 막대다.
    Result<SharedPtr<ui::Element>> MakeGridContent() noexcept;
    // Skeleton Tree 탭을 등록한다.
    Result<void> BuildSkeletonTree(const AnimationBlendWindowArgs& args,
                                   ui::DockManager& area) noexcept;
    Result<void> BuildPreviewScene(const AnimationBlendWindowArgs& args,
                                   ui::DockManager& area) noexcept;
    void ConnectPreviewScene() noexcept;
    void UpdatePreview() noexcept;
    void ShowPreviewInput() noexcept;
    void ReleasePreview() noexcept;
    // 프레임마다 값과 고른 표본을 본다. 속성 화면의 칸과 클립 목록을 맞추고, 문제가 바뀌면 툴바를
    // 다시 짓게 한다. 격자 탭이 가려져도 돈다.
    void StartWatching() noexcept;
    void Watch() noexcept;
    Result<void> FillStatusMenu(ui::MenuBuilder& menu) noexcept;
    // 문제가 있는 표본을 고르고, 표본의 문제가 아니면 Asset Details를 보인다.
    void ShowIssue(const Optional<uint32>& sample) noexcept;
    void SelectSample(uint32 sample) noexcept;
    void OpenClip(AssetId clip) noexcept;
    void BrowseClip(AssetId clip) noexcept;
    void Notify(const Text& title, const Text& detail, bool isFailure) noexcept;
    Result<void> FillForSelfCheck() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    AssetEditorWindow* window_ = nullptr;
    ShellAssetBrowsing* browsing_ = nullptr;
    AssetKindRegistry* kinds_ = nullptr;
    EditorAssetSession* session_ = nullptr;
    ObjectHandle blend_{};
    AssetId asset_{};

    // 격자 화면, 명령, 끌어 놓기가 빌린다. 먼저 선언해 나중에 부순다.
    AnimationBlendEdits edits_;
    AnimationBlendMeasurements measurements_;
    AnimationBlendAnalyzer analyzer_;
    AnimationCells cells_;
    SharedPtr<AnimationBlendSampleCells> samples_;
    SharedPtr<AnimationBlendDetails> layout_;
    SharedPtr<AnimationBlendGrid> grid_;
    SharedPtr<AnimationBlendGridCommands> commands_;
    SharedPtr<AnimationBlendDropTarget> drops_;
    SharedPtr<AnimationBlendPreview> preview_;
    SharedPtr<PreviewSceneTab> previewScene_;
    SharedPtr<AnimationSkeletonTreeTab> skeletonTree_;
    // preview_의 화면을 읽는다. Release가 먼저 놓는다.
    SharedPtr<RelatedAssetBar> relatedAssets_;
    SharedPtr<ui::CommandList> windowCommands_;
    AssetDetailsContent details_{};
    SharedPtr<ui::Element> clips_;
    AssetPickerRefresh refreshClips_{};
    SharedPtr<ui::DockManager> docks_;

    SharedPtr<ui::UiTimer> watch_;
    // 툴바가 보이는 상태와, 그것을 마지막으로 견준 edits_의 번호다.
    AnimationBlendStatus shown_{};
    uint64 watched_ = 0;
    // 속성 화면의 칸을 마지막으로 맞춘 번호와 고른 표본이다.
    uint64 followed_ = 0;
    Optional<uint32> followedSample_{};
    // 클립 목록을 마지막으로 거른 에셋 색인의 번호와 표본들의 가산 종류다.
    uint64 listedIndex_ = 0;
    Optional<AdditiveType> listedAdditive_{};
    bool isReleased_ = false;
};

} // namespace rocks::editor
