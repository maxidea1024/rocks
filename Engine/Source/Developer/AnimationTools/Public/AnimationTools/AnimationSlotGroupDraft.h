#pragma once

#include <Animation/Skeleton.h>
#include <AnimationTools/AnimationSlotChange.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class NamePool;

// 스켈레톤의 슬롯 그룹을 고치는 초안이다(Docs/Design/AnimationComposition 13.17.3절). 에셋은
// 건드리지 않는다. 쓰는 쪽이 결과를 한 트랜잭션으로 스켈레톤에 쓴다.
//
// DefaultGroup과 DefaultSlot은 늘 있다. 적혀 있지 않으면 읽을 때 맨 앞에 더하고, 고친 뒤에도 없으면
// 다시 더한다. 어긋난 자료(빈 이름, 겹치는 이름)도 읽는다. 겹친 것은 지워서 고칠 수 있어야 하므로
// 이름이 아니라 자리로 가리킨다. 새 이름은 슬롯과 그룹을 통틀어 겹칠 수 없다. 이름은 ASCII
// 대소문자를 가리지 않는다.
//
// 사용 예:
//   AnimationSlotGroupDraft draft(allocator);
//   if (auto read = draft.Read(skeleton.slotGroups.View(), names); !read) { return read; }
//   AnimationSlotGroupDraft next(allocator);
//   ... next.CopyFrom(draft), next.RemoveSlot(group, slot) ...
//   Array<AnimationSlotChange> changes(allocator);
//   if (auto compared = draft.Compare(next, changes); !compared) { return compared; }
//   ... changes에 있는 슬롯을 쓰는 에셋을 확인한 뒤 next.CopyTo(skeleton.slotGroups)
//
// 자리는 부르기 직전의 것이다. 어느 함수든 실패하면 초안은 그대로다.
// 공통 오류: 없는 자리 InvalidArgument, 할당 실패. 함수의 설명에는 그 밖의 오류만 적는다.
// 스레드: 한 스레드에서만 쓴다. 어느 스레드든 된다.
class ROCKS_ANIMATIONTOOLS_API AnimationSlotGroupDraft final {
public:
    // 슬롯의 자리다.
    struct Place {
        uint32 group = 0;
        uint32 slot = 0;
    };

    explicit AnimationSlotGroupDraft(Allocator& allocator) noexcept;

    // 고칠 값을 떠 온다. 앞의 내용은 버린다. 오류: names의 오류.
    Result<void> Read(Span<const AnimationSlotGroup> groups, NamePool& names) noexcept;
    // other의 지금 값을 떠 온다. 앞의 내용은 버린다.
    Result<void> CopyFrom(const AnimationSlotGroupDraft& other) noexcept;
    // out을 지금 값으로 바꾼다. 실패하면 out은 그대로다.
    Result<void> CopyTo(Array<AnimationSlotGroup>& out) const noexcept;

    Span<const AnimationSlotGroup> Groups() const noexcept {
        return groups_.View();
    }

    // 이름이 같은 첫 그룹과 첫 슬롯이다.
    Optional<uint32> FindGroup(Name name) const noexcept;
    Optional<Place> FindSlot(Name name) const noexcept;

    // 새 슬롯이나 그룹의 이름으로 쓸 수 있는지다. 오류: 쓸 수 없는 이름 InvalidArgument, 있는 이름
    // AlreadyExists.
    Result<void> CheckNewName(Name name) const noexcept;
    // 기본 그룹과 기본 슬롯은 이름을 바꿀 수 없다. 겹쳐 있을 때 하나가 남을 때까지만 지울 수 있다.
    // 없는 자리면 거짓이다.
    bool CanRenameSlot(uint32 group, uint32 slot) const noexcept;
    bool CanRemoveSlot(uint32 group, uint32 slot) const noexcept;
    bool CanRemoveGroup(uint32 group) const noexcept;

    // 끝에 더하고 그 번호를 돌려준다. 오류: CheckNewName의 오류.
    Result<uint32> AddGroup(Name name) noexcept;
    Result<uint32> AddSlot(uint32 group, Name name) noexcept;
    // 자리는 그대로다. 오류: 기본 슬롯 PermissionDenied, CheckNewName의 오류(대소문자만 다른 이름도
    // AlreadyExists다. Name이 같은 이름으로 본다).
    Result<void> RenameSlot(uint32 group, uint32 slot, Name name) noexcept;
    // 항목 하나를 지운다. 오류: 지울 수 없는 기본 슬롯 PermissionDenied.
    Result<void> RemoveSlot(uint32 group, uint32 slot) noexcept;
    // 그 안의 슬롯도 지운다. 기본 슬롯이 있었으면 DefaultGroup으로 돌아간다. 오류: 지울 수 없는
    // 기본 그룹 PermissionDenied.
    Result<void> RemoveGroup(uint32 group) noexcept;
    // target의 끝으로 옮기고 그 번호를 돌려준다. 이름이 같은 다른 항목은 지운다. 이미 target에
    // 하나만 있으면 아무 일도 하지 않는다. 오류: 빈 이름의 항목 InvalidArgument.
    Result<uint32> MoveSlot(uint32 group, uint32 slot, uint32 target) noexcept;

    // next로 바꾸면 없어지거나 그룹이 달라지는 슬롯을 out에 모은다. out은 먼저 비운다. 겹친 슬롯은
    // 첫 자리의 그룹에 있는 것으로 본다(FindAnimationSlotGroup과 같다).
    Result<void> Compare(const AnimationSlotGroupDraft& next,
                         Array<AnimationSlotChange>& out) const noexcept;

private:
    // 사본에 edit를 하고 기본 그룹과 슬롯을 채운 뒤 바꾼다.
    template <class Edit>
    Result<void> Change(Edit&& edit) noexcept;
    Result<void> AddDefaults() noexcept;
    bool HasSlotAt(uint32 group, uint32 slot) const noexcept;

    Array<AnimationSlotGroup> groups_;
    Name defaultGroup_{};
    Name defaultSlot_{};
};

} // namespace rocks
