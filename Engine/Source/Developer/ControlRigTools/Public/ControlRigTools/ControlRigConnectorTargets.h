#pragma once

#include <Base/Compiler.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRigTools/ControlRigModuleEditContext.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

// 커넥터를 이을 수 있는 요소들이다.
struct ControlRigConnectorTargets {
    struct Candidate {
        RigElementKey key;
        // 모듈 rig의 그래프가 적은, 이것을 뺀 까닭이다. 비어 있을 수 있다.
        Name message;
        // 그래프가 뺐다. 이을 수 없다.
        bool isDiscarded = false;
        // 그래프가 고른 기본 대상이다.
        bool isDefault = false;
    };

    explicit ControlRigConnectorTargets(Allocator& allocator) noexcept
        : candidates(allocator), defaults(allocator) {
    }

    // key에 이을 수 있는지다. 그래프가 뺀 것이면 거짓이다.
    ROCKS_CONTROLRIGTOOLS_API bool Allows(const RigElementKey& key) const noexcept;

    void Clear() noexcept {
        candidates.Clear();
        defaults.Clear();
    }

    // 뺀 것까지 모두다. 계층의 차례다.
    Array<Candidate> candidates;
    // 기본 대상을 그래프가 고른 차례로 담는다.
    Array<RigElementKey> defaults;
};

// 조립 rig의 모듈 module의 커넥터 connector를 이을 수 있는 요소를 찾는다(Docs/Design/ControlRig
// 18.8절). rig를 따로 만들어 보고 커넥터의 규칙과 모듈 rig의 Connect 이벤트로 거른다. 에셋은
// 바꾸지 않는다.
//
// 기본 커넥터를 이으면 모듈이 옮겨 가므로, 지금은 뒤에 도는 모듈의 요소도 후보다. 자기와 자손의
// 요소는 아니다. 기본 커넥터를 잇지 않았으면 ChildOfPrimary 규칙이 있는 커넥터의 후보는 없다.
//
// 사용 예:
//   ControlRigConnectorTargets targets(allocator);
//   if (auto found = FindControlRigConnectorTargets({registry, access, names}, rig, armName,
//                                                   handName, targets); !found) { ... }
//   for (const auto& candidate : targets.candidates) { ShowTarget(candidate); }
//
// 오류: 모듈이나 커넥터가 없음 NotFound, rig나 모듈 rig를 컴파일하지 않았거나 모듈의 목록에 오류가
// 있음 NotReady, rig의 요소에 잘못이 있음 InvalidArgument, 만들기가 명령의 한도에 걸림
// CapacityExceeded, OutOfMemory. 실패하면 out은 비어 있다. 스레드: rig의 소유 스레드.
ROCKS_CONTROLRIGTOOLS_API Result<void>
FindControlRigConnectorTargets(const ControlRigModuleEditContext& context, ObjectHandle rig,
                               Name module, Name connector,
                               ControlRigConnectorTargets& out) noexcept;

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
