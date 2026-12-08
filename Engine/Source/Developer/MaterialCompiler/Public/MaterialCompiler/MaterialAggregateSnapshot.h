#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialAggregateAttributeType.h>

// 번역 입력의 사용자 aggregate snapshot이다(Docs/Design/MaterialSystem 19.4.2절, 6.12절 개정 88 —
// Aggregate 노드 UserDefined). 에셋 객체(MaterialAggregate) 대신 표시 이름과 칸 목록만 본다.
// 쿠킹·에디터가 에셋에서 채운다.
//
// 사용 예:
//   const MaterialAggregateSnapshotAttribute attributes[] = {
//       {"Roughness", MaterialAggregateAttributeType::Float1, Guid{}, {0.5f, 0.0f, 0.0f, 0.0f}}};
//   MaterialAggregateSnapshot snapshot{"MA_Wet", attributes};
//
// 수명: 가리키는 문자열·목록은 번역이 끝날 때까지 살아 있고 바뀌지 않아야 한다.
namespace rocks::material {

// 칸 기본값의 성분 수다(MaterialAggregateAttribute::defaultValue Vec4 — UE FVector4f).
inline constexpr usize MaterialAggregateDefaultComponents = 4;

struct MaterialAggregateSnapshotAttribute {
    // 칸 이름이다(UTF-8, Aggregate 노드 핀 이름과 byte로 비교한다 — UE 대소문자 구분).
    StringView name;
    MaterialAggregateAttributeType type = MaterialAggregateAttributeType::Float4;
    // type이 Aggregate일 때 중첩 aggregate의 에셋 id다(아니면 무시한다 — null이면 번역 오류).
    Guid aggregate{};
    // 칸 기본값이다(MaterialAggregateAttribute::defaultValue x·y·z·w).
    float defaultValue[MaterialAggregateDefaultComponents] = {};
};

struct MaterialAggregateSnapshot {
    // 진단에 쓰는 영어 표시 이름이다(UE Aggregate->GetName()).
    StringView name;
    // 칸 목록이다(순서가 칸 번호다).
    Span<const MaterialAggregateSnapshotAttribute> attributes;
};

} // namespace rocks::material
