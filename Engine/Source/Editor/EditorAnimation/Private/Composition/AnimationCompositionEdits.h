#pragma once

#include "../AnimationClipProblem.h"
#include "../AssetSources.h"
#include "AnimationCompositionItemNumbers.h"
#include "AnimationCompositionParentLink.h"
#include "AnimationCompositionProblem.h"
#include "AnimationCompositionSegmentState.h"
#include "AnimationCompositionShownTimes.h"

#include <Animation/AnimationClip.h>
#include <AnimationTools/AnimationCompositionDraft.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Optional.h>
#include <Core/Time/FrameRate.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationComposition;
class EditorPackageSet;
class NamePool;

} // namespace rocks

namespace rocks::editor {

class EditDocument;

// 초안을 고치는 함수다. 실패하면 에셋은 그대로다.
using AnimationCompositionDraftEdit = Delegate<Result<void>(AnimationCompositionDraft&)>;

// 에셋의 필드를 바로 고치는 함수다. 클립, 줄, 섹션, 이벤트, 커브는 초안으로 고친다.
using AnimationCompositionAssetEdit = Delegate<Result<void>(AnimationComposition&)>;

// 열린 컴포지션 에셋 하나를 읽고 고친다(Docs/Design/AnimationComposition 13.14.3절). 트랙 화면의
// 소스, 명령, 끌어 놓기, Details가 모두 이것으로 고친다. 편집 하나가 실행 취소 한 단계이고, 값이
// 그대로면 기록하지 않는다. 고치지 못하면 에셋은 그대로이고 Warning과 onFailed로 알린다.
//
// 사용 예:
//   AnimationCompositionEdits edits(allocator);
//   edits.Start({.document = document, .packages = &packages, .composition = handle,
//                .onFailed = notify});
//   (void)edits.Edit("Add Section", AnimationCompositionDraftEdit::CreateLambda(
//       [&](AnimationCompositionDraft& draft) noexcept {
//           auto added = draft.AddSection(name, time);
//           return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
//       }));
//
// 값은 떠 온 초안이라 에셋보다 늦을 수 있다. Revision이 바뀐 에셋을 다시 읽는다. 편집은 먼저 다시
// 읽고 고친다. 편집이 부른 알림(문서, onFailed) 안에서 이 객체를 부수지 않는다. 소유 스레드
// 전용이다.
class AnimationCompositionEdits final {
public:
    using FailedHandler = Delegate<void(const Text&)>;

    // 포인터는 Release까지 산다. composition은 packages의 열린 AnimationComposition이다. onFailed는
    // 없어도 된다.
    struct StartArgs {
        EditDocument* document = nullptr;
        EditorPackageSet* packages = nullptr;
        ObjectHandle composition{};
        FailedHandler onFailed{};
    };

    explicit AnimationCompositionEdits(Allocator& allocator) noexcept;
    ~AnimationCompositionEdits() noexcept;

    AnimationCompositionEdits(const AnimationCompositionEdits&) = delete;
    AnimationCompositionEdits& operator=(const AnimationCompositionEdits&) = delete;

    // 에셋을 읽는다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 읽기의 오류(시작하지
    // 않는다).
    Result<void> Start(StartArgs&& args) noexcept;
    // 문서를 놓는다. 값은 마지막 것으로 남고 모든 편집은 실패한다. 끌던 것은 버린다.
    void Release() noexcept;

    // 에셋이 바뀌었으면 다시 읽고 값의 번호를 돌려준다. 값이 바뀔 때마다 커진다. 끄는 동안에는
    // 다시 읽지 않는다. 화면이 프레임마다 부른다.
    uint64 Revision() noexcept;

    // 읽기 전용이거나, 파생 컴포지션이거나, 마지막에 읽지 못했거나, Release 뒤면 거짓이다.
    bool CanEdit() const noexcept;

    // ---- 파생 컴포지션(14.5절) ----
    //
    // 부모가 있으면 초안은 부모와 합친 내용이고 CanEdit이 거짓이다. 바꿀 수 있는 것은 클립뿐이다.

