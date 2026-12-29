#pragma once

#include <Base/Compiler.h>
#include <ControlRig/ControlRigValue.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigElementKind.h>
#include <ControlRig/RigValueType.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>

namespace rocks {

class ControlRigModuleDraft;

#if ROCKS_WITH_EDITOR_DATA

// key의 이름의 앞에 붙은 모듈의 이름을 module로 바꾼다. 모듈의 요소가 아니면(OwnerOf) 부르지
// 않는다. 예: arm_l/hand와 leg면 leg/hand다. 오류: 이름 풀의 오류, OutOfMemory.
Result<RigElementKey> WithModuleName(const RigElementKey& key, Name module, NamePool& names,
                                     Allocator& allocator) noexcept;

// 다른 모듈이 쓰지 않는 이름이다. wanted가 이미 있으면 번호를 붙이고, 비어 있으면 "Module"이다.
// 오류: 이름 풀의 오류, OutOfMemory.
Result<Name> ChooseModuleName(const ControlRigModuleDraft& draft, StringView wanted) noexcept;

// 값에 든 요소마다 visit(이름의 번호, 키)를 부른다. visit은 Result<void>를 낸다. 요소의 값이
// 아니거나 잘못 적은 값이면 부르지 않는다.
template <typename Visit>
Result<void> VisitRigElements(RigValueType type, const ControlRigValue& value,
                              Visit&& visit) noexcept {
    if (type != RigValueType::Element || value.numbers.Size() != value.names.Size()) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < value.names.Size(); ++index) {
        const double kind = value.numbers[index];
        if (!(kind >= 0.0 && kind < static_cast<double>(RigElementKindCount))) {
            continue;
        }

        const RigElementKey key{static_cast<RigElementKind>(kind), value.names[index]};
        if (auto visited = visit(index, key); !visited) {
            return visited;
        }
    }

    return Result<void>::Success();
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
