#pragma once

#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

// 엔진 struct 필드·기본값 fixture다(Docs/Design/ScriptRuntime/README.ko.md 12절 EI2f5 — Sparks
// host의 엔진 struct 배치·NEWS 기본값·필드 읽기·쓰기). 기본값이 0이 아닌 멤버(수·수학
// 미러·문자열·중첩 struct)를 두어 host가 schema 기본값을 채우는지 값으로 가린다.
namespace rocks::reflection_fixture {

// 중첩 struct다(기본값 depth 7, tag "inner").
ROCKS_STRUCT(ScriptType)
struct ScriptInner {
    ROCKS_GENERATED_BODY()

    explicit ScriptInner(Allocator& allocator) noexcept : tag(allocator) {
        static_cast<void>(tag.TryAssign("inner"));
    }

    ROCKS_PROPERTY(ScriptWritable) int32 depth = 7;
    ROCKS_PROPERTY(ScriptWritable, ScriptName = "TagText") String tag;
};

class StructTarget;

// 멤버 종류마다 하나씩 담은 struct다(기본값 count 3, weight 0.5, offset (1, 2, 3), label "point").
// note는 Sparks에 보이지 않지만 값은 지나가는 멤버(Name — ScriptRuntime 39절)다.
ROCKS_STRUCT(ScriptType)
struct ScriptPoint {
    ROCKS_GENERATED_BODY()

    explicit ScriptPoint(Allocator& allocator) noexcept : label(allocator), inner(allocator) {
        static_cast<void>(label.TryAssign("point"));
    }

    ROCKS_PROPERTY(ScriptWritable) int32 count = 3;
    ROCKS_PROPERTY(ScriptWritable) float weight = 0.5f;
    ROCKS_PROPERTY(ScriptWritable) Vec3 offset { 1.0f, 2.0f, 3.0f };
    ROCKS_PROPERTY(ScriptWritable) String label;
    ROCKS_PROPERTY(ScriptWritable) WeakObjectRef<StructTarget> owner;
    ROCKS_PROPERTY(ScriptWritable) ScriptInner inner;
    ROCKS_PROPERTY() Name note;
    // 단일 값 내부 Optional 멤버다(12절 EI2f5e2 — 기본 unset).
    ROCKS_PROPERTY(ScriptWritable) Optional<int32> limit;
    ROCKS_PROPERTY(ScriptWritable) Optional<String> alias;
};

// ScriptPoint 필드와 struct 매개변수·반환 함수(12절 EI2f5d)를 가진 클래스다.
ROCKS_CLASS(ScriptType)
class StructTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit StructTarget(Allocator& allocator) noexcept
        : point(allocator), allocator_(&allocator) {
    }

    ROCKS_PROPERTY(Notify, ScriptWritable) ScriptPoint point;

    // value의 count와 inner.depth의 합이다.
    ROCKS_FUNCTION(ScriptCallable) int32 Sum(const ScriptPoint& value) const noexcept {
        return value.count + value.inner.depth;
    }

    // count와 label "made"를 담은 기본 struct다. 부를 때마다 calls가 1 오른다.
    ROCKS_FUNCTION(ScriptCallable) ScriptPoint Make(int32 count) noexcept {
        ++calls;
        ScriptPoint made(*allocator_);
        made.count = count;
        static_cast<void>(made.label.TryAssign("made"));
        return made;
    }

    // count가 음수면 NotFound, 아니면 Make와 같다.
    ROCKS_FUNCTION(ScriptCallable) Result<ScriptPoint> MakeChecked(int32 count) noexcept {
        if (count < 0) {
            return Result<ScriptPoint>::Failure(ErrorCode::NotFound);
        }

        return Result<ScriptPoint>::Success(Make(count));
    }

    ROCKS_NATIVE() int32 calls = 0;

private:
    ROCKS_NATIVE() Allocator* allocator_;
};

// 강한 참조 멤버를 담은 struct다(12절 EI2f5f — 상자로 분리할 수 없어 멤버마다 쓴다).
ROCKS_STRUCT(ScriptType)
struct ScriptLink {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptWritable) ObjectRef<StructTarget> target;
    ROCKS_PROPERTY(ScriptWritable) int32 count = 0;
};

// ScriptLink 필드를 가진 클래스다.
ROCKS_CLASS(ScriptType)
class LinkTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY(Notify, ScriptWritable) ScriptLink link;
};

// 수학 Optional 멤버(좁은 미러 Vec3 — 기본 unset)를 담은 struct다(ScriptRuntime 23장 27.3절
// EI5g1 — host 배치가 모든 멤버를 덮는다).
ROCKS_STRUCT(ScriptType)
struct ScriptMarker {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptWritable) Optional<Vec3> spot;
    ROCKS_PROPERTY(ScriptWritable) int32 count = 1;
};

// Sparks에 칸이 없는 멤버(Guid)를 담은 struct다. 스크립트 필드로 쓰면 값이 사라지므로 등록이
// 거부한다.
ROCKS_STRUCT(ScriptType)
struct ScriptSealed {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptWritable) int32 count = 0;
    ROCKS_PROPERTY() Guid token;
};

} // namespace rocks::reflection_fixture