    // 부모가 적혀 있는지다. 부모를 쓸 수 없어도 참이다. 그때는 초안이 비어 있고 Parent 문제가 있다.
    bool IsChild() const noexcept {
        return parent_.IsChild();
    }

    // 쓸 수 있는 부모다. 없으면 null이다.
    ObjectHandle Parent() const noexcept {
        return isParentUsable_ ? parent_.Parent() : ObjectHandle{};
    }

    // 부모 에셋이다. 파일이 없으면 찾던 에셋이다. 독립 컴포지션이면 null이다.
    AssetId ParentAsset() const noexcept {
        return parent_.ParentAsset();
    }

    // 자식의 클립을 바꾸거나 부모에서 뗄 수 있는지다.
    bool CanSubstitute() const noexcept;
    // 그 세그먼트의 클립을 바꿀 수 있는지다. 독립 컴포지션이면 CanEdit과 같다.
    bool CanReplaceClip(uint32 track, uint32 segment) const noexcept;
    // 부모의 그 세그먼트가 쓰는 클립이다. 자식이 아니거나 클립이 없으면 null이다.
    AssetId ParentClip(uint32 track, uint32 segment) const noexcept {
        return parent_.ParentClip(track, segment);
    }

    // 그 세그먼트가 부모와 다른 클립을 쓰는지다.
    bool IsSubstituted(uint32 track, uint32 segment) const noexcept;
    // 부모의 클립 source에 바꾸기가 적혀 있는지다. 쓸 수 없는 것도 센다.
    bool HasSubstitution(AssetId source) const noexcept {
        return parent_.HasSubstitution(source);
    }

    // 부모가 더는 쓰지 않는 바꾸기의 source다. 재생에 영향을 주지 않는다.
    Span<const AssetId> UnusedSubstitutions() const noexcept {
        return parent_.UnusedSources();
    }

    // 부모의 클립 source를 가산 종류가 additiveType인 클립으로 바꿀 수 있는지다.
    bool FitsSubstitution(AssetId source, AdditiveType additiveType) const noexcept;
    // 부모의 클립 source를 쓰는 모든 세그먼트가 target을 쓰게 한다. target이 source면 바꾸기를
    // 지운다. 이미 그러면 기록하지 않는다. 놓을 수 있는 클립인지는 부르는 쪽이 먼저 본다. 오류:
    // CanSubstitute가 거짓 PermissionDenied, 여는 오류와 쓰기의 오류.
    Result<void> Substitute(StringView title, AssetId source, AssetId target) noexcept;
    // 합친 내용을 에셋에 쓰고 부모와 바꾸기를 비운다. 그 뒤로 독립 컴포지션이다. 오류:
    // CanSubstitute가 거짓 PermissionDenied, 합치기와 쓰기의 오류.
    Result<void> Detach(StringView title) noexcept;

    // 끄는 묶음이 열려 있는지다(BeginEdit).
    bool IsEditing() const noexcept {
        return isEditing_;
    }

    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    // ---- 읽기 ----

    // 지금 보일 값이다. 끄는 동안에는 아직 에셋에 없는 값이다. 다음 Revision이나 편집까지 산다.
    // SlotTracks는 비어 있으므로 SegmentCount와 FindSegmentValue로 읽는다.
    const AnimationCompositionDraft& Draft() const noexcept {
        return hasMoved_ ? moved_ : read_;
    }

    // 에셋에 있는 값이다. 끄는 동안에는 끌기 전의 값이다. 이벤트 트랙이 없는 에셋이면 이벤트에 맞춰
    // 만든 트랙이 있다(AnimationEventDraft::EnsureTracks). 다음 편집에 함께 쓴다.
    const AnimationCompositionDraft& Stored() const noexcept {
        return read_;
    }

