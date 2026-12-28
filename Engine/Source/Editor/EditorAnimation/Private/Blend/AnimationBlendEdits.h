#pragma once

#include "../AnimationClipProblem.h"
#include "../AssetSources.h"
#include "AnimationBlendClipFrames.h"
#include "AnimationBlendGridSource.h"

#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <AnimationTools/AnimationBlendDraft.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationBlend;
class EditorPackageSet;
class String;

} // namespace rocks

namespace rocks::editor {

class EditDocument;

// 초안을 고치는 함수다. 실패하면 에셋은 그대로다.
using AnimationBlendDraftEdit = Delegate<Result<void>(AnimationBlendDraft&)>;

// 에셋의 필드를 바로 고치는 함수다. 축, 표본, 클립은 초안으로 고친다.
using AnimationBlendAssetEdit = Delegate<Result<void>(AnimationBlend&)>;

// 열린 블렌드 에셋 하나를 읽고 고친다(Docs/Design/AnimationBlend 10.6.1절). 격자 화면의 소스이고,
// 메뉴와 끌어 놓기와 Details도 이것으로 고친다. 편집 하나가 실행 취소 한 단계이고, 값이 그대로면
// 기록하지 않는다. 고치지 못하면 에셋은 그대로이고 Warning과 onFailed로 알린다.
//
// 사용 예:
//   AnimationBlendEdits edits(allocator);
//   edits.Start({.document = document, .packages = &packages, .blend = blend, .onFailed = notify});
//   grid.Initialize(shaper, edits, options);
//   (void)edits.RemoveSample("Delete Sample", grid.View()->Selected());
//
// 값은 떠 온 초안이라 에셋보다 늦을 수 있다. Revision이 바뀐 에셋을 다시 읽는다. 편집은 먼저 다시
// 읽고 고친다. 편집이 부른 알림(문서, onFailed) 안에서 이 객체를 부수지 않는다. 소유 스레드
// 전용이다.
class AnimationBlendEdits final : public AnimationBlendGridSource {
public:
    using FailedHandler = Delegate<void(const Text&)>;

    // 포인터는 Release까지 산다. blend는 packages의 열린 AnimationBlend다. onFailed는 없어도 된다.
    struct StartArgs {
        EditDocument* document = nullptr;
        EditorPackageSet* packages = nullptr;
        ObjectHandle blend{};
        FailedHandler onFailed{};
    };

    explicit AnimationBlendEdits(Allocator& allocator) noexcept;
    ~AnimationBlendEdits() noexcept;

    AnimationBlendEdits(const AnimationBlendEdits&) = delete;
    AnimationBlendEdits& operator=(const AnimationBlendEdits&) = delete;

    // 에셋을 읽는다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 읽기의 오류(시작하지
    // 않는다).
    Result<void> Start(StartArgs&& args) noexcept;
    // 문서를 놓는다. 값은 마지막 것으로 남고 모든 편집은 실패한다. 옮기던 자리는 버린다.
    void Release() noexcept;

    bool CanEdit() const noexcept;

    // 끄는 묶음이 열려 있는지다(BeginEdit). 그동안 읽는 값은 아직 에셋에 없다.
    bool IsEditing() const noexcept {
        return isEditing_;
    }

    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    // ---- 읽기 ----

    // 모든 문제다. 다음 Revision이나 편집까지 산다.
    Span<const AnimationBlendDiagnostic> Issues() const noexcept {
        return issues_.View();
    }

    // 문제가 가리키는 표본이다. 클립의 문제면 그 클립을 쓰는 첫 표본이다. 표본의 문제가 아니면 비어
    // 있다.
    Optional<uint32> IssueSample(const AnimationBlendDiagnostic& issue) const noexcept;

    // 클립의 패키지를 열고 그 클립을 돌려준다. 이미 열려 있으면 그대로다. 오류: Release 뒤
    // NotReady, 없는 에셋 NotFound, 여는 오류.
    Result<ObjectHandle> OpenClip(AssetId clip) noexcept;

