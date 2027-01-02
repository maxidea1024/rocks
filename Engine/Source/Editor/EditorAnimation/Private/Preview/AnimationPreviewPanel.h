#pragma once

#include "AnimationPreview.h"
#include "AnimationPreviewAsset.h"
#include "AnimationPreviewEvents.h"
#include "AnimationPreviewKind.h"
#include "AnimationPreviewMeshPicker.h"
#include "AnimationPreviewSkeleton.h"

#include <Animation/RootMotionMode.h>
#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <SkeletonView/RelatedAssetFinder.h>

namespace rocks {

class NamePool;
class SkeletalMeshComponent;
struct SkeletalMeshClipEvent;

} // namespace rocks

namespace rocks::ui {

class CommandList;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationSkeletonPreferences;
class AssetEditorWindow;
class EditCommands;
class EditDocument;
class EditorAssetSession;
class EditorViewportModuleApi;
class ShellAssetBrowsing;
struct AssetEditorArgs;

// 화면을 지을 재료다. 포인터가 가리키는 것은 Release까지 산다. editor는 Build 동안만 쓴다.
struct AnimationPreviewPanelArgs {
    const AssetEditorArgs* editor = nullptr;
    // World와 로그의 이름이다. 이 객체보다 오래 산다.
    StringView name{};
    // viewport에서 바꾼 조명을 저장할 모듈이다. 없어도 된다.
    EditorViewportModuleApi* viewports = nullptr;
    // 스켈레톤 보기의 사용자 설정이다. 없으면 처음 값만 보이고 고칠 수 없다.
    AnimationSkeletonPreferences* skeletons = nullptr;
    // 캐릭터가 움직일 때의 방식이다(AnimationPreview::Build의 moving).
    RootMotionMode moving = RootMotionMode::Everything;
    // 창의 에셋을 읽고 쓰는 함수다.
    AnimationPreviewAsset asset{};
    AssetId id{};
    // 하지 못한 일을 창 알림으로 보인다. 둘째 글은 비어 있을 수 있다.
    Delegate<void(Text&&, Text&&)> notify{};
};

// 캐릭터의 한 프레임이다(AnimationPreviewPanel::Advance).
struct AnimationPreviewStep {
    // 진행할 시간(초)이다. 0이어도 자세를 다시 구한다.
    double seconds = 0.0;
    // 이벤트의 글이 흐를 실제 시간(초)이다. 멈춰 있으면 0이다.
    double shownSeconds = 0.0;
    // 이번 진행의 이벤트를 보일지다.
    bool showsEvents = true;
};

// 애니메이션 에셋 창들이 함께 쓰는 미리 보기 화면이다(Docs/Design/AnimationBlend 10.11.1절): 장면과
// 캐릭터, 뼈대와 소켓, 메시 고르기와 이름, 끌어 놓기, 에셋의 previewMesh, 이벤트의 글, 안내 글.
// 무엇을 재생하는지 모른다. 그것은 쓰는 쪽이 Preview의 SetDrive로 정하고, 그 안에서 Advance를
// 부른다.
//
// 사용 예(창의 미리 보기):
//   auto panel = SharedPtr<AnimationPreviewPanel>::TryMake(allocator, allocator);
//   (void)panel.Value()->Build({.editor = &editor, .name = "AnimationBlendPreview", ...});
//   panel.Value()->Preview()->SetDrive(AnimationPreview::Drive::CreateRaw(this, &Preview::Drive));
//   panel.Value()->Update();                         // 프레임마다
//   panel.Value()->ShowMessage(Text(NoMesh), true);  // 상태가 바뀌면
//   panel.Value()->Release();                        // 재생하던 에셋을 놓기 전
//
// 수명: 메뉴와 명령은 이 객체를 약하게 잡는다. UI 스레드 전용이다.
class AnimationPreviewPanel final : public EnableSharedFromThis<AnimationPreviewPanel> {
public:
    explicit AnimationPreviewPanel(Allocator& allocator) noexcept;
    ~AnimationPreviewPanel() noexcept;

    AnimationPreviewPanel(const AnimationPreviewPanel&) = delete;
    AnimationPreviewPanel& operator=(const AnimationPreviewPanel&) = delete;

    // viewport와 장면을 짓는다. 장면을 만들 수 없어도 성공이다(AnimationPreview::Build). 오류:
    // 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 화면 부품의 오류.
    Result<void> Build(AnimationPreviewPanelArgs&& args) noexcept;

    // viewport의 Show 메뉴에 Animation과 Bones를 더한다. commands는 MapAnimationPreviewCommands와
    // MapAnimationSkeletonCommands를 한 목록이다. Build 전이거나 놓은 뒤면 무동작이다.
    void SetShowMenu(const SharedPtr<ui::CommandList>& commands, uint64 domain,
                     AnimationPreviewKind kind) noexcept;

    // 에셋과 색인을 보고 메시, 이름, LOD, 이벤트의 글을 맞춘다. 놓은 뒤면 무동작이다.
    void Update() noexcept;

    // 마지막 Update 뒤에 보일 것이 바뀌었는지다.
    bool NeedsUpdate() const noexcept;

    // World를 부순다. 여러 번 불러도 된다.
    void Release() noexcept;

    // Release까지, 그리고 Build 뒤에만 null이 아니다. viewport는 늘 있다.
    AnimationPreview* Preview() const noexcept {
        return preview_.Get();
    }

    // 장면이 있는지다. 놓은 뒤면 거짓이다.
    bool HasScene() const noexcept {
        return preview_ && preview_->HasScene();
    }

