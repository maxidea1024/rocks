#pragma once

#include "ControlRigLinkSlot.h"

#include <Base/Types.h>
#include <ControlRigAnimation/ControlRigLink.h>
#include <ControlRigAnimation/ControlRigLinkState.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ControlRigInstance;
class World;

namespace detail {

// ControlRigLink의 이름을 핸들과 번호로 바꾼 표다(Docs/Design/ControlRig 12.2절). 찾은 것은
// 없어질 때까지 다시 찾지 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
class ControlRigLinkTable {
public:
    explicit ControlRigLinkTable(Allocator& allocator) noexcept
        : slots_(allocator), ancestors_(allocator), nameText_(allocator) {
    }

    // 잇기를 count개로 하고 모두 처음부터 찾는다. 오류: OutOfMemory. 그때는 앞의 것이 남는다.
    Result<void> Reset(usize count) noexcept;
    Result<void> Append() noexcept {
        isEdited_ = true;
        return slots_.TryPushBack(ControlRigLinkSlot{});
    }
    // 잇기를 before에서 after로 바꾼다. 요소와 대상이 같은 줄은 찾은 것과 섞던 바탕을 지킨다.
    // 오류: OutOfMemory. 그때는 바뀌지 않는다.
    Result<void> Rearrange(Span<const ControlRigLink> before,
                           Span<const ControlRigLink> after) noexcept;
    void Remove(usize index) noexcept {
        isEdited_ = true;
        (void)slots_.TryRemoveAt(index);
    }

    // rig의 요소와 World의 컴포넌트를 다시 본다. links는 이 표와 수가 같아야 한다. 새로 생긴
    // 까닭은 로그에 적는다. 오류: OutOfMemory. 그때는 이번 프레임에 쓰지 않는다.
    Result<void> Refresh(World& world, ObjectHandle self, const ControlRigInstance& rig,
                         Span<const ControlRigLink> links) noexcept;

    Span<ControlRigLinkSlot> Slots() noexcept {
        return slots_.View();
    }

    Span<const ControlRigLinkSlot> Slots() const noexcept {
        return slots_.View();
    }

    // 자리를 쓸 수 없었던 것을 한 번 알리거나, 다시 쓸 수 있게 된 것을 적는다.
    void NoteTransform(ObjectHandle self, const ControlRigInstance& rig, const ControlRigLink& link,
                       ControlRigLinkSlot& slot, bool isUsable) noexcept;

private:
    ControlRigLinkState Find(World& world, ObjectHandle self, const ControlRigInstance& rig,
                             const ControlRigLink& link, ControlRigLinkSlot& slot) noexcept;
    ControlRigLinkState FindComponent(World& world, ObjectHandle self, const ControlRigLink& link,
                                      ControlRigLinkSlot& slot) noexcept;
    // 출력으로 움직여도 되는지다.
    ControlRigLinkState CheckOutput(World& world, const ControlRigLink& link,
                                    const ControlRigLinkSlot& slot) const noexcept;
    ObjectHandle FindNamed(World& world, ObjectHandle actor, Name name) noexcept;
    // self의 부착 조상을 모은다.
    Result<void> CollectAncestors(World& world, ObjectHandle self) noexcept;
    // 같은 것을 둘이 이으면 뒤의 것만 남긴다.
    void ReplaceEarlier(Span<const ControlRigLink> links) noexcept;
    void Report(ObjectHandle self, const ControlRigInstance& rig, const ControlRigLink& link,
                ControlRigLinkSlot& slot, ControlRigLinkState state) const noexcept;

    Array<ControlRigLinkSlot> slots_;
    // 줄이 늘거나 줄었다. 겹치는 것을 다시 본다.
    bool isEdited_ = false;
    // 요소를 찾은 만들기의 번호다.
    uint64 elementSerial_ = 0;
    // 아래는 작업 버퍼다.
    Array<ObjectHandle> ancestors_;
    String nameText_;
};

} // namespace detail
} // namespace rocks
