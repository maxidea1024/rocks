#pragma once

#include <Base/Guid.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/FunctionCall.h>
#include <Object/TypeRegistry.h>

namespace rocks {

// base(C++ 스크립트 기반 클래스)에 선언된 재정의 가능 함수 name의 ID다. QueryScriptOverride에
// 준다(Docs/Design/AiRuntime 14.4절). 찾기는 대소문자를 가리지 않고 interface까지 보므로,
// 재정의할 수 있고 base의 것인지도 본다. 오류: 그런 함수가 없으면 NotFound.
//
// 사용 예:
//   auto id = FindScriptOverridable(types, TypeIdOf<BtScriptTask>(), "ReceiveExecute");
inline Result<Guid> FindScriptOverridable(TypeRegistry& types, TypeId base,
                                          StringView name) noexcept {
    auto found = types.FindFunctionByName(base, name);
    const bool usable = found &&
                        (found.Value().Schema().flags &
                         static_cast<uint32>(FunctionFlags::ScriptOverridable)) != 0 &&
                        found.Value().Owner().Id() == base;
    return usable ? Result<Guid>::Success(found.Value().Schema().id)
                  : Result<Guid>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