    // 뼈대, 소켓, 이름이다. Release까지, 그리고 Build 뒤에만 null이 아니다.
    AnimationPreviewSkeleton* Skeleton() noexcept {
        return preview_ ? &skeleton_ : nullptr;
    }

    // 캐릭터를 진행한다. Preview의 Drive 안에서 부른다. 오류: AdvanceInEditor의 오류.
    Result<void> Advance(SkeletalMeshComponent& mesh, const AnimationPreviewStep& step) noexcept;

    // mesh가 쓰는 이름의 pool이다. 다른 World의 캐릭터여도 된다. 메시가 로드되지 않았거나 그
    // World에 pool이 없으면 null이다.
    NamePool* NamesOf(const SkeletalMeshComponent& mesh) const noexcept;

    // 화면의 안내 글을 바꾼다. isCenter가 참이면 가운데, 거짓이면 위의 경고 띠다. 빈 글이면 둘 다
    // 지운다. 놓은 뒤면 무동작이다.
    void ShowMessage(const Text& message, bool isCenter) noexcept;

    // 메시의 로드가 끝났는데 메시가 없는지다.
    bool IsMeshFailed() const noexcept;

    // Realtime이 꺼져 있어도 다음 프레임을 그린다.
    void RequestRedraw() noexcept;

    // --- 메시 ---
    // 메시를 고를 때 쓰는 셸의 에셋 선택기다. 없거나 놓은 뒤면 null이다.
    ShellAssetBrowsing* Browsing() const noexcept {
        return browsing_;
    }

    const AnimationPreviewMeshPicker& Meshes() const noexcept {
        return picker_;
    }

    // 지금 메시의 이름이다. 메시가 없으면 비어 있다.
    StringView MeshName() const noexcept {
        return meshName_.View();
    }

    // 관련 에셋 줄에 넘길 지금 값이다(10.11.7절). 스켈레톤은 저장하지 않은 것도 바로 보이고,
    // 메시는 화면에 보이는 것이다. 읽지 못한 값은 빈 id이고 로그를 남기지 않는다. Build 전이거나
    // 놓은 뒤면 비었다. 프레임마다 불러도 된다.
    RelatedAssetSubject RelatedSubject() const noexcept;

    // 메시를 고르고 에셋에 적을 수 있는지다. 다른 캐릭터를 따라 하는 동안에는 그 메시를 보이므로
    // 거짓이다. 스켈레톤을 가리지 않는 에셋은 고르면 바로 적으므로, 읽기만 하는 에셋이면 거짓이다.
    bool CanChangeMesh() const noexcept;

    // 이 창에서만 mesh를 보인다. 스켈레톤을 가리지 않는 에셋이면 에셋에 적는다(실행 취소 한 단계).
    // 보이거나 적을 수 없으면 알린다. CanChangeMesh가 거짓이면 무동작이다.
    void ChooseMesh(AssetId mesh) noexcept;

    // 지금 메시를 에셋의 previewMesh에 적는다. 실행 취소 한 단계다. CanApplyMesh가 거짓이면
    // 무동작이고, 쓰지 못하면 알린다.
    void ApplyMesh() noexcept;
    // 고른 메시가 적어 둔 것과 다르고, 에셋을 고칠 수 있고, 그 마운트에서 참조할 수 있는지다.
    bool CanApplyMesh() const noexcept;

    // --- 이벤트 ---
    // viewport의 왼쪽 아래에 보이는 이벤트다.
    const AnimationPreviewEvents& Events() const noexcept {
        return events_;
    }

    void ClearEvents() noexcept {
        events_.Clear();
    }

private:
    // 화면에 보이는 메시다. 따라 하는 동안에는 따라 하는 캐릭터의 것이다. 없으면 빈 id다.
    AssetId ShownMesh() const noexcept;
    Result<void> FollowEvents() noexcept;
    void ConnectDrop() noexcept;
    void OnEvent(const SkeletalMeshClipEvent& event) noexcept;
    // 패키지가 바뀌었으면 스켈레톤과 적어 둔 메시를 읽는다.
    void ReadAsset() noexcept;
    uint64 Generation() const noexcept;
    // 이벤트를 껐는데 앞에 난 것이 남아 있는지다. Build 뒤에만 부른다.
    bool HidesEvents() const noexcept;
    // mesh를 에셋의 previewMesh에 적는다. 쓰지 못하면 알린다.
    void WriteMesh(AssetId mesh) noexcept;
    void KeepLod() noexcept;
    // 고른 LOD가 지금 메시에 없는지다.
    bool IsLodMissing() const noexcept;
    void ShowNotice() noexcept;
    void ShowMeshName() noexcept;
    void Notify(Text&& text, ErrorCode error) noexcept;

    Allocator& allocator_;
    AnimationPreviewPanelArgs args_{};
    EditDocument* document_ = nullptr;
    ObjectHandle object_{};
    EditorAssetSession* assets_ = nullptr;
    EditCommands* edits_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    ShellAssetBrowsing* browsing_ = nullptr;
    UniquePtr<AnimationPreview> preview_;
    AnimationPreviewMeshPicker picker_;
    AnimationPreviewEvents events_;
    AnimationPreviewSkeleton skeleton_;
    DelegateHandle eventHandle_{};
    // 이벤트의 이름을 읽을 pool이다. 이벤트를 보이는 진행 동안만 있다.
    NamePool* names_ = nullptr;

    // 에셋에서 읽은 것과 그때의 세대다.
    AnimationPreviewAssetValue read_{};
    Optional<uint64> readGeneration_;
    uint64 seenRevision_ = 0;

    // 화면에 보이는 것이다.
    String meshName_;
    Optional<uint64> shownEvents_;
    bool isFailureShown_ = false;
    bool isStale_ = false;
};

} // namespace rocks::editor
