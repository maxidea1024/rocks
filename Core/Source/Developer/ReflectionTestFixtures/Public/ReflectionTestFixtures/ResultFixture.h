#pragma once

#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <ReflectionTestFixtures/FunctionFixture.h>

namespace rocks::reflection_fixture {

// Result를 돌려주는 리플렉션 함수 fixture다(Docs/Design/ScriptRuntime/README.ko.md 12절 EI2f1 —
// Sparks host의 `R<T>` 묶기·호출). code 인자가 0이 아니면 그 ErrorCode로 실패한다(함수 자신의 실패
// — FunctionCall::FunctionError). 부를 때마다 hits가 1 오른다.
ROCKS_CLASS(ScriptType)
class ResultTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ResultTarget(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    ROCKS_PROPERTY() int32 hits = 0;

    // value의 절반이다. 홀수면 InvalidArgument다.
    ROCKS_FUNCTION(ScriptCallable) Result<int32> Half(int32 value) noexcept {
        ++hits;
        if (value % 2 != 0) {
            return Result<int32>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<int32>::Success(value / 2);
    }

    ROCKS_FUNCTION(ScriptCallable) Result<bool> Check(int32 code) noexcept {
        ++hits;
        if (code != 0) {
            return Result<bool>::Failure(static_cast<ErrorCode>(code));
        }

        return Result<bool>::Success(true);
    }

    ROCKS_FUNCTION(ScriptCallable) Result<float> Scale(float value) noexcept {
        ++hits;
        return Result<float>::Success(value * 0.5f);
    }

    ROCKS_FUNCTION(ScriptCallable) Result<CallMode> Mode(bool doubled) noexcept {
        ++hits;
        return Result<CallMode>::Success(doubled ? CallMode::Doubled : CallMode::Plain);
    }

    // value의 10진 글자다. 음수면 NotFound다.
    ROCKS_FUNCTION(ScriptCallable) Result<String> Describe(int32 value) noexcept {
        ++hits;
        if (value < 0) {
            return Result<String>::Failure(ErrorCode::NotFound);
        }

        String text(*allocator_);
        if (auto assigned = text.TryAssign(value == 0 ? StringView("zero") : StringView("many"));
            !assigned) {
            return Result<String>::Failure(assigned.Error());
        }

        return Result<String>::Success(Move(text));
    }

    ROCKS_FUNCTION(ScriptCallable) Result<void> Touch(int32 code) noexcept {
        ++hits;
        if (code != 0) {
            return Result<void>::Failure(static_cast<ErrorCode>(code));
        }

        return Result<void>::Success();
    }

private:
    ROCKS_NATIVE() Allocator* allocator_;
};

} // namespace rocks::reflection_fixture
