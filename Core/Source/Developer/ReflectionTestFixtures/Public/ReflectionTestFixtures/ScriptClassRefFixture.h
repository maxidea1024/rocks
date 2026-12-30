#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/Object.h>
#include <ReflectionTestFixtures/FunctionFixture.h>

namespace rocks::reflection_fixture {

// Sparks `Class<T>` 경계 fixture다(Docs/Design/ScriptRuntime/23-EI5g.ko.md 27.9절 g4c1 — 엔진
// ClassRef 필드·원소·struct 멤버의 GETF·SETF, native ClassRef 인자·반환). kind는 스크립트가 읽고
// 쓰는 필드(`Class<CallTarget>?`), kinds는 원소 `Class<CallTarget>`, slot은 ClassRef 멤버를 담은
// struct다. kindSet·counts는 Set 원소·Map 키 ClassRef다(27.11절 g4d-D4 — `Set<Class<T>>`·
// `Map<Class<T>, int32>`).
ROCKS_STRUCT(ScriptType)
struct ScriptClassSlot {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptWritable) ClassRef<CallTarget> kind;
    ROCKS_PROPERTY(ScriptWritable) int32 count = 0;
};

ROCKS_CLASS(ScriptType)
class ClassRefTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ClassRefTarget(Allocator& allocator) noexcept
        : kinds(allocator), kindSet(allocator), counts(allocator) {
    }

    ROCKS_PROPERTY(ScriptWritable) ClassRef<CallTarget> kind;
    ROCKS_PROPERTY(ScriptWritable) Array<ClassRef<CallTarget>> kinds;
    ROCKS_PROPERTY(ScriptWritable) ScriptClassSlot slot;
    ROCKS_PROPERTY(ScriptWritable) OrderedSet<ClassRef<CallTarget>> kindSet;
    ROCKS_PROPERTY(ScriptWritable) OrderedMap<ClassRef<CallTarget>, int32> counts;

    // index번째 원소다(범위 밖이면 null — 스크립트에는 없음).
    ROCKS_FUNCTION(Pure, ScriptCallable) ClassRef<CallTarget> Pick(int32 index) const noexcept {
        return index >= 0 && usize(index) < kinds.Size() ? kinds[usize(index)]
                                                         : ClassRef<CallTarget>();
    }

    // value가 kind와 같은지다(null끼리도 같다). at은 값 매개변수가 첫 자리가 아니게 둔다
    // (첫 ClassRef 매개변수는 generic 타입 인자다 — SparksBinding B14).
    ROCKS_FUNCTION(Pure, ScriptCallable)
    bool Matches(int32 at, ClassRef<CallTarget> value) const noexcept {
        static_cast<void>(at);
        return value == kind;
    }
};

} // namespace rocks::reflection_fixture
