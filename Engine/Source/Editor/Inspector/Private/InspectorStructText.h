#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// struct 행 복사 글자의 성분 수 상한이다(벡터 넷 — Vec4·quaternion 멤버).
inline constexpr usize InspectorMaxTextComponents = 4;

// struct 행 복사 글자의 성분 하나다(Docs/Design/RocksStrata 29장 ST6d2c1). name은 키("X"·"Pitch"),
// alias는 짧은 키(비면 없음 — Rotator "P"·"Y"·"R", UE 붙여넣기 바꿈 규칙)다. 키는 대소문자
// 무관이다.
struct InspectorTextComponent {
    StringView name{};
    StringView alias{};
};

// struct 행 붙여넣기 글자의 문제다(None이면 읽었다 — 그 밖은 Warning 이유).
enum class InspectorStructTextIssue : uint8 {
    None,
    // 항목이 "키=값" 모양이 아니다(빈 글자·빈 키·빈 값 포함).
    Malformed,
    UnknownKey,
    DuplicateKey,
    MissingKey,
};

// 문제 이름이다(로그용 영어 — "MissingKey" 등).
StringView InspectorStructTextIssueName(InspectorStructTextIssue issue) noexcept;

// out 끝에 "(name=value,...)"를 붙인다(UE ComponentTransformDetails 복사 글자 모양 — 값 글자는
// 호출자가 만든다). 오류: names·values 수가 다르거나 비었으면 InvalidArgument, 할당 실패.
//
// 사용 예:
//   const StringView names[] = {"X", "Y", "Z"};
//   const StringView values[] = {"1", "2.5", "-3"};
//   (void)FormatInspectorStructText(names, values, text);   // "(X=1,Y=2.5,Z=-3)"
Result<void> FormatInspectorStructText(Span<const StringView> names, Span<const StringView> values,
                                       String& out) noexcept;

// text를 읽어 values[i]에 components[i]의 값 글자(text 안 view, 앞뒤 공백 뺌)를 둔다(UE
// InitFromString처럼 키 순서 무관). 둘레 괄호 한 쌍은 있어도 없어도 되고, 항목 구분은 쉼표가
// 있으면 쉼표, 없으면 ASCII 공백이다(UE ToString "X=1 Y=2 Z=3"도 받는다). 모든 성분이 한 번씩
// 있어야 한다. 결과는 문제다(None이 아니면 values는 일부만 찼을 수 있다). 오류: components·values
// 수가 다르거나 비었거나 InspectorMaxTextComponents를 넘으면
// InvalidArgument.
Result<InspectorStructTextIssue>
ParseInspectorStructText(StringView text, Span<const InspectorTextComponent> components,
                         Span<StringView> values) noexcept;

} // namespace rocks::editor
