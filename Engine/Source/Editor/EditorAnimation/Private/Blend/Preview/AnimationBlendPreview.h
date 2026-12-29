#pragma once

#include "../../Preview/AnimationAppliedEdits.h"
#include "../../Preview/AnimationPreviewControl.h"
#include "../../Preview/AnimationPreviewPanel.h"
#include "../../Preview/AnimationPreviewScrubBar.h"
#include "../../Preview/AnimationPreviewSpeed.h"
#include "../../Preview/AnimationPreviewTimeline.h"
#include "../../Preview/AnimationPreviewTransport.h"
#include "AnimationBlendPlayState.h"
#include "AnimationBlendPreviewMessage.h"

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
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
class HorizontalStack;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendEdits;
class AnimationSkeletonPreferences;
class EditorViewportModuleApi;
struct AssetEditorArgs;

// 화면을 지을 재료다. 포인터가 가리키는 것은 Release까지 산다. editor는 Build 동안만 쓴다.
struct AnimationBlendPreviewArgs {
    const AssetEditorArgs* editor = nullptr;
    // viewport에서 바꾼 조명을 저장할 모듈이다. 없어도 된다.
    EditorViewportModuleApi* viewports = nullptr;
    // 스켈레톤 보기의 사용자 설정이다. 없으면 처음 값만 보이고 고칠 수 없다.
    AnimationSkeletonPreferences* skeletons = nullptr;
    // 창의 블렌드다. 시작한 것이어야 한다.
    AnimationBlendEdits* edits = nullptr;
    AssetId asset{};
    // 하지 못한 일을 창 알림으로 보인다. 둘째 글은 비어 있을 수 있다.
    Delegate<void(Text&&, Text&&)> notify{};
};

