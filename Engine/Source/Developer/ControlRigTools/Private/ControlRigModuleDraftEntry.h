#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/ControlRigModuleBinding.h>
#include <ControlRig/ControlRigModuleConnection.h>
#include <ControlRig/ControlRigModuleValue.h>
#include <ControlRig/ControlRigModuleView.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

// 초안에 있는 모듈 하나다. ControlRigModuleEntry와 같은 내용이고, 강한 참조 대신 handle을 갖는다.
struct ControlRigModuleDraftEntry {
    static constexpr uint32 NotInAsset = NumericLimits<uint32>::Max();

    explicit ControlRigModuleDraftEntry(Allocator& allocator) noexcept
        : values(allocator), bindings(allocator), connections(allocator) {
    }

    // view의 rig는 보지 않는다. 배열은 모두 allocator로 베낀다. 오류: OutOfMemory.
    Result<void> CopyFrom(const ControlRigModuleView& view, ObjectHandle target,
                          Allocator& allocator) noexcept;

    // rig는 비어 있다.
    ControlRigModuleView View() const noexcept;

    // 커넥터가 이은 것의 번호다. 없으면 connections의 크기다. 대상이 없는 항목은 끊은 자리이므로
    // 건너뛴다.
    usize FindConnection(Name connector) const noexcept;

    // 대상이 없는 항목까지 보아 connector의 항목이 있는지다.
    bool Mentions(Name connector) const noexcept;

    Name name;
    Name parent;
    ObjectHandle rig;
    Array<ControlRigModuleValue> values;
    Array<ControlRigModuleBinding> bindings;
    Array<ControlRigModuleConnection> connections;
    // 에셋의 목록에서의 번호다. 새로 더한 것이면 NotInAsset이다.
    uint32 original = NotInAsset;
};

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