    // 섹션과 이벤트의 시간을 어느 값으로 보일지다. 마지막 Preview가 정한다. 끌지 않으면 Edited다.
    AnimationCompositionShownTimes ShownTimes() const noexcept {
        return shownTimes_;
    }

    // ShownTimes에 맞는 값이다. 섹션과 이벤트의 시간만 읽는다.
    const AnimationCompositionDraft& TimeDraft() const noexcept {
        return shownTimes_ == AnimationCompositionShownTimes::Stored ? read_ : Draft();
    }

    // 눈금의 frame rate다. 클립들의 것 가운데 가장 크고, 클립이 없으면 30이다.
    FrameRate TimelineRate() const noexcept {
        return rate_;
    }

    // 모든 문제다. 다음 Revision이나 편집까지 산다.
    Span<const AnimationCompositionProblem> Problems() const noexcept {
        return problems_.View();
    }

    // 그 자리의 첫 문제다. 없으면 null이다. 세그먼트에는 그 클립의 문제도 보인다. 번호는 Draft의
    // 자리다. 다음 Revision이나 편집까지 산다.
    const AnimationCompositionDiagnostic* FindTrackIssue(uint32 track) const noexcept;
    const AnimationCompositionDiagnostic* FindSegmentIssue(uint32 track,
                                                           uint32 segment) const noexcept;
    const AnimationCompositionDiagnostic* FindSectionIssue(uint32 section) const noexcept;
    const AnimationCompositionDiagnostic* FindEventIssue(uint32 event) const noexcept;
    const AnimationCompositionDiagnostic* FindCurveIssue(uint32 curve) const noexcept;
    // problem이 그 세그먼트의 것인지다. 클립의 문제면 그 클립을 쓰는 세그먼트 모두의 것이다.
    bool IsProblemOf(const AnimationCompositionProblem& problem, uint32 track,
                     uint32 segment) const noexcept;
    AnimationCompositionSegmentState SegmentState(uint32 track, uint32 segment) const noexcept;

    // 세그먼트가 있는데 가장 긴 줄보다 먼저 끝나는 줄인지다. 문제가 있는 세그먼트가 하나라도 있으면
    // 거짓이다. 그때의 길이는 믿을 수 없다.
    bool IsShortTrack(uint32 track) const noexcept;
    // 어떤 클립의 frame rate가 눈금의 frame rate를 나누지 못하는지다.
    bool HasUnevenFrameRates() const noexcept;

    // 고치는 에셋이다. Start 전이거나 Release 뒤면 null이다.
    AssetId Asset() const noexcept;
    // 새 이름을 만드는 곳이다. Start 전이거나 Release 뒤면 null이다.
    NamePool* Names() const noexcept;
    // 이름의 글이다. None이거나 Release 뒤면 빈 Text다.
    Text NameText(Name name) const noexcept;
    // 클립의 이름이다. 없는 클립이면 빈 Text다.
    Text ClipName(AssetId clip) const noexcept;
    // 세그먼트의 클립 이름이다. 없는 클립이면 빈 Text다.
    Text SegmentName(uint32 track, uint32 segment) const noexcept;
    AssetId SegmentClip(uint32 track, uint32 segment) const noexcept;
    // slot이 든 슬롯 그룹의 이름이다. 스켈레톤에 없는 슬롯이면 빈 Text다.
    Text SlotGroupName(Name slot) const noexcept;

    // 에셋의 나머지 필드를 읽는다. 자식이면 부모와 합친 것이다. 읽지 못했거나 Release 뒤면 거짓이고
    // read를 부르지 않는다. read의 인자는 부르는 동안만 산다.
    bool ReadComposition(const Delegate<void(const AnimationComposition&)>& read) const noexcept;

    // ---- 항목의 번호(13.14.3절) ----

