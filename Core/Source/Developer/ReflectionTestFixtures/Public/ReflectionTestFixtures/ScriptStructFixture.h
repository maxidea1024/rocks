#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

// 엔진 struct 필드·기본값 fixture다(Docs/Design/ScriptRuntime.ko.md 12절 EI2f5 — Sparks host의 엔진
// struct 배치·NEWS 기본값·필드 읽기·쓰기). 기본값이 0이 아닌 멤버(수·수학 미러·문자열·중첩
// struct)를 두어 host가 schema 기본값을 채우는지 값으로 가린다.
namespace rocks::reflection_fixture {

// 중첩 struct다(기본값 depth 7, tag "inner").
ROCKS_STRUCT()
struct ScriptInner {
    ROCKS_GENERATED_BODY()

    explicit ScriptInner(Allocator& allocator) noexcept : tag(allocator) {
        static_cast<void>(tag.TryAssign("inner"));
    }

    ROCKS_PROPERTY() int32 depth = 7;
    ROCKS_PROPERTY() String tag;
};

// 멤버 종류마다 하나씩 담은 struct다(기본값 count 3, weight 0.5, offset (1, 2, 3), label "point").
// note는 Sparks에 대응이 없는 멤버(Name — 배치에서 빠진다)다.
ROCKS_STRUCT()
struct ScriptPoint {
    ROCKS_GENERATED_BODY()

    explicit ScriptPoint(Allocator& allocator) noexcept : label(allocator), inner(allocator) {
        static_cast<void>(label.TryAssign("point"));
    }

    ROCKS_PROPERTY() int32 count = 3;
    ROCKS_PROPERTY() float weight = 0.5f;
    ROCKS_PROPERTY() Vec3 offset { 1.0f, 2.0f, 3.0f };
    ROCKS_PROPERTY() String label;
    ROCKS_PROPERTY() WeakObjectRef<Object> owner;
    ROCKS_PROPERTY() ScriptInner inner;
    ROCKS_PROPERTY() Name note;
};

// ScriptPoint 필드를 가진 클래스다.
ROCKS_CLASS()
class StructTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit StructTarget(Allocator& allocator) noexcept : point(allocator) {
    }

    ROCKS_PROPERTY(Notify) ScriptPoint point;
};

} // namespace rocks::reflection_fixture
