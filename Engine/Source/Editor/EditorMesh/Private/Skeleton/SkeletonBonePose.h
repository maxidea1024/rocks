#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <SkeletonView/SkeletonItemRef.h>
#include <WorldIntegration/Components/PreviewBoneOffset.h>

namespace rocks::editor {

class AssetEditorWindow;
class EditDocument;

// 바뀌지 않는 본 자세 목록이다. 실행 취소 기록이 함께 쥔다. 비었으면 null일 수 있다.
using BoneOffsetList = SharedPtr<const Array<PreviewBoneOffset>>;

// 스킨 메시 창이 미리보기의 본에 더한 자세다(Docs/Design/MeshEditor 17.13절 1 — UE
// UAnimPreviewInstance::ModifyBone). 본의 새 local = offset × 재생 중인 local이다. 에셋이 아니다:
// 저장하지 않고 문서를 dirty로 만들지 않으며 창과 함께 사라진다. 실행 취소에는 남는다. 본의 이름은
// 문서의 pool 것이고, 항등인 본은 목록에 없다. 소유 스레드 전용이다.
//
// 사용 예(끌기):
//   (void)pose.Preview(changes);              // 움직일 때마다. 끌기 전 자세를 기준으로 바꾼다
//   (void)pose.Commit("Rotate Bone");         // 놓을 때 기록 하나를 남긴다
class SkeletonBonePose final : public EnableSharedFromThis<SkeletonBonePose> {
public:
    // 포인터는 Release까지 산다. window는 없어도 된다(알림을 띄우지 않는다).
    struct StartArgs {
        EditDocument* document = nullptr;
        AssetEditorWindow* window = nullptr;
    };

    explicit SkeletonBonePose(Allocator& allocator) noexcept;
    ~SkeletonBonePose() noexcept;

    SkeletonBonePose(const SkeletonBonePose&) = delete;
    SkeletonBonePose& operator=(const SkeletonBonePose&) = delete;

    // 오류: document가 없음 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(const StartArgs& args) noexcept;
    // 문서를 놓는다. 목록은 마지막 값으로 남고 더는 바뀌지 않는다.
    void Release() noexcept;

    // 화면에 보일 목록이다. 다음 바뀜까지 유효하다.
    Span<const PreviewBoneOffset> Offsets() const noexcept;
    // 실행 취소에 남은 목록이다. 끄는 동안에는 끌기 전의 값이다.
    Span<const PreviewBoneOffset> CommittedOffsets() const noexcept;
    // Offsets에서 bone에 더한 변환이다(없으면 항등).
    Transform Find(Name bone) const noexcept;

    // Offsets가 바뀔 때마다 오르는 번호다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // Preview 뒤 Commit이나 CancelPreview 전인지다. 그 사이 실행 취소가 적용돼도 끝난다.
    bool IsPreviewing() const noexcept {
        return previewing_;
    }

    // 끌기 전 목록에서 changes의 본만 바꾼 것을 보인다. 기록은 남기지 않는다. 앞의 Preview는
    // 되돌린다. 오류: Release 뒤 NotReady, 이름이 비었거나 쓸 수 없는 변환 InvalidArgument, 할당
    // 실패. 실패하면 그대로다.
    Result<void> Preview(Span<const PreviewBoneOffset> changes) noexcept;
    // 보이는 목록을 제목 title의 기록 하나로 남긴다. 달라진 것이 없으면 기록하지 않는다. 실패하면
    // 끌기 전으로 돌아가고 알림과 Warning을 남긴다. 오류: 기록부의 오류, 할당 실패.
    Result<void> Commit(StringView title) noexcept;
    // 끌기 전으로 돌아간다. 미리 보는 것이 없으면 아무것도 하지 않는다.
    void CancelPreview() noexcept;

    // Preview와 Commit을 한 번에 한다. 실패하면 알린다. 오류: 둘의 오류.
    Result<void> Set(StringView title, Span<const PreviewBoneOffset> changes) noexcept;

    // items 가운데 본의 자세를 뺄 것이 있는지와 빼기다. 다른 종류의 항목은 무시한다.
    bool CanReset(Span<const SkeletonItemRef> items) const noexcept;
    Result<void> Reset(Span<const SkeletonItemRef> items) noexcept;
    bool CanResetAll() const noexcept;
    Result<void> ResetAll() noexcept;

    // Offsets가 바뀔 때마다 부른다. 기록을 적용하는 동안에도 부르므로, 듣는 쪽은 문서를 고치지
    // 않는다.
    MulticastDelegate<void()>& OnChanged() noexcept {
        return changed_;
    }

    // 기록 단계가 부른다: 목록을 통째로 바꾸고 미리 보기를 끝낸다. 할당하지 않는다.
    void Apply(const BoneOffsetList& offsets) noexcept;

private:
    Result<void> Record(StringView title, const BoneOffsetList& before,
                        const BoneOffsetList& after) noexcept;
    void Show(const BoneOffsetList& offsets) noexcept;
    Result<void> NotifyFailed(StringView title, ErrorCode error) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    BoneOffsetList committed_;
    BoneOffsetList shown_;
    bool previewing_ = false;
    uint64 revision_ = 0;
    MulticastDelegate<void()> changed_;
};

} // namespace rocks::editor