    // Draft의 항목의 번호다. 편집하고 실행 취소해도 같은 항목이면 같다. 없는 자리면
    // AnimationCompositionDraft::NoId다.
    uint32 TrackNumber(uint32 track) const noexcept;
    uint32 SegmentNumber(uint32 track, uint32 segment) const noexcept;
    uint32 SectionNumber(uint32 section) const noexcept;
    uint32 EventNumber(uint32 event) const noexcept;
    uint32 EventTrackNumber(uint32 track) const noexcept;
    uint32 CurveNumber(uint32 curve) const noexcept;
    // 번호의 항목이 지금 Draft의 어디에 있는지다. 없어졌으면 비어 있다.
    Optional<uint32> FindTrack(uint32 number) const noexcept;
    Optional<AnimationCompositionSegmentIndex> FindSegment(uint32 number) const noexcept;
    Optional<uint32> FindSection(uint32 number) const noexcept;
    Optional<uint32> FindEvent(uint32 number) const noexcept;
    Optional<uint32> FindEventTrack(uint32 number) const noexcept;
    Optional<uint32> FindCurve(uint32 number) const noexcept;
    // 번호의 항목이 Stored의 어디에 있는지다. 끄는 동안 Preview에 줄 자리를 찾을 때 쓴다.
    Optional<AnimationCompositionSegmentIndex> FindStoredSegment(uint32 number) const noexcept;
    Optional<uint32> FindStoredSection(uint32 number) const noexcept;
    Optional<uint32> FindStoredEvent(uint32 number) const noexcept;
    Optional<uint32> FindStoredEventTrack(uint32 number) const noexcept;
    Optional<uint32> FindStoredCurve(uint32 number) const noexcept;

    // Edit에 준 함수 안에서 draft에 더한 것의 번호를 미리 안다. 편집이 되면 그 번호가 된다. 인자는
    // draft의 안쪽 번호(TrackId, SegmentId, SectionId, 이벤트와 커브 초안의 것)다.
    //
    // 사용 예(넣은 세그먼트를 고른다):
    //   auto at = draft.InsertSegment(track, time, clip);
    //   added = edits.Numbers().SegmentNumber(draft.SegmentId(track, at.Value()));
    const AnimationCompositionItemNumbers& Numbers() const noexcept {
        return numbers_;
    }

    // ---- 클립 ----

    // 읽은 에셋의 스켈레톤이다. 고르지 않았거나 읽지 못했으면 null이다.
    ObjectHandle Skeleton() const noexcept {
        return skeleton_;
    }

    // clip을 컴포지션에 놓을 수 있어 보이는지다. 목록을 거를 때 쓰며 패키지를 열지 않는다
    // (CouldUseAnimationClip). 가산 종류는 줄마다 다르므로 보지 않는다.
    bool CouldUse(AssetId clip) const noexcept;
    // 클립의 패키지를 열고 그 클립을 돌려준다. 이미 열려 있으면 그대로다. 오류: Release 뒤
    // NotReady, 없는 에셋 NotFound, 여는 오류.
    Result<ObjectHandle> OpenClip(AssetId clip) noexcept;
    // 컴포지션에 놓을 clip의 값을 out에 읽는다. 놓을 수 없으면 그 까닭이고 out은 그대로다. clip은
    // packages의 열린 에셋이어야 한다. 길이와 가산 종류는 보지 않는다.
    AnimationClipProblem ReadClip(ObjectHandle clip, AnimationCompositionDraftClip& out,
                                  AdditiveType& additiveType) const noexcept;
    // clip의 이벤트를 out에 더한다. 시간, 길이, 트랙, 이름, 종류, 즉시만 채운다. 설정은 자기 타입의
    // 등록을 붙잡으므로 뜨지 않는다. 오류: Release 뒤 NotReady, 여는 오류, 클립이 아님, 할당 실패.
    Result<void> ReadClipEvents(AssetId clip, Array<ClipEvent>& out) const noexcept;
    // 줄의 가산 종류를 정하는 세그먼트의 것이다. without을 바꾸는 중이면 그것은 빼고 본다. 정하는
    // 세그먼트가 없으면 비어 있다.
    Optional<AdditiveType> TrackAdditiveType(uint32 track,
                                             const Optional<uint32>& without) const noexcept;

