#pragma once

#include <Base/Types.h>
#include <Object/FunctionCall.h>
#include <Object/TypeRegistry.h>

namespace rocks {

// interface 함수를 가리키는 참조(IR-D14 — ScriptRuntime 41장 33.8.7)에 클래스 owner의 리플렉션
// override가 더하는 FunctionFlags다. 노출은 같은 C++ 이름의 override(ScriptOverridable)로만 더한다.
// 이름 조회는 대소문자를 무시하고 기반 사슬도 보므로, 이름이 정확히 같고 ScriptOverridable인 것만
// 받는다(같은 이름의 다른 ScriptCallable 함수가 노출을 빌려주지 않는다 — 33.8.10 리뷰 S2). 더할
// 것이 없으면 0이다. 링크(ScriptHost::Bind)와 권한 판정(CheckModuleAccess)이 함께 쓴다.
inline uint32 ScriptOverrideFlags(TypeRegistry& types, TypeId owner,
                                  const FunctionHandle& function) noexcept {
    if (function.Owner().Kind() != TypeKind::Interface || function.Owner().Id() == owner) {
        return 0;
    }

    const auto nameOf = [](const FunctionHandle& handle) noexcept {
        const FunctionSchema& schema = handle.Schema();
        return StringView(schema.name.Data(), schema.name.Size());
    };
    auto own = types.FindFunctionByName(owner, nameOf(function));
    const bool overrides =
        own && own.Value().Owner().Kind() != TypeKind::Interface &&
        nameOf(own.Value()) == nameOf(function) &&
        (own.Value().Schema().flags & static_cast<uint32>(FunctionFlags::ScriptOverridable)) != 0;
    return overrides ? own.Value().Schema().flags : 0;
}

} // namespace rocks
