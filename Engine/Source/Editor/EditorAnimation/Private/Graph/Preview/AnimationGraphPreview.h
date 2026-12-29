#pragma once

#include "../../Preview/AnimationPreview.h"
#include "../../Preview/AnimationPreviewClock.h"
#include "../../Preview/AnimationPreviewControl.h"
#include "../../Preview/AnimationPreviewPanel.h"
#include "../../Preview/AnimationPreviewSpeed.h"
#include "../../Preview/AnimationPreviewTransport.h"
#include "AnimationGraphPreviewMessage.h"
#include "AnimationGraphPreviewTree.h"
#include "AnimationGraphPreviewValues.h"

#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationValueType.h>
#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class NamePool;
class SkeletalMeshComponent;
struct SkinnedMeshShared;

} // namespace rocks

namespace rocks::ui {

class CommandList;
class Element;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphApplying;
class AnimationGraphChecker;
class EditorAssetSession;
class EditorViewportModuleApi;
class GraphSessionModel;
struct AssetEditorArgs;

// 따라 하는 캐릭터와, 그 캐릭터가 이 그래프를 재생하는 경로를 받는다. 가장 바깥의 그래프면 경로가
// 비어 있다.
using AnimationGraphFollowedVisitor = Delegate<void(const SkeletalMeshComponent&, StringView path)>;

// 화면을 지을 재료다. 포인터가 가리키는 것은 Release까지 산다. editor는 Build 동안만 쓴다.
struct AnimationGraphPreviewArgs {
    const AssetEditorArgs* editor = nullptr;
    // viewport에서 바꾼 조명을 저장할 모듈이다. 없어도 된다.
    EditorViewportModuleApi* viewports = nullptr;
    const AnimationDocumentNodeRegistry* nodes = nullptr;
    SharedPtr<GraphSessionModel> model{};
    AssetId asset{};
    ObjectHandle object{};
    // 하지 못한 일을 창 알림으로 보인다. 둘째 글은 비어 있을 수 있다.
    Delegate<void(Text&&, Text&&)> notify{};
    // 따라 하는 캐릭터를 처리기에 준다. 파라미터의 값을 읽을 때 부른다. 닿을 수 없으면 오류다.
    // 없으면 따라 하는 동안 값이 보이지 않는다.
    Delegate<Result<void>(const AnimationGraphFollowedVisitor&)> visitFollowed{};
};

// 그래프 창의 미리 보기다(Docs/Design/AnimationGraph 23.6절): 재생할 에셋, 메시의 후처리로 볼지,
// 진행과 빠르기, 준 파라미터 값, 안내 글의 내용. 장면과 메시 고르기는 AnimationPreviewPanel이 한다.
//
// 사용 예(창):
//   auto preview = SharedPtr<AnimationGraphPreview>::TryMake(allocator, allocator);
//   (void)preview.Value()->Build({.editor = &editor, .model = model, ...});
//   ...preview.Value()->Element()를 Viewport 탭에...
//   (void)preview.Value()->Start(applying, checker);   // applying.Start 뒤
//   (void)preview.Value()->Connect(commands);          // 재생 명령을 넣은 목록
//   preview.Value()->Update();                         // 프레임마다, applying.Update 뒤
//   preview.Value()->Release();                        // applying.Stop 전
//
// 수명: 명령과 메뉴는 이 객체를 약하게 잡는다. 요소는 탭이 더 쥘 수 있다. UI 스레드 전용이다.
class AnimationGraphPreview final : public AnimationPreviewControl,
                                    public EnableSharedFromThis<AnimationGraphPreview> {
public:
    explicit AnimationGraphPreview(Allocator& allocator) noexcept;
    ~AnimationGraphPreview() noexcept override;

    // viewport와 장면을 짓는다. 장면을 만들 수 없어도 성공이다(AnimationPreview::Build). 오류:
    // 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 화면 부품의 오류.
    Result<void> Build(AnimationGraphPreviewArgs&& args) noexcept;

    // 재생할 에셋을 정하는 것을 받는다. checker는 Release까지 산다. 그 전에는 기준 자세만 보인다.
    // 오류: Build 전 NotReady, applying이 null InvalidArgument.
    Result<void> Start(const SharedPtr<AnimationGraphApplying>& applying,
                       const AnimationGraphChecker& checker) noexcept;

    // viewport 아래에 재생 줄을 놓고 Show 메뉴에 Animation을 더한다. commands는
    // MapAnimationPreviewCommands를 한 목록이다. 오류: Build 전 NotReady, 재생 줄의 오류.
    Result<void> Connect(const SharedPtr<ui::CommandList>& commands) noexcept;

    // 문서와 적용한 상태를 보고 메시, 안내 글, 재생 줄을 맞춘다.
    void Update() noexcept;

    // 마지막 Update 뒤에 보일 것이 바뀌었는지다.
    bool NeedsUpdate() const noexcept;

    // 재생을 끝내고 World를 부순다. 여러 번 불러도 된다.
    void Release() noexcept;

    // viewport와 재생 줄이다.
    SharedPtr<ui::Element> Element() const noexcept;

    // 장면과 메시 고르기다. Build 전이면 null이다.
    const SharedPtr<AnimationPreviewPanel>& Panel() const noexcept {
        return panel_;
    }

    // 사용자가 준 파라미터 값이다. 고친 뒤 RequestRedraw를 부른다.
    AnimationGraphPreviewValues& Values() noexcept {
        return values_;
    }

    // 파라미터 값을 주거나 거둔다. 멈춘 캐릭터에도 다음 프레임에 보인다. 에셋을 바꾸지 않는다. 주지
    // 못하면 알린다.
    void GiveValue(uint32 scope, Name name, AnimationValueType type,
                   const AnimationGraphValue& value) noexcept;
    void ResetValue(uint32 scope, Name name, AnimationValueType type) noexcept;
    // Name 파라미터에 글로 값을 준다. 빈 글과 "None"은 빈 이름이다.
    void GiveNameValue(uint32 scope, Name name, StringView text) noexcept;

    // 이 그래프와 부르는 그래프의 파라미터다.
    const AnimationGraphPreviewTree& Tree() const noexcept {
        return tree_;
    }

    // 다른 캐릭터를 따라 할지다(Docs/Design/AnimationGraph 26.6절). 따라 하는 동안 이 창의 재생은
    // 멈추고 조작이 꺼진다. 그만두면 멈춘 데서 이어진다. Build 전이나 장면이 없으면 무동작이다.
    void SetFollowing(bool isFollowing) noexcept;
    bool IsFollowing() const noexcept;
    // 따라 하는 캐릭터의 지금 모습을 다음 프레임에 보인다. 프레임마다 부른다.
    void Follow(const SkeletalMeshComponent& from) noexcept;

    // path의 그래프가 쓰는 값이다. 부르는 노드의 핀이 정하는 값이면 마지막으로 받은 것이다. 따라
    // 하는 동안에는 그 캐릭터의 것이다. 재생하지 않거나 그런 파라미터가 없으면 비어 있다. 값 안의
    // 이름은 채우지 않는다. 이름은 PlayedNameText로 읽는다.
    Optional<AnimationGraphValue> PlayedValue(Name path, Name name,
                                              AnimationValueType type) const noexcept;
    // 위의 Name 값을 out에 쓴다. 이름의 pool이 캐릭터마다 다를 수 있어 글로 준다. 값이 없으면
    // out을 비운다. 오류: 할당 실패.
    Result<void> PlayedNameText(Name path, Name name, String& out) const noexcept;

    // 캐릭터가 진행하거나 따라 할 때마다 커진다. PlayedValue를 다시 읽을 때를 안다.
    uint64 AdvanceCount() const noexcept {
        return advances_;
    }

    // 상태 기계에 전이를 부탁할 수 있는지다. 그래프가 재생 중이어야 한다. 멈춘 것은 괜찮다.
    bool CanRequestTransition() const noexcept;
    // name의 전이를 부탁한다. 후처리로 재생하면 후처리 그래프에 간다. 부탁할 수 없으면 알린다.
    void RequestTransition(StringView name, double milliseconds) noexcept;

    // Realtime이 꺼져 있어도 다음 프레임을 그린다.
    void RequestRedraw() noexcept;

    // 다른 창이 이 캐릭터를 보는 동안 프레임마다 부른다(AnimationPreview::KeepPlaying).
    void KeepPlaying() noexcept;

    // 그래프를 메시의 후처리로 재생하는지다.
    bool IsPostProcess() const noexcept {
        return isPostProcess_;
    }

    // 재생하는 에셋이다. 아직 없으면 빈 id다.
    AssetId PlayedAsset() const noexcept {
        return put_;
    }

    AnimationGraphPreviewMessage Message() const noexcept {
        return message_;
    }

    AnimationPreviewTransport* Transport() const noexcept {
        return transport_.Get();
    }

    // --- AnimationPreviewControl ---
    AnimationPreview* Preview() const noexcept override {
        return panel_ ? panel_->Preview() : nullptr;
    }

    bool CanPlay() const noexcept override;
    Text WhyStill() const noexcept override;
    bool IsPlaying() const noexcept override {
        return clock_.IsPlaying();
    }

    void SetPlaying(bool isPlaying) noexcept override;
    void StepForward() noexcept override;
    bool CanRestart() const noexcept override;
    void Restart() noexcept override;

    const AnimationPreviewSpeed& Speed() const noexcept override {
        return speed_;
    }

    void ChooseSpeed(AnimationPreviewSpeedChoice choice) noexcept override;
    Result<void> SetCustomSpeed(double speed) noexcept override;

    bool CanTogglePostProcess() const noexcept override;
    bool IsPostProcessShown() const noexcept override {
        return isPostProcess_ || isPostProcessShown_;
    }

    void ShowPostProcess(bool isShown) noexcept override;

private:
    // 값을 읽을 캐릭터와, 그 안에서 path의 name을 부르는 이름을 받는다.
    using PlayedVisitor = Delegate<void(const SkeletalMeshComponent&, NamePool&, Name full)>;

    // 마지막 진행이 본 캐릭터의 상태다.
    struct Played {
        bool isMeshPending = false;
        bool isMeshLoaded = false;
        bool isPlaying = false;
        bool isPlayFailed = false;
        bool hasWrongInputs = false;

        bool operator==(const Played&) const noexcept = default;
    };

    // AnimationPreview의 Drive다.
    Result<void> Advance(SkeletalMeshComponent& mesh, double seconds) noexcept;
    // 메시가 바뀌었으면 후처리로 볼지 다시 정하고, 재생할 에셋과 값을 넣는다.
    Result<void> Play(SkeletalMeshComponent& mesh, const SkinnedMeshShared& shared) noexcept;
    Result<void> Put(SkeletalMeshComponent& mesh, AssetId graph) noexcept;
    void GiveValues(SkeletalMeshComponent& mesh) noexcept;
    // 진행한 뒤의 상태를 적고, 달라졌으면 다음 Update를 부탁한다.
    void See(const SkeletalMeshComponent& mesh) noexcept;
    // 지금 재생할 에셋이다. 쓸 만한 그래프가 아직 없으면 빈 id다.
    AssetId ChooseAsset() noexcept;

    // 문서나 부르는 그래프가 바뀌었으면 파라미터를 읽고, 검사가 통과한 이름을 값의 주인에게 알린다.
    void ReadTree() noexcept;
    bool NeedsTree() const noexcept;
    void ShowMessage() noexcept;
    // 재생하는 캐릭터나 따라 하는 캐릭터를 visitor에 준다. 읽을 수 없으면 부르지 않는다.
    void VisitPlayed(Name path, Name name, const PlayedVisitor& visitor) const noexcept;
    void Notify(Text&& text, ErrorCode error) noexcept;

    Allocator& allocator_;
    AnimationGraphPreviewArgs args_{};
    EditorAssetSession* assets_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    const AnimationGraphChecker* checker_ = nullptr;
    SharedPtr<AnimationGraphApplying> applying_;
    SharedPtr<AnimationPreviewPanel> panel_;
    UniquePtr<AnimationPreviewTransport> transport_;
    SharedPtr<ui::VerticalStack> stack_;
    AnimationPreviewClock clock_;
    AnimationPreviewSpeed speed_;
    AnimationGraphPreviewValues values_;
    AnimationGraphPreviewTree tree_;

    // 값의 주인에게 알린 검사의 번호다.
    uint64 seenCheck_ = 0;
    uint64 advances_ = 0;

    // 캐릭터에 넣은 그래프와 값이다. sentValues_가 비었으면 다시 준다.
    AssetId put_{};
    Optional<uint64> sentValues_;
    // 후처리로 볼지 정한 메시의 세대다(0이면 아직 없다).
    uint64 judgedMesh_ = 0;
    Played played_{};
    // 같은 오류를 프레임마다 남기지 않으려고 마지막 것을 둔다.
    ErrorCode followError_ = ErrorCode::None;

    // 화면에 보이는 것이다.
    AnimationGraphPreviewMessage message_ = AnimationGraphPreviewMessage::None;

    bool isPostProcess_ = false;
    bool isPostProcessShown_ = true;
    // 쓸 만한 그래프가 한 번 생겼다. 그 뒤에는 오류가 생겨도 재생을 거두지 않는다.
    bool isReady_ = false;
    bool isStale_ = false;
};

} // namespace rocks::editor