    // ---- 편집 ----

    // 초안을 떠서 edit로 고치고 마무리한 뒤 에셋에 쓴다. title은 실행 취소 목록에 보이는 이름이다.
    // 오류: 묶음이 열려 있음 Busy, 고칠 수 없음 PermissionDenied, edit·마무리·쓰기의 오류.
    Result<void> Edit(StringView title, const AnimationCompositionDraftEdit& edit) noexcept;
    // 초안의 사본에 edit를 해 보고 버린다. 에셋을 고치지 않고 알리지도 않는다. 끄는 동안 놓을 수
    // 있는지 볼 때 쓴다. 오류는 Edit과 같고, 에셋에 쓰는 오류는 알 수 없다.
    Result<void> TryEdit(const AnimationCompositionDraftEdit& edit) noexcept;
    // 에셋의 필드를 edit로 바로 고친다. 값이 바뀌는지는 부르는 쪽이 먼저 본다. 오류: 묶음이 열려
    // 있음 Busy, 고칠 수 없음 PermissionDenied, edit와 쓰기의 오류.
    Result<void> EditAsset(StringView title, const AnimationCompositionAssetEdit& edit) noexcept;

    // 마지막 Revision이 읽은 값에서 끄는 묶음을 연다. 그 뒤에 바뀐 에셋이면 EndEdit이 버린다. 이미
    // 열려 있으면 거짓이다.
    bool BeginEdit() noexcept;
    // 묶음을 열 때의 값에 edit를 한 것을 지금 보일 값으로 삼는다. 앞의 Preview에 더하지 않는다.
    // 에셋에는 EndEdit이 쓴다. 묶이지 않은 edit면 끌기 전의 값이다. 오류: 고칠 수 없음
    // PermissionDenied, edit의 오류. 실패하면 앞의 값과 title과 times가 남는다. 묶음이 열려 있어야
    // 한다.
    //
    // title은 실행 취소 목록에 보이는 이름이고 EndEdit까지 산다. 끄는 것이 무엇인지는 끌면서 정해질
    // 수 있어 마지막 것을 쓴다. times는 그동안 섹션과 이벤트의 시간을 어느 값으로 보일지다.
    Result<void>
    Preview(StringView title, const AnimationCompositionDraftEdit& edit,
            AnimationCompositionShownTimes times = AnimationCompositionShownTimes::Edited) noexcept;
    // 묶음을 닫는다. apply면 보이던 값을 마지막 Preview의 title로 한 단계로 쓴다. 끄는 사이에
    // 에셋이 바뀌었으면 쓰지 않고 알린다. 묶음이 열려 있어야 한다.
    void EndEdit(bool apply) noexcept;

private:
    // 세그먼트의 문제인지 가리는 값이다.
    struct SegmentKey {
        uint32 number = 0;
        // 문제가 적히는 클립의 번호다(IssueClip).
        uint32 clip = 0;
        // 자식이면 부모의 클립이다.
        AssetId source{};
    };