    // 블렌드에 놓을 clip의 값을 out에 읽는다. 놓을 수 없으면 그 까닭이고 out은 그대로다. clip은
    // packages의 열린 에셋이어야 한다.
    AnimationClipProblem ReadClip(ObjectHandle clip, AnimationBlendDraftClip& out) const noexcept;

    // clip을 sample의 클립으로 고를 수 있어 보이는지다. 목록을 거를 때 쓰는 것이라 패키지를 열지
    // 않는다. 열려 있는 클립은 그 값을, 닫힌 클립은 색인을 본다. 색인만으로 알 수 없으면(가산 종류
    // 태그가 없는 옛 클립) 참이다. 고를 때는 ReplaceClip이 다시 본다. sample이 비어 있으면 새
    // 표본이다.
    bool CouldUse(AssetId clip, const Optional<uint32>& sample) const noexcept;

    // sample을 뺀(비어 있으면 모든) 표본들의 가산 종류다. 정하는 표본이 없으면 비어 있다.
    Optional<AdditiveType> FindAdditiveType(const Optional<uint32>& sample) const noexcept;

    // 표본의 순서로 처음 나오는 가산 기준 클립이다. 없으면 빈 id다.
    AssetId FindBaseClip() const noexcept;

    // 표본의 클립의 프레임이다. 없는 표본이나 길이를 모르는 클립이면 비어 있다.
    Optional<AnimationBlendClipFrames> SampleFrames(uint32 sample) const noexcept;

    // 에셋의 나머지 필드를 읽는다. 읽지 못했거나 Release 뒤면 거짓이고 read를 부르지 않는다. read의
    // 인자는 부르는 동안만 산다.
    bool ReadBlend(const Delegate<void(const AnimationBlend&)>& read) const noexcept;

    // 스켈레톤의 블렌드 프로필 이름을 차례대로 out에 쓴다. 앞 내용은 버린다. 스켈레톤이 없으면 비어
    // 있다.
    Result<void> ReadProfileNames(Array<Name>& out) const noexcept;

    // 이름의 글이다. None이거나 Release 뒤면 빈 Text다.
    Text NameText(Name name) const noexcept;

    // ---- 편집 ----

    // 초안을 떠서 edit로 고치고 마무리한 뒤 에셋에 쓴다. title은 실행 취소 목록에 보이는 이름이다.
    // 오류: 묶음이 열려 있음 Busy, 고칠 수 없음 PermissionDenied, edit·마무리·쓰기의 오류.
    //
    // 사용 예:
    //   (void)edits.Edit("Set Axis", AnimationBlendDraftEdit::CreateLambda(
    //       [&](AnimationBlendDraft& draft) noexcept { return draft.SetAxis(0, axis); }));
    Result<void> Edit(StringView title, const AnimationBlendDraftEdit& edit) noexcept;
    // 초안의 사본에 edit를 해 보고 버린다. 에셋을 고치지 않고 알리지도 않는다. 끄는 동안 놓을 수
    // 있는지 볼 때 쓴다. 오류는 Edit과 같고, 에셋에 쓰는 오류는 알 수 없다.
    Result<void> TryEdit(const AnimationBlendDraftEdit& edit) noexcept;
    // 에셋의 필드를 edit로 바로 고친다. 값이 바뀌는지는 부르는 쪽이 먼저 본다. 오류: 묶음이 열려
    // 있음 Busy, 고칠 수 없음 PermissionDenied, edit와 쓰기의 오류.
    Result<void> EditAsset(StringView title, const AnimationBlendAssetEdit& edit) noexcept;
    Result<void> RemoveSample(StringView title, uint32 sample) noexcept;
    // 표본의 클립을 바꾼다. 클립이 닫혀 있으면 연다. 오류: 클립을 열지 못함, 놓을 수 없는 클립
    // InvalidArgument, Edit의 오류(가산 종류가 다름 TypeMismatch).
    Result<void> ReplaceClip(uint32 sample, AssetId clip) noexcept;

