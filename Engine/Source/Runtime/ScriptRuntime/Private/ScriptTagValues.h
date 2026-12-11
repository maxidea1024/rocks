#pragma once

#include <Base/Types.h>
#include <Meta/TypeSchema.h>

// 엔진 태그 저장 값(tags::Tag·tags::TagSet)의 VM 대응 판정이다(Docs/Design/ScriptRuntime/
// 18-EI5a.ko.md 22.5절 a2-D1·a2-D2). 두 타입은 엔진 struct 배치(`st`) 대신 언어 값으로 오간다:
// 최상위 Tag는 `?<n>`(Scalar 2 — 있음 표지·이름 번호), TagSet은 `zb1`(Buf 1 — VM TagSet 버퍼).
namespace rocks::script_tags {

enum class TagValueKind : uint8 {
    None,
    Tag,
    TagSet
};

// 최상위 `Tag?`의 Scalar slot 수다(있음 표지·이름 번호).
inline constexpr usize TagSlots = 2;

// 값 형식이 태그 저장 값 struct면 그 종류, 아니면 None이다.
TagValueKind TagValueOf(const ValueType& type) noexcept;

} // namespace rocks::script_tags
