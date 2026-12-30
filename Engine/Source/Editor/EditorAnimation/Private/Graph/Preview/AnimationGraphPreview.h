#pragma once

#include "../../Preview/AnimationPreview.h"
#include "../../Preview/AnimationPreviewClock.h"
#include "../../Preview/AnimationPreviewControl.h"
#include "../../Preview/AnimationPreviewPanel.h"
#include "../../Preview/AnimationPreviewSpeed.h"
#include "../../Preview/AnimationPreviewTransport.h"
#include "AnimationGraphLayerPlace.h"
#include "AnimationGraphPreviewCurves.h"
#include "AnimationGraphPreviewLayers.h"
#include "AnimationGraphPreviewMessage.h"
#include "AnimationGraphPreviewOuter.h"
#include "AnimationGraphPreviewPart.h"
#include "AnimationGraphPreviewTree.h"
#include "AnimationGraphPreviewValues.h"

#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationValueType.h>
#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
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
class AnimationSkeletonPreferences;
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
    // 스켈레톤 보기의 사용자 설정이다. 없으면 처음 값만 보이고 고칠 수 없다.
    AnimationSkeletonPreferences* skeletons = nullptr;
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

    // --- 바깥 그래프(27.5절) ---

    // 이 그래프를 어느 그래프의 어느 Layer에 끼워 볼지다.
    const AnimationGraphPreviewOuter& Outer() const noexcept {
        return outer_;
    }

    // 고른 것을 에셋에 적는다. 실행 취소 한 단계다. null이면 이 그래프만 재생한다. 하지 못하면
    // 알린다.
    void ChooseOuterGraph(AssetId graph) noexcept;
    void ChooseOuterLayer(Name layer) noexcept;

    // 지금 캐릭터가 바깥 그래프를 재생하는지다.
    bool UsesOuter() const noexcept {
        return !outerLayer_.IsNone();
    }

    // UsesOuter면 이 그래프가 든 Layer의 경로다("Upper/Aim"). 아니면 비어 있다. 다음 진행까지
    // 유효하다.
    StringView OuterPath() const noexcept {
        return outerPath_.View();
    }

    // Preview Parameters에 보일 바깥 그래프다. 재생하지 않거나 다른 캐릭터를 따라 하면 null이다.
    const AnimationGraphPreviewOuter::Content* ShownOuter() const noexcept;

    // 문서의 이름이나 경로의 글이다. None이거나 놓은 뒤면 빈 글이다.
    Text NameText(Name name) const noexcept;
    // 에셋의 이름을 out에 쓴다. 오류: 놓은 뒤 NotReady, ReadAssetName의 오류.
    Result<void> ReadName(AssetId asset, String& out) const noexcept;

    // --- 파라미터와 레이어. part의 그래프가 없으면 무동작이거나 빈 값이다 ---

    // 사용자가 준 파라미터 값이다. 고친 뒤 RequestRedraw를 부른다.
    AnimationGraphPreviewValues& Values() noexcept {
        return values_;
    }

    // 파라미터 값을 주거나 거둔다. 멈춘 캐릭터에도 다음 프레임에 보인다. 에셋을 바꾸지 않는다. 주지
    // 못하면 알린다.
    void GiveValue(uint32 scope, Name name, AnimationValueType type,
                   const AnimationGraphValue& value,
                   AnimationGraphPreviewPart part = AnimationGraphPreviewPart::Own) noexcept;
    void ResetValue(uint32 scope, Name name, AnimationValueType type,
                    AnimationGraphPreviewPart part = AnimationGraphPreviewPart::Own) noexcept;
    // Name 파라미터에 글로 값을 준다. 빈 글과 "None"은 빈 이름이다.
    void GiveNameValue(uint32 scope, Name name, StringView text,
                       AnimationGraphPreviewPart part = AnimationGraphPreviewPart::Own) noexcept;

    // Layer 노드에 고른 그래프다. 고르지 않았으면 null이고 기본 그래프가 돈다. place는 FindTree의
    // 묶음에 있다.
    AssetId
    ChosenLayer(const AnimationGraphLayerPlace& place,
                AnimationGraphPreviewPart part = AnimationGraphPreviewPart::Own) const noexcept;
    // 다음 갱신부터 다른 그래프를 재생한다. null이나 기본 그래프면 되돌린다. 에셋을 바꾸지 않는다.
    // 하지 못하면 알린다. 없는 노드와, 이 그래프가 든 Layer를 둘러싼 노드면 무동작이다.
    void ChooseLayer(const AnimationGraphLayerPlace& place, AssetId graph,
                     AnimationGraphPreviewPart part = AnimationGraphPreviewPart::Own) noexcept;
    // 스켈레톤이 같고 노드를 둘러싼 그래프를 부르지 않는지다.
    bool
    CanUseLayer(const AnimationGraphLayerPlace& place, AssetId graph,
                AnimationGraphPreviewPart part = AnimationGraphPreviewPart::Own) const noexcept;
    // path의 Layer 노드에서 지금 도는 그래프다. 따라 하는 동안에는 그 캐릭터의 것이다. 돌지 않으면
    // null이다.
    AssetId
    PlayedLayer(Name path,
                AnimationGraphPreviewPart part = AnimationGraphPreviewPart::Own) const noexcept;
    // 고른 그래프가 돌지 않는 까닭이다. 없으면 빈 글이다.
    Text LayerIssue(const AnimationGraphLayerPlace& place,
                    AnimationGraphPreviewPart part = AnimationGraphPreviewPart::Own) const noexcept;
    // 이 그래프에서 LayerIssue의 결과가 바뀔 때마다 커진다.
    uint64 LayerIssueRevision() const noexcept {
        return layers_.IssueRevision();
    }

    // 이 그래프와 부르는 그래프의 파라미터다.
    const AnimationGraphPreviewTree& Tree() const noexcept {
        return tree_;
    }

    // part의 파라미터와 준 값이다. 바깥 그래프를 고른 적이 없으면 null이다.
    const AnimationGraphPreviewTree* FindTree(AnimationGraphPreviewPart part) const noexcept;
    const AnimationGraphPreviewValues* FindValues(AnimationGraphPreviewPart part) const noexcept;

    // 다른 캐릭터를 따라 할지다(Docs/Design/AnimationGraph 26.6절). 따라 하는 동안 이 창의 재생은
    // 멈추고 조작이 꺼진다. 그만두면 멈춘 데서 이어진다. Build 전이나 장면이 없으면 무동작이다.
    void SetFollowing(bool isFollowing) noexcept;
    bool IsFollowing() const noexcept;
    // 따라 하는 캐릭터의 지금 모습을 다음 프레임에 보인다. 프레임마다 부른다.
    void Follow(const SkeletalMeshComponent& from) noexcept;

    // path의 그래프가 쓰는 값이다. 부르는 노드의 핀이 정하는 값이면 마지막으로 받은 것이다. 따라
    // 하는 동안에는 그 캐릭터의 것이다. 재생하지 않거나 그런 파라미터가 없으면 비어 있다. 값 안의
    // 이름은 채우지 않는다. 이름은 PlayedNameText로 읽는다.
    Optional<AnimationGraphValue>
    PlayedValue(Name path, Name name, AnimationValueType type,
                AnimationGraphPreviewPart part = AnimationGraphPreviewPart::Own) const noexcept;
    // 위의 Name 값을 out에 쓴다. 이름의 pool이 캐릭터마다 다를 수 있어 글로 준다. 값이 없으면
    // out을 비운다. 오류: 할당 실패.
    Result<void>
    PlayedNameText(Name path, Name name, String& out,
                   AnimationGraphPreviewPart part = AnimationGraphPreviewPart::Own) const noexcept;

    // 캐릭터가 진행하거나 따라 할 때마다 커진다. PlayedValue를 다시 읽을 때를 안다.
    uint64 AdvanceCount() const noexcept {
        return advances_;
    }

    // --- 커브(27.6절) ---

    // 이 창의 캐릭터에 덮은 값이다. 에셋을 바꾸지 않는다. 메시를 바꿔도 남는다.
    const AnimationGraphPreviewCurves& Curves() const noexcept {
        return curves_;
    }

    // 커브의 값을 덮거나 푼다. 멈춘 캐릭터에도 다음 프레임에 보인다. 이름은 문서의 pool 것이다.
    // 덮지 못하면 Error로 남긴다. 다른 캐릭터를 따라 하는 동안에는 그만둔 뒤에 보인다.
    void OverrideCurve(Name curve, float value) noexcept;
    void ReleaseCurve(Name curve) noexcept;
    void ReleaseCurves() noexcept;

    // 화면에 보이는 캐릭터와 그 이름의 pool을 받는다.
    using CharacterVisitor = Delegate<void(const SkeletalMeshComponent&, NamePool&)>;
    // 재생하는 캐릭터나 따라 하는 캐릭터를 visitor에 준다. 메시를 읽지 않았거나 닿을 수 없으면
    // 부르지 않는다.
    void VisitCharacter(const CharacterVisitor& visitor) const noexcept;

    // 상태 기계에 전이를 부탁할 수 있는지다. 그래프가 재생 중이어야 한다. 멈춘 것은 괜찮다.
    bool CanRequestTransition() const noexcept;
    // name의 전이를 부탁한다. 후처리로 재생하면 후처리 그래프에, 아니면 주 그래프와 그것이 부르는
    // 그래프에 간다. 부탁할 수 없으면 알린다.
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
        // 이 그래프가 돈다.
        bool isPlaying = false;
        // 넣은 그래프가 돈다. 바깥 그래프를 재생하면 이 그래프가 아직 들어가지 않았어도 참이다.
        bool isRunning = false;
        bool isPlayFailed = false;
        bool hasWrongInputs = false;

        bool operator==(const Played&) const noexcept = default;
    };

    // 캐릭터에 준 값의 판이다.
    struct SentValues {
        uint64 own = 0;
        uint64 outer = 0;
        // 이 그래프의 값도 주었다.
        bool hasOwn = true;

        bool operator==(const SentValues&) const noexcept = default;
    };

    // AnimationPreview의 Drive다.
    Result<void> Advance(SkeletalMeshComponent& mesh, double seconds) noexcept;
    // 메시가 바뀌었으면 후처리로 볼지 다시 정하고, 재생할 에셋과 값을 넣는다.
    Result<void> Play(SkeletalMeshComponent& mesh, const SkinnedMeshShared& shared) noexcept;
    // 캐릭터의 그래프들 가운데 이 그래프의 자리를 바꾼다. layer가 None이 아니면 바깥 그래프의
    // Layer다. 같은 자리면 할 일이 없다.
    Result<void> MoveTo(SkeletalMeshComponent& mesh, bool isPostProcess, Name layer) noexcept;
    Result<void> Put(SkeletalMeshComponent& mesh, AssetId graph) noexcept;
    // 도는 판을 보고 고른 레이어와 값을 준다. 레이어가 먼저다.
    void GiveLayers(SkeletalMeshComponent& mesh) noexcept;
    // 이 그래프를 바깥 그래프의 Layer에 끼운다.
    void InsertOwn(AnimationGraphPreviewOuter::Content& outer) noexcept;
    void GiveValues(SkeletalMeshComponent& mesh) noexcept;
    void GiveCurves(SkeletalMeshComponent& mesh, const SkinnedMeshShared& shared) noexcept;
    // 이 그래프의 값을 줄 때인지다. 바깥 그래프가 받지 않은 동안에는 그 자리에서 다른 그래프가
    // 돈다.
    bool GivesOwnValues(const SkeletalMeshComponent& mesh) const noexcept;
    // 진행한 뒤의 상태를 적고, 달라졌으면 다음 Update를 부탁한다.
    void See(const SkeletalMeshComponent& mesh) noexcept;
    void SeeLayers(const SkeletalMeshComponent& mesh) noexcept;
    // 레이어를 바꾸지 못했다. 알림은 진행하는 동안 띄우지 않으므로 다음 Update가 띄운다.
    void NoteLayerError(ErrorCode error) noexcept;
    // 레이어를 바꾸지 못한 까닭을 알린다.
    void ReportLayers() noexcept;

    // 캐릭터의 모든 경로에서 이 그래프의 앞에 붙는 것이다. names는 캐릭터의 pool이다. 오류:
    // NamePool의 오류.
    Result<Name> PlaceIn(NamePool& names) const noexcept;
    // 이 그래프의 자리에 로드한 판이다. 거기에 다른 그래프가 있거나 아무것도 없으면 비어 있다.
    Optional<ContentHash> PlayedProgram(const SkeletalMeshComponent& mesh) const noexcept;
    // 재생하는 바깥 그래프의 것이다. 재생하지 않으면 null이다.
    AnimationGraphPreviewOuter::Content* PlayedOuter() const noexcept;
    // 끼운 이 그래프를 바깥 그래프가 받지 않은 까닭이다. 없으면 null이다.
    const AnimationGraphLayerIssue* OuterIssue() const noexcept;
    AnimationGraphPreviewValues* PartValues(AnimationGraphPreviewPart part) noexcept;
    AnimationGraphPreviewLayers* PartLayers(AnimationGraphPreviewPart part) noexcept;
    const AnimationGraphPreviewLayers* PartLayers(AnimationGraphPreviewPart part) const noexcept;
    // 지금 재생할 에셋이다. 쓸 만한 그래프가 아직 없으면 빈 id다.
    AssetId ChooseAsset() noexcept;

    // 문서나 부르는 그래프가 바뀌었으면 파라미터를 읽고, 검사가 통과한 이름을 값의 주인에게 알린다.
    void ReadTree() noexcept;
    bool NeedsTree() const noexcept;
    // 에셋에 적힌 바깥 그래프를 다시 읽는다.
    void ReadOuter() noexcept;
    void ReportOuterChange(const Result<void>& chosen) noexcept;
    void ShowMessage() noexcept;
    // 재생하는 캐릭터나 따라 하는 캐릭터를 visitor에 준다. 읽을 수 없으면 부르지 않는다.
    void VisitPlayed(Name path, Name name, AnimationGraphPreviewPart part,
                     const PlayedVisitor& visitor) const noexcept;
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
    // values_를 쓴다.
    AnimationGraphPreviewLayers layers_;
    AnimationGraphPreviewTree tree_;
    AnimationGraphPreviewOuter outer_;
    AnimationGraphPreviewCurves curves_;

    // 값의 주인에게 알린 검사의 번호다.
    uint64 seenCheck_ = 0;
    uint64 advances_ = 0;

    // 캐릭터에 넣은 그래프와 값이다. sentValues_가 비었으면 다시 준다.
    AssetId put_{};
    // 앞에 넣은 것을 새것으로 바꿔야 한다. 새것이 없어도 앞의 것을 뺀다.
    bool mustPut_ = false;
    Optional<SentValues> sentValues_;
    // 캐릭터에 덮은 커브의 판과 그때의 메시 세대다. 덮은 적이 없으면 0이다.
    uint64 sentCurves_ = 0;
    uint64 curvesMesh_ = 0;
    // 이 그래프가 든 바깥 그래프의 Layer다. 문서의 pool 것이다. 바깥 그래프를 재생하지 않으면
    // None이다.
    Name outerLayer_{};
    String outerPath_;
    // 끼운 이 그래프의 판이다. 미리 보기 사본에 다 간 것만 적는다.
    Optional<ContentHash> insertedProgram_;
    // 마지막으로 본 바깥 레이어의 까닭 번호다.
    uint64 seenOuterIssues_ = 0;
    // 후처리로 볼지 정한 메시의 세대다(0이면 아직 없다).
    uint64 judgedMesh_ = 0;
    Played played_{};
    // 같은 오류를 프레임마다 남기지 않으려고 마지막 것을 둔다.
    ErrorCode followError_ = ErrorCode::None;
    // 다음 Update가 알릴 오류다.
    ErrorCode layerError_ = ErrorCode::None;

    // 화면에 보이는 것이다.
    AnimationGraphPreviewMessage message_ = AnimationGraphPreviewMessage::None;

    bool isPostProcess_ = false;
    bool isPostProcessShown_ = true;
    // 쓸 만한 그래프가 한 번 생겼다. 그 뒤에는 오류가 생겨도 재생을 거두지 않는다.
    bool isReady_ = false;
    bool isStale_ = false;
};

} // namespace rocks::editor
