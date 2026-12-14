#pragma once

#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <ReflectionTestFixtures/ScriptStructFixture.h>

// 계산 속성 fixture다(Docs/Design/ScriptRuntime/README.ko.md 12절 EI2f7 — Sparks host가
// getter·setter 함수를 GETF·SETF로 부른다). 접근자는 지정자 없는 함수다(ScriptGetter·ScriptSetter는
// ScriptType 클래스만 쓴다 — 시험은 손으로 만든 schema에 computed·getter·setter를 둔다).
// setterCalls는 setter 호출 수다(같은 값도 부르는지, 파괴 지연 대상은 건너뛰는지).
namespace rocks::reflection_fixture {

// SetLevel이 실행 정지 분류 실패를 돌려주는 값이다(문맥 오류 — 계약 위반, 메모리 고갈 — 실행 실패).
inline constexpr int32 ComputedWrongContextLevel = -100;
inline constexpr int32 ComputedOutOfMemoryLevel = -200;

ROCKS_CLASS(ScriptType)
class ComputedTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ComputedTarget(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    // 쓰기 가능한 정수 속성이다(음수는 InvalidArgument로 거부하고 값을 둔다).
    ROCKS_FUNCTION(Pure, ScriptGetter = "Level") int32 GetLevel() const noexcept {
        return level;
    }

    ROCKS_FUNCTION(ScriptSetter = "Level") Result<void> SetLevel(int32 value) noexcept {
        ++setterCalls;
        if (value == ComputedWrongContextLevel) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        if (value == ComputedOutOfMemoryLevel) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (value < 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        level = value;
        return Result<void>::Success();
    }

    // 쓰기 가능한 수학 미러 속성이다(void setter).
    ROCKS_FUNCTION(Pure, ScriptGetter = "Spot") Vec3d GetSpot() const noexcept {
        return spot;
    }

    ROCKS_FUNCTION(ScriptSetter = "Spot") void SetSpot(const Vec3d& value) noexcept {
        ++setterCalls;
        spot = value;
    }

    // 읽기 전용 속성이다(level의 두 배).
    ROCKS_FUNCTION(Pure, ScriptGetter = "Doubled") int32 Doubled() const noexcept {
        return level * 2;
    }

    // 통지 대상 읽기 전용 속성이다(level의 십의 자리 — ScriptRuntime 18절 e1의 계산 속성 Changed,
    // 같은 십의 자리 안의 level 변경은 값이 같다). level을 바꾼 코드가 이 함수를 알린다.
    ROCKS_FUNCTION(Pure, Notify, ScriptGetter = "Rank") int32 Rank() const noexcept {
        return level / 10;
    }

    // 엔진 struct 속성이다(depth는 innerDepth, tag는 "computed").
    ROCKS_FUNCTION(Pure, ScriptGetter = "Nested") ScriptInner GetInner() const noexcept {
        ScriptInner made(*allocator_);
        made.depth = innerDepth;
        static_cast<void>(made.tag.TryAssign("computed"));
        return made;
    }

    ROCKS_FUNCTION(ScriptSetter = "Nested") void SetInner(const ScriptInner& value) noexcept {
        ++setterCalls;
        innerDepth = value.depth;
    }

    // Optional 속성이다.
    ROCKS_FUNCTION(Pure, ScriptGetter = "Maybe") Optional<int32> GetMaybe() const noexcept {
        return maybe;
    }

    ROCKS_FUNCTION(ScriptSetter = "Maybe") void SetMaybe(Optional<int32> value) noexcept {
        ++setterCalls;
        maybe = value;
    }

    // null 아님 객체 참조 속성이다(SparksBinding B32 개정 14 — ScriptNonNull getter, schema 타입
    // `ComputedTarget`). partner가 null이면 host가 읽기를 계약 위반으로 멈춘다.
    ROCKS_FUNCTION(Pure, ScriptGetter = "Partner", ScriptNonNull)
    WeakObjectRef<ComputedTarget> GetPartner() const noexcept {
        return WeakObjectRef<ComputedTarget>(partner);
    }

    // 묶기 거부 시험용이다: Pure가 아닌 const 함수, static·Result getter, 매개변수 형식이 다르거나
    // 둘인 setter, aggregate Optional getter.
    ROCKS_FUNCTION() int32 Impure() const noexcept {
        return level;
    }

    ROCKS_FUNCTION(Pure) static int32 StaticLevel() noexcept {
        return 0;
    }

    ROCKS_FUNCTION(Pure) Result<int32> CheckedLevel() const noexcept {
        return Result<int32>::Success(level);
    }

    ROCKS_FUNCTION() void SetRatio(float value) noexcept {
        ratio = value;
    }

    ROCKS_FUNCTION() void SetPair(int32 first, int32 second) noexcept {
        level = first + second;
    }

    ROCKS_FUNCTION(Pure) Optional<Vec3> GetMaybeSpot() const noexcept {
        return Optional<Vec3>();
    }

    // 함수가 아닌 ID(getter 자리에 필드 ID — 묶기 거부 시험)다.
    ROCKS_PROPERTY() int32 plain = 0;

    ROCKS_NATIVE() int32 level = 1;
    ROCKS_NATIVE() Vec3d spot { 1.0, 2.0, 3.0 };
    ROCKS_NATIVE() int32 innerDepth = 5;
    ROCKS_NATIVE() Optional<int32> maybe;
    ROCKS_NATIVE() float ratio = 0.0f;
    ROCKS_NATIVE() int32 setterCalls = 0;
    ROCKS_NATIVE() ObjectHandle partner;

private:
    ROCKS_NATIVE() Allocator* allocator_;
};

// 기반(ComputedTarget)의 getter와 다른 클래스에 선언된 setter(묶기 거부 시험)를 가진 파생이다.
ROCKS_CLASS()
class ComputedChild : public ComputedTarget {
    ROCKS_GENERATED_BODY()

public:
    explicit ComputedChild(Allocator& allocator) noexcept : ComputedTarget(allocator) {
    }

    ROCKS_FUNCTION() void SetChildLevel(int32 value) noexcept {
        level = value;
    }
};

} // namespace rocks::reflection_fixture
