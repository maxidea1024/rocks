#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <ReflectionTestFixtures/ScriptStructFixture.h>

// 엔진 Optional 필드·매개변수·반환 fixture다(Docs/Design/ScriptRuntime/README.ko.md 12절 EI2f5e —
// Sparks host의 `T?` 대응). 모든 필드는 unset으로 시작한다.
namespace rocks::reflection_fixture {

ROCKS_CLASS(ScriptType)
class OptionalTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY(Notify, ScriptWritable) Optional<int32> count;
    ROCKS_PROPERTY(Notify, ScriptWritable) Optional<float> ratio;
    ROCKS_PROPERTY(Notify, ScriptWritable) Optional<String> label;
    ROCKS_PROPERTY(Notify, ScriptWritable) Optional<Vec3> offset;
    ROCKS_PROPERTY(Notify, ScriptWritable) Optional<ScriptInner> inner;

    // value의 두 배다(없으면 없음). 부를 때마다 calls가 1 오른다(파괴 지연 건너뜀 시험).
    ROCKS_FUNCTION(ScriptCallable) Optional<int32> Twice(Optional<int32> value) noexcept {
        ++calls;
        if (!value.HasValue()) {
            return Optional<int32>();
        }

        return Optional<int32>(value.Value() * 2);
    }

    ROCKS_NATIVE() int32 calls = 0;
};

} // namespace rocks::reflection_fixture
