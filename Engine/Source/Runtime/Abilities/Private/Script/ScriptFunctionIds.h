#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/FunctionCall.h>
#include <Object/TypeRegistry.h>

namespace rocks::detail {

// 엔진 클래스 하나의 Receive 함수들의 ID다. Function은 함수를 하나씩 이름 짓고 Count로 끝나는
// enum이다. 이름으로 찾는 일은 느리므로 World마다 한 번 찾아 둔다.
template <class Function>
class ScriptFunctionIds {
public:
    static constexpr usize FunctionCount = static_cast<usize>(Function::Count);

    const Guid& Id(Function function) const noexcept {
        return ids_[static_cast<usize>(function)];
    }

protected:
    // names는 Function의 순서다. 오류: type의 함수가 등록되지 않았으면 NotFound.
    Result<void> FindAll(TypeRegistry& types, TypeId type,
                         const StringView (&names)[FunctionCount]) noexcept {
        for (usize index = 0; index < FunctionCount; ++index) {
            const auto found = types.FindFunctionByName(type, names[index]);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            ids_[index] = found.Value().Schema().id;
        }

        return Result<void>::Success();
    }

private:
    Guid ids_[FunctionCount]{};
};

} // namespace rocks::detail
