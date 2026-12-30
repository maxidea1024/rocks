#pragma once

#include "ControlRigLinkSlot.h"
#include "ControlRigMeshLinkSlot.h"

#include <Base/Types.h>
#include <ControlRigAnimation/ControlRigLink.h>
#include <ControlRigAnimation/ControlRigLinkDirection.h>
#include <ControlRigAnimation/ControlRigLinkState.h>
#include <ControlRigAnimation/ControlRigMeshLink.h>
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

// ControlRigLink와 ControlRigMeshLink의 이름을 핸들과 번호로 바꾼
// 표다(Docs/Design/ControlRig 12.2절). 찾은 것은 없어질 때까지 다시 찾지 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
class ControlRigLinkTable {
public:
    explicit ControlRigLinkTable(Allocator& allocator) noexcept
        : slots_(allocator), meshes_(allocator), ancestors_(allocator), nameText_(allocator) {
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
    // 잇기의 설정이 바뀌었다. 찾은 것은 그대로다.
    void NoteEdited() noexcept {
        isEdited_ = true;
    }

    void Remove(usize index) noexcept {
        isEdited_ = true;
        (void)slots_.TryRemoveAt(index);
    }

    // 메시 잇기를 count개로 하고 처음부터 찾는다. 오류: OutOfMemory. 그때는 앞의 것이 남는다.
    Result<void> ResetMeshes(usize count) noexcept;

    // rig의 요소와 World의 컴포넌트를 다시 본다. links와 meshLinks는 이 표와 수가 같아야 한다.
    // 새로 생긴 까닭은 로그에 적는다. 오류: OutOfMemory. 그때는 이번 프레임에 쓰지 않는다.
    Result<void> Refresh(World& world, ObjectHandle self, const ControlRigInstance& rig,
                         Span<const ControlRigLink> links,
                         Span<const ControlRigMeshLink> meshLinks) noexcept;

    // Refresh가 무엇을 바꿨는지다: 바꿀 때마다 다른 수다. 요소의 번호, 컴포넌트, 메시 자료,
    // 쓸지 말지가 바뀌면 달라진다.
    uint64 Serial() const noexcept {
        return serial_;
    }

    Span<ControlRigLinkSlot> Slots() noexcept {
        return slots_.View();
    }

    Span<const ControlRigLinkSlot> Slots() const noexcept {
        return slots_.View();
    }

    Span<ControlRigMeshLinkSlot> Meshes() noexcept {
        return meshes_.View();
    }

    Span<const ControlRigMeshLinkSlot> Meshes() const noexcept {
        return meshes_.View();
    }

    // 자리를 쓸 수 없었던 것을 한 번 알리거나, 다시 쓸 수 있게 된 것을 적는다.
    void NoteTransform(ObjectHandle self, const ControlRigInstance& rig, const ControlRigLink& link,
                       ControlRigLinkSlot& slot, bool isUsable) noexcept;
    // 메시 잇기 하나의 상태를 바꾸고, 처음 보는 까닭이면 알린다.
    void NoteMesh(ObjectHandle self, const ControlRigInstance& rig, const ControlRigMeshLink& link,
                  ControlRigMeshLinkSlot& slot, ControlRigLinkState state) const noexcept;

private:
    struct Ancestor {
        ObjectHandle component;
        // 이 컴포넌트의 본이나 소켓에 붙어 있다.
        bool isBySocket = false;
    };

    ControlRigLinkState Find(World& world, ObjectHandle self, const ControlRigInstance& rig,
                             const ControlRigLink& link, ControlRigLinkSlot& slot) noexcept;
    // direction인 줄만 다시 본다. usesPose는 자세를 주고받는 줄을 볼지, 자리를 주고받는 줄을
    // 볼지다.
    void RefreshMeshes(World& world, ObjectHandle self, const ControlRigInstance& rig,
                       Span<const ControlRigMeshLink> links,
                       ControlRigLinkDirection direction) noexcept;
    void RefreshLinks(World& world, ObjectHandle self, const ControlRigInstance& rig,
                      Span<const ControlRigLink> links, ControlRigLinkDirection direction,
                      bool usesPose) noexcept;
    ControlRigLinkState FindMesh(World& world, ObjectHandle self, const ControlRigMeshLink& link,
                                 ControlRigMeshLinkSlot& slot) noexcept;
    static ControlRigLinkState FindInstance(World& world, int32 instance,
                                            ControlRigLinkSlot& slot) noexcept;
    // component가 자세를 주고받을 수 있는 메시인지다. generation은 메시 자료의 번호다.
    ControlRigLinkState CheckPose(World& world, ObjectHandle self, ObjectHandle component,
                                  ControlRigLinkDirection direction,
                                  uint64& generation) const noexcept;
    // 아직 찾지 않았으면 본의 번호를 찾는다.
    static ControlRigLinkState FindBone(World& world, const ControlRigLink& link,
                                        ControlRigLinkSlot& slot) noexcept;
    // 출력 가운데 component에 자세를 주는 것이 있는지다. 출력을 모두 찾은 뒤에 부른다.
    bool GivesPose(ObjectHandle component) const noexcept;
    // component가 이 컴포넌트가 자세를 주는 메시의 본이나 소켓 아래에 있는지다.
    bool IsUnderPosedBone(World& world, ObjectHandle component) const noexcept;
    // 출력으로 움직여도 되는지다.
    ControlRigLinkState CheckOutput(World& world, const ControlRigLink& link,
                                    const ControlRigLinkSlot& slot) const noexcept;
    // self의 부착 조상을 모은다.
    Result<void> CollectAncestors(World& world, ObjectHandle self) noexcept;
    // 같은 것을 둘이 이으면 뒤의 것만 남긴다.
    void ReplaceEarlier(Span<const ControlRigLink> links) noexcept;
    void Report(ObjectHandle self, const ControlRigInstance& rig, const ControlRigLink& link,
                ControlRigLinkSlot& slot, ControlRigLinkState state) const noexcept;

    Array<ControlRigLinkSlot> slots_;
    Array<ControlRigMeshLinkSlot> meshes_;
    uint64 serial_ = 0;
    // 줄이 늘거나 줄었다. 겹치는 것을 다시 본다.
    bool isEdited_ = false;
    // 이번 Refresh가 바꾼 것이 있다.
    bool isChanged_ = false;
    // 요소를 찾은 만들기의 번호다.
    uint64 elementSerial_ = 0;
    // 아래는 작업 버퍼다.
    Array<Ancestor> ancestors_;
    String nameText_;
};

} // namespace detail
} // namespace rocks
