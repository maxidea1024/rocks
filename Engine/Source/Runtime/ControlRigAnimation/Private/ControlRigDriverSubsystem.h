#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks {

// 어느 컴포넌트를 어느 ControlRigComponent가 움직이는지다(Docs/Design/ControlRig 12.2절). rig의
// 출력을 다른 rig가 입력으로 읽을 때 앞의 rig가 먼저 Tick하게 하려고 찾는다. World에 등록한 rig의
// 목록도 갖는다. 디버그 표시가 World의 Actor를 모두 보지 않고 rig를 찾는다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_CONTROLRIGANIMATION_API ControlRigDriverSubsystem final : public WorldSubsystem {
public:
    explicit ControlRigDriverSubsystem(Allocator& allocator) noexcept
        : rigs_(allocator), entries_(allocator) {
    }

    // World Subsystem 목록에 넣을 생성 정보다(이름 "ControlRigDrivers").
    static WorldSubsystemType Type() noexcept;

    // 오류: OutOfMemory.
    Result<void> AddRig(ObjectHandle rig) noexcept;
    void RemoveRig(ObjectHandle rig) noexcept;

    Span<const ObjectHandle> Rigs() const noexcept {
        return rigs_.View();
    }

    // rig가 움직이는 것을 components로 바꾼다. 겹친 것이 있어도 된다. 오류: OutOfMemory. 그때는
    // 앞의 것이 남는다.
    Result<void> SetDriven(ObjectHandle rig, Span<const ObjectHandle> components) noexcept;
    void Remove(ObjectHandle rig) noexcept;

    // 바뀔 때마다 오른다.
    uint64 Serial() const noexcept {
        return serial_;
    }

    // component를 움직이는 rig마다 function(rig)를 부른다.
    template <class Function>
    void ForEachDriver(ObjectHandle component, Function&& function) const noexcept {
        for (const Entry& entry : entries_) {
            if (entry.component == component) {
                function(entry.rig);
            }
        }
    }

private:
    struct Entry {
        ObjectHandle component;
        ObjectHandle rig;

        friend bool operator==(const Entry&, const Entry&) noexcept = default;
    };

    // rig의 것이 components와 같은 차례로 같은지다.
    bool HasSame(ObjectHandle rig, Span<const ObjectHandle> components) const noexcept;

    Array<ObjectHandle> rigs_;
    Array<Entry> entries_;
    uint64 serial_ = 0;
};

} // namespace rocks