// 블렌드 창의 미리 보기다(Docs/Design/AnimationBlend 10.7, 10.11.4절): 재생할 에셋, 미리 보기 점,
// 자리와 방향과 반복, 바탕 클립, 안내 글의 내용. 게임과 같은 단일 재생으로 돈다. 장면과 메시
// 고르기는 AnimationPreviewPanel이 한다.
//
// 사용 예(창):
//   auto preview = SharedPtr<AnimationBlendPreview>::TryMake(allocator, allocator);
//   (void)preview.Value()->Build({.editor = &editor, .edits = &edits, .asset = blend, ...});
//   ...preview.Value()->Viewport()를 Viewport 탭에...
//   (void)preview.Value()->Connect(commands);     // 재생 명령을 넣은 목록
//   ...preview.Value()->PlaybackBar()를 격자 화면 아래에...
//   preview.Value()->SetInput(value);             // 격자 화면에서 점을 옮기면
//   preview.Value()->Update();                    // 프레임마다
//   preview.Value()->Release();                   // edits를 놓기 전
//
// 수명: 명령과 메뉴는 이 객체를 약하게 잡는다. 요소는 탭이 더 쥘 수 있다. UI 스레드 전용이다.
class AnimationBlendPreview final : public AnimationPreviewControl,
                                    public AnimationPreviewTimeline,
                                    public EnableSharedFromThis<AnimationBlendPreview> {
public:
    explicit AnimationBlendPreview(Allocator& allocator) noexcept;
    ~AnimationBlendPreview() noexcept override;

    // viewport와 장면을 짓고 지금 블렌드를 적용한 상태로 붙잡는다. 장면을 만들 수 없어도
    // 성공이다(AnimationPreview::Build). 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists,
    // 화면 부품의 오류.
    Result<void> Build(AnimationBlendPreviewArgs&& args) noexcept;

    // 재생 막대를 짓고 viewport의 Show 메뉴에 Animation을 더한다. commands는
    // MapAnimationPreviewCommands를 한 목록이다. 오류: Build 전 NotReady, 두 번 AlreadyExists,
    // 막대의 오류.
    Result<void> Connect(const SharedPtr<ui::CommandList>& commands) noexcept;

    // 문서를 보고 재생할 에셋, 바탕, 안내 글, 재생 막대를 맞춘다. 놓은 뒤면 무동작이다.
    void Update() noexcept;

    // 재생을 끝내고 World를 부순 뒤 적용한 상태를 놓는다. 여러 번 불러도 된다.
    void Release() noexcept;

    // viewport다. Build 전이나 놓은 뒤면 null이다.
    SharedPtr<ui::Element> Viewport() const noexcept;
    // 눈금 막대, 단추, 빠르기다. Connect 전이면 null이다.
    SharedPtr<ui::Element> PlaybackBar() const noexcept;

    // 장면과 메시 고르기다. Build 전이면 null이다.
    const SharedPtr<AnimationPreviewPanel>& Panel() const noexcept {
        return panel_;
    }

    // --- 미리 보기 점 ---
    // 준 점(축 값)이다. 처음에는 범위의 가운데이고, 축이 없으면 비어 있다.
    const Optional<Vec2d>& Input() const noexcept {
        return input_;
    }

    // 완화한 점이다. 캐릭터가 블렌드를 재생하지 않으면 비어 있다.
    const Optional<Vec2d>& SmoothedInput() const noexcept {
        return seen_.smoothed;
    }

    // 점을 옮긴다. 범위 밖이어도 된다. 유한하지 않은 값은 무시한다.
    void SetInput(Vec2d input) noexcept;

    // --- 상태(창과 시험) ---
    // 재생하는 에셋이다. 아직 없으면 빈 id다.
    AssetId PlayedAsset() const noexcept {
        return put_;
    }

    // 캐릭터에 준 바탕 클립이다. 없으면 빈 id다.
    AssetId BaseClip() const noexcept {
        return base_;
    }

    AnimationBlendPreviewMessage Message() const noexcept {
        return message_;
    }

    AnimationPreviewScrubBar* ScrubBar() const noexcept {
        return scrub_.Get();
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
        return seen_.hasRootMotion;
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

    void ShowPostProcess(bool isShown) noexcept override;

    // --- AnimationPreviewTimeline ---
    bool CanSeek() const noexcept override;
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
    // 마지막 진행이 본 캐릭터의 상태다. 화면은 이것만 본다.
    struct Seen {
        // 비율이다. 블렌드를 넣은 뒤에는 로드하는 동안에도 남는다.
        double position = 0.0;
        // 섞인 길이(초)다. 블렌드를 재생하지 않으면 0이다.
        double length = 0.0;
        Optional<Vec2d> smoothed;
        // 캐릭터가 블렌드의 자세를 보이고 있다.
        bool isShown = false;
        bool isPlayFailed = false;
        bool isBaseFailed = false;
        // 재생하는 판의 것이다. 새 판을 로드하는 동안에는 앞의 값이다.
        bool hasRootMotion = false;
    };

    // AnimationPreview의 Drive다.
    Result<void> Advance(SkeletalMeshComponent& mesh, double seconds) noexcept;
    // 재생할 에셋이나 메시가 바뀌었으면 다시 넣고, 바탕과 후처리를 맞춘다.
    Result<void> Prepare(SkeletalMeshComponent& mesh) noexcept;
    Result<void> Put(SkeletalMeshComponent& mesh, AssetId blend) noexcept;
    void GiveBase(SkeletalMeshComponent& mesh) noexcept;
    // 점, 자리, 방향, 멈춤을 컴포넌트에 준다.
    Result<void> Follow(SkeletalMeshComponent& mesh, const AnimationBlendPlayStep& step) noexcept;
    // 진행한 뒤의 상태를 적는다.
    Result<void> See(SkeletalMeshComponent& mesh, const AnimationBlendPlayStep& step) noexcept;

    AnimationEditState EditState() const noexcept;
    // 축을 처음 읽은 때 점을 범위의 가운데에 둔다.
    void PlaceInput() noexcept;
    // 문서의 바탕을 읽는다.
    void ReadBase() noexcept;
    void ShowMessage() noexcept;

    Allocator& allocator_;
    AnimationBlendPreviewArgs args_{};
    SharedPtr<ui::TextShaper> shaper_;
    // panel_의 World가 이것이 붙잡은 에셋을 재생한다.
    AnimationAppliedEdits applied_;
    SharedPtr<AnimationPreviewPanel> panel_;
    UniquePtr<AnimationPreviewScrubBar> scrub_;
    UniquePtr<AnimationPreviewTransport> transport_;
    SharedPtr<ui::HorizontalStack> bar_;
    AnimationBlendPlayState state_;
    AnimationPreviewSpeed speed_;

    Optional<Vec2d> input_;
    AssetId base_{};
    // 바탕을 읽은 문서의 번호다.
    Optional<uint64> readBase_;

    // 캐릭터에 넣은 것이다. 메시를 바꾸면 컴포넌트가 재생하던 것을 버린다.
    AssetId put_{};
    AssetId putMesh_{};
    Optional<AssetId> givenBase_;
    int64 loops_ = 0;
    Seen seen_{};

    AnimationBlendPreviewMessage message_ = AnimationBlendPreviewMessage::None;
    bool isPostProcessShown_ = true;
};

} // namespace rocks::editor
