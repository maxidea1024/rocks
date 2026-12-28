#pragma once

#include <Base/Types.h>
#include <ControlRig/RigControlType.h>
#include <ControlRig/RigControlValue.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigParentWeight.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

// 다시 만드는 동안 지킬 컨트롤의 값이다(Docs/Design/ControlRig 11.4절). 만들기가 끝나지 못하면
// 다음에 다시 만들 때까지 남는다.
class RigKeptControls {
public:
    explicit RigKeptControls(Allocator& allocator) noexcept;

    // 처음 값이나 처음 부모와 다른 컨트롤을 모두 적는다. 이미 적어 둔 것이 있으면 아무 일도 하지
    // 않는다. 오류: OutOfMemory. 그때는 적은 것이 없다.
    Result<void> Collect(const RigHierarchy& hierarchy) noexcept;

    // 적어 둔 것이 없는 채로 적은 것으로 한다. 다음 만들기는 모두 처음 값이다.
    void KeepNothing() noexcept;

    // 만든 뒤에 넣을 값을 더한다. 같은 이름의 앞 값을 바꾼다. 오류: OutOfMemory.
    Result<void> Add(Name control, RigControlType type, const RigControlValue& value) noexcept;

    // 적은 것을 넣고 비운다. Add로 더했는데 넣지 못한 이름은 dropped에 없으면 더한다. 오류:
    // OutOfMemory. 그때는 적은 것이 남는다.
    Result<void> Restore(RigHierarchy& hierarchy, Array<Name>& dropped) noexcept;

    Result<void> CopyFrom(const RigKeptControls& source) noexcept;

private:
    enum class ParentsRestored : uint8 {
        Done,
        // 따르던 부모가 없어졌다.
        Gone,
        // 아직 되돌리지 않은 컨트롤과 서로를 따르게 된다.
        Blocked
    };

    struct Entry {
        Name name;
        RigControlType type = RigControlType::Float;
        RigControlValue value;
        // parents_의 구간이다. 부모의 가중이 처음과 같으면 비어 있다.
        uint32 firstParent = 0;
        uint32 parentCount = 0;
    };

    struct Parent {
        RigElementKey key;
        RigParentWeight weight;
    };

    Result<void> CollectOne(const RigHierarchy& hierarchy, uint32 element) noexcept;
    // 없거나 종류가 다르면 NoElement다.
    static uint32 FindControl(const RigHierarchy& hierarchy, const Entry& entry) noexcept;
    // 부모와 값을 넣는다. 오류: OutOfMemory.
    Result<ParentsRestored> RestoreOne(RigHierarchy& hierarchy, const Entry& entry) noexcept;
    Result<ParentsRestored> RestoreParents(RigHierarchy& hierarchy, uint32 element,
                                           const Entry& entry) noexcept;

    Array<Entry> entries_;
    Array<Parent> parents_;
    Array<Entry> given_;
    // 아직 되돌리지 못한 entries_의 번호다.
    Array<uint32> waiting_;
    // RestoreParents가 쓰는 자리다.
    Array<uint32> elements_;
    Array<RigParentWeight> weights_;
    bool isCollected_ = false;
};

} // namespace rocks
