#pragma once

#include "../AssetSources.h"
#include "AnimationSlotEdit.h"
#include "AnimationSlotUses.h"

#include <AnimationTools/AnimationSlotGroupDraft.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

// 스켈레톤 하나의 슬롯 그룹을 읽고 고친다(Docs/Design/AnimationComposition 13.17.4절). 고치기 전에
// 쓰는 곳을 확인하고 묻는 것은 화면의 일이다. UI 스레드 전용이다.
//
// 사용 예:
//   edits.Start(packages, history);
//   edits.SetSkeleton(skeleton);
//   if (edits.Revision() != shown) { ... edits.Draft()를 다시 보인다 ... }
//   AnimationSlotUses uses(allocator);
//   if (auto checked = edits.Check(edit, uses); checked && uses.users.IsEmpty()) {
//       (void)edits.Edit(edit);
//   }
class AnimationSlotEdits final {
public:
    explicit AnimationSlotEdits(Allocator& allocator) noexcept;

    AnimationSlotEdits(const AnimationSlotEdits&) = delete;
    AnimationSlotEdits& operator=(const AnimationSlotEdits&) = delete;

    // 둘 다 Release까지 산다.
    void Start(EditorPackageSet& packages, TransactionHistory& history) noexcept;
    void Release() noexcept;
    // 고칠 스켈레톤이다. null이면 초안이 비고 고칠 수 없다. 같으면 아무 일도 하지 않는다.
    void SetSkeleton(ObjectHandle skeleton) noexcept;

    ObjectHandle Skeleton() const noexcept {
        return skeleton_;
    }

    // 스켈레톤이 없거나 풀리지 않으면 빈 id다.
    AssetId SkeletonAsset() const noexcept;
    // 초안이 바뀔 때마다 오른다. 다른 곳에서 바뀌었으면 여기서 다시 읽는다.
    uint64 Revision() noexcept;

    // 읽지 못했으면 비어 있다.
    const AnimationSlotGroupDraft& Draft() const noexcept {
        return draft_;
    }

    bool HasRead() const noexcept {
        return hasRead_;
    }

    bool CanEdit() const noexcept;
    // 저장하지 않은 변경이 있는지다.
    bool IsDirty() const noexcept;

    // edit를 사본에 해 보고 영향을 받는 에셋을 찾는다. 스켈레톤은 고치지 않는다. 오류:
    // AnimationSlotEdit::Apply와 FindAnimationSlotUses의 오류, 고칠 수 없음 PermissionDenied.
    Result<void> Check(const AnimationSlotEdit& edit, AnimationSlotUses& uses) noexcept;
    // 실행 취소 기록 하나로 고친다. 묻지 않는다. 달라지는 것이 없으면 기록하지 않는다. 오류:
    // AnimationSlotEdit::Apply와 EditRecorded의 오류, 고칠 수 없음 PermissionDenied.
    Result<void> Edit(const AnimationSlotEdit& edit) noexcept;

    // 이 객체의 Edit가 아닌 것(실행 취소, 다시 임포트)이 슬롯을 없앴으면 한 번 참이다. uses에 그
    // 슬롯을 쓰는 에셋을 넣는다. 오류: FindAnimationSlotUses의 오류.
    Result<bool> TakeOutsideLoss(AnimationSlotUses& uses) noexcept;
    // 지금까지의 바깥 변경을 잊는다. 화면이 보이지 않던 동안의 것은 알리지 않는다.
    void ForgetOutsideChange() noexcept;

private:
    Result<void> Read(AnimationSlotGroupDraft& out) noexcept;
    void Reload(bool isOwnEdit) noexcept;

    Allocator& allocator_;
    EditorPackageSet* packages_ = nullptr;
    TransactionHistory* history_ = nullptr;
    ObjectHandle skeleton_{};
    AssetSources sources_;
    AnimationSlotGroupDraft draft_;
    // 다른 곳에서 바뀌기 전의 초안이다. TakeOutsideLoss가 비운다.
    AnimationSlotGroupDraft outsideBefore_;
    bool hasOutsideChange_ = false;
    bool hasRead_ = false;
    uint64 revision_ = 0;
};

} // namespace rocks::editor
