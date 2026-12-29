#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementKey.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>

namespace rocks {

// 편집 명령이 바꾼 것 하나다(Docs/Design/ControlRig 18.10절). 시킨 대로 이은 것, 뺀 모듈 자신, 바꾼
// 이름처럼 부른 쪽이 이미 아는 것은 들지 않는다. 끊기 명령이 끊은 것은 대상을 알도록 든다.
struct ControlRigModuleChange {
    enum class Kind : uint8 {
        // 부모를 빼서 함께 뺐다.
        ModuleRemoved,
        // 기본 커넥터를 이은 본을 뒤의 모듈이 만들므로, 이어지게 뿌리의 끝으로 옮겼다.
        ModuleMoved,
        // 커넥터 item을 target에 이었다.
        Connected,
        // 커넥터 item에서 target을 끊었다.
        Disconnected,
        // 변수 item에 준 값을 뺐다.
        ValueRemoved,
        // 변수 item이 다른 변수에서 받던 것을 끊었다.
        BindingRemoved,
        // 거울이 변수 item의 값을 뒤집었다.
        ValueMirrored
    };

    Kind kind = Kind::ModuleRemoved;
    Name module;
    // 커넥터나 변수의 이름이다. ModuleRemoved와 ModuleMoved면 비어 있다.
    Name item;
    // Connected와 Disconnected에서만 쓴다.
    RigElementKey target;

    friend bool operator==(const ControlRigModuleChange&,
                           const ControlRigModuleChange&) noexcept = default;
};

// 편집 명령의 결과다.
struct ControlRigModuleEditResult {
    explicit ControlRigModuleEditResult(Allocator& allocator) noexcept : changes(allocator) {
    }

    // 명령이 다룬 모듈이다. 더하거나 베꼈으면 새 모듈의 이름이다.
    Name module;
    Array<ControlRigModuleChange> changes;
};

} // namespace rocks
