#pragma once

#include "../../Blend/Preview/AnimationBlendPlayState.h"
#include "../../Preview/AnimationPreviewControl.h"
#include "../../Preview/AnimationPreviewPanel.h"
#include "../../Preview/AnimationPreviewScrubBar.h"
#include "../../Preview/AnimationPreviewSpeed.h"
#include "../../Preview/AnimationPreviewTimeline.h"
#include "../../Preview/AnimationPreviewTransport.h"
#include "IkRigPreviewMessage.h"
#include "IkRigPreviewPlayer.h"
#include "IkRigPreviewSolver.h"
#include "IkRigViewLayer.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class SkeletalMeshComponent;

} // namespace rocks

namespace rocks::ui {

class CommandList;
class Element;
class Frame;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationSkeletonPreferences;
class EditorViewportModuleApi;
class IkRigActions;
class IkRigGoalDrag;
class IkRigState;
struct AssetEditorArgs;

// 화면을 지을 재료다. 포인터가 가리키는 것은 Release까지 산다. editor는 Build 동안만 쓴다.
struct IkRigPreviewArgs {
    const AssetEditorArgs* editor = nullptr;
    // viewport에서 바꾼 조명을 저장할 모듈이다. 없어도 된다.
    EditorViewportModuleApi* viewports = nullptr;
    // 스켈레톤 보기의 사용자 설정이다. 없으면 처음 값만 보이고 고칠 수 없다.
    AnimationSkeletonPreferences* skeletons = nullptr;
    // 창의 rig다. 시작한 것이어야 한다.
    IkRigState* state = nullptr;
    // viewport에서 고른 것을 고치고 지운다.
    IkRigGoalDrag* goals = nullptr;
    IkRigActions* actions = nullptr;
    AssetId asset{};
    // 하지 못한 일을 창 알림으로 보인다. 둘째 글은 비어 있을 수 있다.
    Delegate<void(Text&&, Text&&)> notify{};
};

// IK Rig 창의 미리 보기다(Docs/Design/IkRig 6.8절): 기준 자세나 고른 애니메이션을 rig로 풀어 같은
// 프레임에 보인다. 문제가 있으면 viewport에 테두리와 안내 글을 보인다. 에셋을 고치는 것은 메시를
// 고를 때뿐이다.
//
// 사용 예(창):
//   auto preview = SharedPtr<IkRigPreview>::TryMake(allocator, allocator);
//   (void)preview.Value()->Build({.editor = &editor, .state = &state, .goals = &goalDrag,
//                                  .actions = &actions, .asset = rig, ...});
//   (void)preview.Value()->Connect(commands);      // 재생 명령을 넣은 목록
//   ...preview.Value()->Content()를 Viewport 탭에...
//   preview.Value()->PlayAsset(walk);              // Asset Browser에서 두 번 누르면
//   preview.Value()->Update();                     // 프레임마다, state.Update() 뒤
//   preview.Value()->Release();                    // state를 놓기 전
//
// 수명: 명령과 메뉴는 이 객체를 약하게 잡는다. 요소는 탭이 더 쥘 수 있다. UI 스레드 전용이다.
class IkRigPreview final : public AnimationPreviewControl,
                           public AnimationPreviewTimeline,
                           public EnableSharedFromThis<IkRigPreview> {
public:
    explicit IkRigPreview(Allocator& allocator) noexcept;
    ~IkRigPreview() noexcept override;

    // viewport와 장면을 짓는다. 장면을 만들 수 없어도 성공이다(AnimationPreview::Build). 오류:
    // 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 화면 부품의 오류.
    Result<void> Build(IkRigPreviewArgs&& args) noexcept;

    // 재생 막대를 짓고 viewport의 Show 메뉴에 Animation을 더한다. commands는
    // MapAnimationPreviewCommands를 한 목록이다. 오류: Build 전 NotReady, 두 번 AlreadyExists,
    // 막대의 오류.
    Result<void> Connect(const SharedPtr<ui::CommandList>& commands) noexcept;

    // 메시와 rig에 맞춰 안내 글, 테두리, 재생 막대를 고친다. 새 메시의 스켈레톤과 맞지 않는
    // 애니메이션이면 기준 자세로 돌아간다. 놓은 뒤면 무동작이다.
    void Update() noexcept;

    // 재생을 끝내고 World를 부순다. 여러 번 불러도 된다.
    void Release() noexcept;

    // viewport, 테두리, 재생 막대를 쌓은 것이다. Connect 전이면 null이다.
    SharedPtr<ui::Element> Content() const noexcept;

    // 장면과 메시 고르기다. Build 전이면 null이다.
    const SharedPtr<AnimationPreviewPanel>& Panel() const noexcept {
        return panel_;
    }

    // --- 재생할 것 ---

    // asset(클립, 블렌드, 컴포지션)을 처음부터 재생한다. 다른 에셋이거나 지금 메시의 스켈레톤과
    // 맞지 않으면 아무 일도 하지 않고 거짓이다.
    bool PlayAsset(AssetId asset) noexcept;
    // 재생을 멈추고 기준 자세를 보인다.
    void ShowReferencePose() noexcept;

    // 재생하는 에셋이다. 기준 자세면 빈 id다.
    AssetId PlayedAsset() const noexcept {
        return player_.Asset();
    }

    // 지금 메시의 스켈레톤이다. 메시가 없으면 빈 id다.
    AssetId Skeleton() const noexcept;

    // --- 푸는 것 ---

    // 화면에 보이는 캐릭터에서 본의 자리(메시 공간)다. 메시가 로드되기 전이거나 그 본이 없으면 빈
    // 값이다.
    Optional<Transform> ReadBone(Name bone) const noexcept;

    // 목표의 자리와 끄는 동안의 값이다(Docs/Design/IkRig 6.9절).
    IkRigPreviewSolver& Solver() noexcept {
        return solver_;
    }

    const IkRigPreviewSolver& Solver() const noexcept {
        return solver_;
    }

    // 목표와 본을 고르고 끄는 도구다.
    IkRigViewLayer& Layer() noexcept {
        return layer_;
    }

    IkRigPreviewMessage Message() const noexcept {
        return message_;
    }

    IkRigPreviewHealth Health() const noexcept {
        return health_;
    }

    AnimationPreviewScrubBar* ScrubBar() const noexcept {
        return scrub_.Get();
    }

    // --- AnimationPreviewControl ---
    using AnimationPreviewControl::Timeline;

    AnimationPreview* Preview() const noexcept override {
        return panel_ ? panel_->Preview() : nullptr;
    }

    AnimationPreviewTimeline* Timeline() noexcept override {
        return this;
    }

    bool HasRootMotion() const noexcept override {
        return player_.Seen().hasRootMotion;
    }

    bool CanPlay() const noexcept override;
    bool IsPlaying() const noexcept override {
        return !PlayedAsset().IsNull() && state_.IsPlaying();
    }

    void SetPlaying(bool isPlaying) noexcept override;
    void StepForward() noexcept override;
    bool CanRestart() const noexcept override {
        return CanSeek();
    }

    void Restart() noexcept override;

    const AnimationPreviewSpeed& Speed() const noexcept override {
        return speed_;
    }

    void ChooseSpeed(AnimationPreviewSpeedChoice choice) noexcept override;
    Result<void> SetCustomSpeed(double speed) noexcept override;

    bool CanTogglePostProcess() const noexcept override {
        return CanPlay();
    }

    bool IsPostProcessShown() const noexcept override {
        return isPostProcessShown_;
    }

    void ShowPostProcess(bool isShown) noexcept override;

    // --- AnimationPreviewTimeline ---
    bool CanSeek() const noexcept override;
    Text WhyStill() const noexcept override;
    double Position() const noexcept override;
    void Seek(double position) noexcept override;

    void ToStart() noexcept override {
        Seek(0.0);
    }

    void ToEnd() noexcept override {
        Seek(1.0);
    }

    Text PositionText() const noexcept override;
    Text PositionToolTip() const noexcept override;

    AnimationPreviewDirection Direction() const noexcept override {
        return state_.Direction();
    }

    void Play(AnimationPreviewDirection direction) noexcept override;
    void StepBackward() noexcept override;

    bool IsLooping() const noexcept override {
        return state_.IsLooping();
    }

    void SetLooping(bool isLooping) noexcept override;

private:
    // AnimationPreview의 Drive다.
    Result<void> Advance(SkeletalMeshComponent& mesh, double seconds) noexcept;
    // AnimationPreview의 PoseEdit이다.
    Result<void> Solve(const SkeletalMeshComponent& mesh, Span<Transform3f> local) noexcept;
    Result<void> BuildContent() noexcept;
    IkRigPreviewStatus Status() const noexcept;
    void ShowStatus() noexcept;

    Allocator& allocator_;
    IkRigPreviewArgs args_{};
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<AnimationPreviewPanel> panel_;
    UniquePtr<AnimationPreviewScrubBar> scrub_;
    UniquePtr<AnimationPreviewTransport> transport_;
    SharedPtr<ui::VerticalStack> content_;
    SharedPtr<ui::Frame> border_;

    IkRigPreviewSolver solver_;
    IkRigPreviewPlayer player_;
    IkRigViewLayer layer_;
    AnimationBlendPlayState state_;
    AnimationPreviewSpeed speed_;

    IkRigPreviewMessage message_ = IkRigPreviewMessage::None;
    IkRigPreviewHealth health_ = IkRigPreviewHealth::Ready;
    bool isPostProcessShown_ = true;
};

} // namespace rocks::editor
