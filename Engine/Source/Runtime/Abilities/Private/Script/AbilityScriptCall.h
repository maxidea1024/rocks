#pragma once

#include "AbilityScriptLog.h"

#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRefs.h>

namespace rocks::detail {

// 스크립트가 부른 함수 하나다. C++ 함수의 결과를 스크립트의 값으로 바꾸고, 오류면 Warning을 남긴다
// (Docs/Design/Abilities 9.4절의 공통 규칙).
//
// 사용 예:
//   return AbilityScriptCall{"Ability", "EndAllStates"}.Count(EndAllStates());
struct AbilityScriptCall {
    void Warn(ErrorCode error) const noexcept {
        WarnAbilityScript(type, function, error);
    }

    bool Check(const Result<void>& result) const noexcept {
        if (!result) {
            Warn(result.Error());
        }

        return result.IsOk();
    }

    // 오류면 0이다.
    int32 Count(const Result<uint32>& result) const noexcept {
        if (!result) {
            Warn(result.Error());
            return 0;
        }

        return static_cast<int32>(result.Value());
    }

    // 오류면 비었다.
    template <class T>
    Optional<T> Value(const Result<T>& result) const noexcept {
        if (!result) {
            Warn(result.Error());
            return {};
        }

        return Optional<T>(result.Value());
    }

    // 오류면 null이다.
    template <class T>
    WeakObjectRef<T> Object(const Result<WeakObjectRef<T>>& result) const noexcept {
        if (!result) {
            Warn(result.Error());
            return {};
        }

        return result.Value();
    }

    StringView type;
    StringView function;
};

} // namespace rocks::detail