    Result<void> Read() noexcept;
    // 합친 내용이나 독립 컴포지션의 내용을 읽는다.
    Result<void> ReadContent(const AnimationComposition& composition) noexcept;
    // 부모와 합치면서 찾은 문제를 더한다.
    Result<void> AddMergeProblems(Span<const AnimationCompositionDiagnostic> issues) noexcept;
    Result<void> ReadClips(const AnimationComposition& composition,
                           Array<AnimationCompositionDraftClip>& clips) noexcept;
    // draft의 이벤트마다 모든 값의 해시를 out에 쓴다. 구하지 못한 것은 비어 있다. 오류: 할당 실패.
    Result<void> HashEvents(const AnimationCompositionDraft& draft,
                            Array<Optional<ContentHash>>& out) const noexcept;
    // 진단의 자리를 번호로 바꿔 둔다.
    Result<void> ReadProblems(const AnimationComposition& composition) noexcept;
    // 초안이 만들지 않은 트랙의 이벤트를 문제로 둔다. 에셋에 트랙이 없으면 검사는 모든 번호를
    // 받는다.
    Result<void> ReadMissingTracks() noexcept;
    // 다시 읽는다. 읽지 못하면 비우고 Warning을 남긴다. 그때는 다음에 읽을 때까지 고칠 수 없다.
    // 묶음이 열린 동안에는 부르지 않는다.
    void Reload() noexcept;
    void ClearRead() noexcept;
    // 지금 고칠 수 있으면 다시 읽고 out에 초안을 뜬다.
    Result<void> BeginDraft(AnimationCompositionDraft& out) noexcept;
    // 마무리한 draft가 읽은 것을 고치지 않은 값인지다. 오류: 할당 실패.
    Result<bool> IsUnchanged(const AnimationCompositionDraft& draft) const noexcept;
    // draft를 마무리해 에셋에 쓴다.
    Result<void> Write(StringView title, AnimationCompositionDraft& draft) noexcept;
    Result<void> WriteDraft(const AnimationCompositionDraft& draft,
                            Span<const ObjectHandle> clips) noexcept;
    // write를 한 단계로 기록하고 다시 읽는다. 실패는 알린다.
    Result<void> Record(StringView title, const RecordedWrite& write) noexcept;
    Result<void> WriteSubstitution(AssetId source, ObjectHandle target) noexcept;
    Result<void> WriteDetached() noexcept;
    ErrorCode Fail(StringView title, ErrorCode error) noexcept;
    // clip번의 문제를 갖는 클립의 번호다. 두 번 든 클립의 문제는 앞의 것에만 있다.
    uint32 IssueClip(uint32 clip) const noexcept;
    SegmentKey KeyOf(uint32 track, uint32 segment,
                     const AnimationCompositionSegment& value) const noexcept;
    // problem이 그 세그먼트에 보일 문제인지다.
    bool IsSegmentProblem(const AnimationCompositionProblem& problem,
                          const SegmentKey& key) const noexcept;
    Optional<AnimationCompositionSegmentIndex> FindSegmentIn(const AnimationCompositionDraft& draft,
                                                             uint32 number) const noexcept;
    Optional<uint32> FindSectionIn(const AnimationCompositionDraft& draft,
                                   uint32 number) const noexcept;
    Optional<uint32> FindEventIn(const AnimationCompositionDraft& draft,
                                 uint32 number) const noexcept;
    Optional<uint32> FindEventTrackIn(const AnimationCompositionDraft& draft,
                                      uint32 number) const noexcept;
    Optional<uint32> FindCurveIn(const AnimationCompositionDraft& draft,
                                 uint32 number) const noexcept;
    const AnimationCompositionDiagnostic* FindIssue(AnimationTimelineItemKind kind,
                                                    uint32 number) const noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    uint64 revision_ = 0;
    // 색인의 번호다. 에셋 이름이 바뀐 것을 안다.
    uint64 indexRevision_ = 0;
    AssetSources sources_;

    // ---- 읽은 값 ----

    AnimationCompositionDraft read_;
    // 마지막 읽기가 되었는지다.
    bool hasRead_ = false;
    ObjectHandle skeleton_{};
    FrameRate rate_;
    // read_의 클립마다의 값이다. 풀리지 않은 클립이면 비어 있다.
    Array<Optional<AdditiveType>> additiveTypes_;
    Array<double> frameRates_;
    Array<AnimationCompositionProblem> problems_;
    AnimationCompositionItemNumbers numbers_;
    AnimationCompositionParentLink parent_;
    bool isParentUsable_ = false;

    // ---- 열린 묶음 ----

    AnimationCompositionDraft moved_;
    bool isEditing_ = false;
    bool hasMoved_ = false;
    StringView title_{};
    AnimationCompositionShownTimes shownTimes_ = AnimationCompositionShownTimes::Edited;
};

} // namespace rocks::editor
