#pragma once

#include <Ai/Blackboard/BlackboardKeyFilter.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// 값 또는 key 공용 규칙이다(UE ValueOrBBKey.cpp의 FBlackboard 도우미·PreSave 검사 — Docs/Design/
// AiRuntime 8.2절).
namespace rocks {

class BlackboardComponent;
class BtBuildContext;

namespace value_or_key {

// 수 설명 임시 글자 크기(byte)다(벡터 셋을 담는다).
inline constexpr usize NumberTextBytes = 160;

// Float 상수가 0인지 보는 폭이다(UE IsNearlyEqual 기본 SMALL_NUMBER).
inline constexpr float NearlyZero = 1.e-8f;

// key 이름을 filter에 맞게 트리 blackboard에서 푼다(8.2절). key가 None이면 out은 무효이고 참이다.
// 트리 blackboard가 없거나 key가 없거나 종류가 맞지 않으면 Warning 로그 뒤 out은 무효이고 거짓이다.
bool ResolveValueKey(const BtBuildContext& context, Name key, const BlackboardKeyFilter& filter,
                     StringView property, BlackboardKey& out) noexcept;

// blackboard가 있고 key 번호가 있고 그 key가 kind인지다(UE TryGetBlackboardKeyValue의 형식 검사).
bool CanReadValueKey(const BlackboardComponent* blackboard, BlackboardKey key,
                     BlackboardKeyKind kind) noexcept;

// `Key: {이름}`을 out 끝에 붙인다(UE ToStringKeyName).
Result<void> AppendKeyDescription(const BtBuildContext& context, Name key, String& out) noexcept;

// 상수 설명이다: Name 원문, enum 열거자 이름(형식이 없으면 `Invalid Enum`), 타입 이름(0이면
// `None`).
Result<void> AppendNameConstant(const BtBuildContext& context, Name value, String& out) noexcept;
Result<void> AppendEnumConstant(const BtBuildContext& context, const Guid& enumType, uint8 value,
                                String& out) noexcept;
Result<void> AppendTypeConstant(const BtBuildContext& context, const Guid& type,
                                String& out) noexcept;

// 형식 문자열로 수를 out 끝에 붙인다.
template <class... Args>
Result<void> AppendFormatted(String& out, StringView format, const Args&... args) noexcept {
    char storage[NumberTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    auto formatted = text.TryAppendFormat(format, args...);
    if (!formatted) {
        return formatted;
    }

    return out.TryAppend(text.View());
}

} // namespace value_or_key

} // namespace rocks
