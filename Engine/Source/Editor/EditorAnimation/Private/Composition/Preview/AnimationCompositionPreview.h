#pragma once

#include "../../Preview/AnimationAppliedEdits.h"
#include "../../Preview/AnimationPreviewControl.h"
#include "../../Preview/AnimationPreviewPanel.h"
#include "../../Preview/AnimationPreviewSpeed.h"
#include "../../Preview/AnimationPreviewTimeline.h"
#include "../../Preview/AnimationPreviewTransport.h"
#include "AnimationCompositionPlace.h"
#include "AnimationCompositionPlayState.h"
#include "AnimationCompositionPreviewMessage.h"
#include "AnimationCompositionPreviewPlayer.h"
#include "AnimationCompositionPreviewVersions.h"

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class SkeletalMeshComponent;

} // namespace rocks

namespace rocks::ui {

class CommandList;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCompositionEdits;
class AnimationSkeletonPreferences;
class EditorAssetSession;
class EditorViewportModuleApi;
struct AssetEditorArgs;

// 화면을 지을 재료다. 포인터가 가리키는 것은 Release까지 산다. editor는 Build 동안만 쓴다.
struct AnimationCompositionPreviewArgs {
    const AssetEditorArgs* editor = nullptr;
    // viewport에서 바꾼 조명을 저장할 모듈이다. 없어도 된다.
    EditorViewportModuleApi* viewports = nullptr;
    // 스켈레톤 보기의 사용자 설정이다. 없으면 처음 값만 보이고 고칠 수 없다.
    AnimationSkeletonPreferences* skeletons = nullptr;
    // 창의 컴포지션이다. 시작한 것이어야 한다.
    AnimationCompositionEdits* edits = nullptr;
    AssetId asset{};
    // 하지 못한 일을 창 알림으로 보인다. 둘째 글은 비어 있을 수 있다.
    Delegate<void(Text&&, Text&&)> notify{};
};

// 컴포지션 창의 미리 보기다(Docs/Design/AnimationComposition 13.7, 13.15절): 재생할 판, 자리와
// 방향과 반복, 볼 섹션의 길, 보이는 줄, 캐릭터의 자리, 안내 글의 내용. 게임과 같은 컴포넌트의
// 재생으로 돈다. 장면과 메시 고르기는 AnimationPreviewPanel이 한다.
//
// 사용 예(창):
//   auto preview = SharedPtr<AnimationCompositionPreview>::TryMake(allocator, allocator);
//   (void)preview.Value()->Build({.editor = &editor, .edits = &edits, .asset = composition, ...});
//   ...preview.Value()->Viewport()를 Viewport 탭에...
//   (void)preview.Value()->Connect(commands);     // 재생 명령을 넣은 목록
//   ...preview.Value()->PlaybackBar()를 타임라인 아래에...
//   preview.Value()->SeekTime(time);              // 사용자가 눈금을 옮기면
//   preview.Value()->Update();                    // 프레임마다
//   preview.Value()->Release();                   // edits를 놓기 전
//
// 수명: 명령과 메뉴는 이 객체를 약하게 잡는다. 요소는 탭이 더 쥘 수 있다. UI 스레드 전용이다.
class AnimationCompositionPreview final : public AnimationPreviewControl,
                                          public AnimationPreviewTimeline,
                                          public EnableSharedFromThis<AnimationCompositionPreview> {
public:
    explicit AnimationCompositionPreview(Allocator& allocator) noexcept;
    ~AnimationCompositionPreview() noexcept override;

    // viewport와 장면을 짓고 지금 컴포지션을 적용한 상태로 붙잡는다. 장면을 만들 수 없어도
    // 성공이다(AnimationPreview::Build). 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists,
    // 화면 부품의 오류.
    Result<void> Build(AnimationCompositionPreviewArgs&& args) noexcept;

    // 재생 줄을 짓고 viewport의 Show 메뉴에 Animation을 더한다. commands는
    // MapAnimationPreviewCommands를 한 목록이다. 오류: Build 전 NotReady, 두 번 AlreadyExists,
    // 재생 줄의 오류.
    Result<void> Connect(const SharedPtr<ui::CommandList>& commands) noexcept;

    // 문서를 보고 재생할 판, 안내 글, 재생 줄을 맞춘다. 놓은 뒤면 무동작이다.
    void Update() noexcept;

    // 재생을 끝내고 World를 부순 뒤 적용한 상태를 놓는다. 여러 번 불러도 된다.
    void Release() noexcept;

    // viewport다. Build 전이나 놓은 뒤면 null이다.
    SharedPtr<ui::Element> Viewport() const noexcept;
    // 단추와 빠르기다. Connect 전이면 null이다.
    SharedPtr<ui::Element> PlaybackBar() const noexcept;

    // 장면과 메시 고르기다. Build 전이면 null이다.
    const SharedPtr<AnimationPreviewPanel>& Panel() const noexcept {
        return panel_;
    }

    // --- 타임라인 ---
    // 지금 자리의 시간(초)이다. CanSeek이 거짓이면 비어 있고, 그동안 타임라인의 시간은 사용자의
    // 것이다.
    Optional<double> Time() const noexcept;

    // 자리를 옮긴 횟수다. 있던 자리로 옮겨도 는다. 눈금을 다시 맞출 때를 안다.
    uint32 MoveCount() const noexcept {
        return state_.MoveCount();
    }

    // 멈추고 seconds로 간다. 아직 재생할 것이 없으면 처음 재생할 때 그 시간에서 시작한다.
    void SeekTime(double seconds) noexcept;

    // 지금 자리와 재생을 적고 돌아간다. 끄는 동안 잠시 다른 자리를 보일 때 쓴다.
    AnimationCompositionPlayState::Moment CapturePlay() const noexcept {
        return state_.Capture();
    }

    void RestorePlay(const AnimationCompositionPlayState::Moment& moment) noexcept {
        state_.Restore(moment);
    }

    // --- 섹션과 줄. number는 AnimationCompositionEdits의 항목 번호다 ---
    // 지금 보는 길과 사슬이다. 재생하는 판의 것이라 고치는 중인 문서와 다를 수 있다.
    const AnimationCompositionPlayState& State() const noexcept {
        return state_;
    }

    // AnimationCompositionPlayState::GoToSection과 같다.
    void GoToSection(uint32 number, const Optional<uint32>& head = {}) noexcept {
        state_.GoToSection(number, head);
    }

    void PreviewAll() noexcept {
        state_.PreviewAll();
    }

    // 캐릭터에 보일 줄이다. 그 줄이 없어지면 첫 줄이 보인다.
    void ShowTrack(uint32 number) noexcept {
        track_ = number;
    }

    // 지금 보이는 줄의 번호다. 줄이 없으면 AnimationCompositionDraft::NoId다.
    uint32 ShownTrack() const noexcept;

    // --- 상태(창과 시험) ---
    // 재생하는 에셋이다. 아직 없으면 빈 id다.
    AssetId PlayedAsset() const noexcept {
        return applied_.ShownAsset();
    }

    AnimationCompositionPreviewMessage Message() const noexcept {
        return message_;
    }

    AnimationPreviewTransport* Transport() const noexcept {
        return transport_.Get();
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
        return player_.HasRootMotion();
    }

    bool CanPlay() const noexcept override;
    bool IsPlaying() const noexcept override {
        return state_.IsPlaying();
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

    void ShowPostProcess(bool isShown) noexcept override {
        isPostProcessShown_ = isShown;
    }

    // --- AnimationPreviewTimeline ---
    bool CanSeek() const noexcept override;
    Text WhyStill() const noexcept override;
    double Position() const noexcept override;
    void Seek(double position) noexcept override;
    void ToStart() noexcept override;
    void ToEnd() noexcept override;

    // 시간은 타임라인이 보인다.
    Text PositionText() const noexcept override {
        return Text();
    }

    Text PositionToolTip() const noexcept override {
        return Text();
    }

    AnimationPreviewDirection Direction() const noexcept override {
        return state_.Direction();
    }

    void Play(AnimationPreviewDirection direction) noexcept override {
        state_.Play(direction);
    }

    void StepBackward() noexcept override;

    bool IsLooping() const noexcept override {
        return state_.IsLooping();
    }

    void SetLooping(bool isLooping) noexcept override {
        state_.SetLooping(isLooping);
    }

private:
    // AnimationPreview의 Drive다.
    Result<void> Advance(SkeletalMeshComponent& mesh, double seconds) noexcept;
    // 캐릭터를 place의 root motion만큼 옮긴 자리에 놓는다.
    Result<void> Place(SkeletalMeshComponent& mesh, const AnimationCompositionPlace& place,
                       bool isContinuous) noexcept;

    AnimationEditState EditState() noexcept;
    // 미리 보기 에셋에 새 판을 썼으면 그 번호를 적어 둔다.
    void FollowWritten() noexcept;
    void ShowMessage() noexcept;

    Allocator& allocator_;
    AnimationCompositionPreviewArgs args_{};
    SharedPtr<ui::TextShaper> shaper_;
    EditorAssetSession* assets_ = nullptr;
    // panel_의 World가 이것이 붙잡은 에셋을 재생한다.
    AnimationAppliedEdits applied_;
    SharedPtr<AnimationPreviewPanel> panel_;
    UniquePtr<AnimationPreviewTransport> transport_;
    AnimationPreviewSpeed speed_;

    // player_가 빌린다.
    AnimationCompositionPlayState state_;
    AnimationCompositionPreviewVersions versions_;
    AnimationCompositionPreviewPlayer player_;
    // versions_에 적은 판과, 마지막 Update가 본 문서의 번호다.
    Optional<uint64> recorded_;
    uint64 revision_ = 0;
    uint32 track_ = 0;

    AnimationCompositionPreviewMessage message_ = AnimationCompositionPreviewMessage::None;
    bool isPostProcessShown_ = true;
};

} // namespace rocks::editor