    // 표본을 클립보드에 둘 글로 쓴다. 앞 내용은 버린다. 오류: 없는 표본이나 클립 InvalidArgument,
    // 쓰기의 오류.
    Result<void> CopySample(uint32 sample, String& out) const noexcept;
    // CopySample의 글을 position에 붙이고 새 표본의 번호를 돌려준다. 클립이 닫혀 있으면 연다. 오류:
    // 글의 오류, 클립을 열지 못함, 놓을 수 없는 클립 InvalidArgument, Edit의 오류.
    Result<uint32> PasteSample(StringView text, Vec2 position) noexcept;

    // ---- AnimationBlendGridSource ----

    uint64 Revision() noexcept override;
    Span<const AnimationBlendAxis> Axes() const noexcept override;
    Span<const AnimationBlendSample> Samples() const noexcept override;

    bool UsesGrid() const noexcept override {
        return usesGrid_;
    }

    AnimationBlendDiagonal Diagonal() const noexcept override {
        return diagonal_;
    }

    bool HasPlacementIssue() const noexcept override;
    Text AxisName(uint32 axis) const noexcept override;
    AssetId SampleClip(uint32 sample) const noexcept override;
    Text SampleName(uint32 sample) const noexcept override;
    Text SampleIssue(uint32 sample) const noexcept override;
    Optional<int32> SampleFrame(uint32 sample) const noexcept override;
    bool BeginEdit(const Text& label) noexcept override;
    Result<void> MoveSample(const AnimationBlendSampleMove& move) noexcept override;
    void EndEdit(bool apply) noexcept override;

private:
    const AnimationBlendDraft& Current() const noexcept {
        return hasMoved_ ? moved_ : read_;
    }

    Result<void> Read() noexcept;
    // 다시 읽는다. 읽지 못하면 비우고 Warning을 남긴다. 그때는 다음에 읽을 때까지 고칠 수 없다.
    // 묶음이 열린 동안에는 부르지 않는다.
    void Reload() noexcept;
    Result<void> CopyRead(AnimationBlendDraft& out) const noexcept;
    // 지금 고칠 수 있으면 다시 읽고 out에 초안을 뜬다.
    Result<void> BeginDraft(AnimationBlendDraft& out) noexcept;
    Result<AssetId> AssetOf(ObjectHandle object) const noexcept;
    // draft를 마무리해 에셋에 쓴다.
    Result<void> Write(StringView title, AnimationBlendDraft& draft) noexcept;
    ErrorCode Fail(StringView title, ErrorCode error, const Text& reason) noexcept;
    ErrorCode Fail(StringView title, ErrorCode error) noexcept;
    // clip을 열어 놓을 값을 읽는다. 놓을 수 없으면 title의 실패로 알린다. missing은 없는 에셋일
    // 때의 까닭이다.
    Result<AnimationBlendDraftClip> OpenForSample(StringView title, AssetId clip,
                                                  const Text& missing) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    uint64 revision_ = 0;
    // 색인의 번호다. 에셋 이름이 바뀐 것을 안다.
    uint64 indexRevision_ = 0;
    AssetSources sources_;

    // ---- 읽은 값 ----

    AnimationBlendDraft read_;
    // 마지막 읽기가 되었는지다.
    bool hasRead_ = false;
    ObjectHandle skeleton_{};
    AssetId skeletonAsset_{};
    // read_의 클립마다의 초당 프레임 수다.
    Array<double> frameRates_;
    // read_의 클립마다의 가산 기준 클립이다. 없으면 null이다.
    Array<ObjectHandle> baseClips_;
    Array<AnimationBlendDiagnostic> issues_;
    bool usesGrid_ = false;
    AnimationBlendDiagonal diagonal_ = AnimationBlendDiagonal::Tangential;

    // ---- 열린 묶음 ----

    AnimationBlendDraft moved_;
    Text label_;
    bool isEditing_ = false;
    bool hasMoved_ = false;
};

} // namespace rocks::editor
