#pragma once

#include "AttributeScriptFunctions.h"

#include <Abilities/AttributeExecution.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/AttributeStackRule.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ScriptProxy.h>

namespace rocks {

class AttributeSet;

namespace detail {

struct AttributeNode;
struct AttributeSetRecord;

// 묶음의 hook을 Sparks의 Receive 함수에 넘긴다(Docs/Design/Abilities 9.6절). AttributeSet의 가상
// 함수의 기본 본문이 부른다. record가 null이거나 Sparks 클래스의 것이 아니면 재정의한 함수가 없는
// 것과 같다.
struct AttributeScript {
    // function은 ClampBase나 ClampCurrent다. 재정의하지 않았거나 답하지 못하면 value다.
    static float Clamp(const AttributeSet& set, AttributeSetRecord* record,
                       AttributeScriptFunction function, const AttributeKey& attribute,
                       float value) noexcept;

    // function은 BaseChanged나 CurrentChanged다.
    static void TellChanged(AttributeSet& set, AttributeSetRecord* record,
                            AttributeScriptFunction function, const AttributeKey& attribute,
                            float old, float now) noexcept;

    // 허락하면 이어서 크기를 묻는다. 둘 가운데 하나라도 답하지 못하면 거짓이다.
    static bool CanExecute(AttributeSet& set, AttributeSetRecord* record,
                           AttributeExecution& execution) noexcept;
    static void TellExecuted(AttributeSet& set, AttributeSetRecord* record,
                             const AttributeExecution& execution) noexcept;

    // 재정의하지 않았거나 답하지 못하면 All이다.
    static AttributeStackRule StackRule(const AttributeSet& set, AttributeSetRecord* record,
                                        const AttributeKey& attribute) noexcept;

    // 스크립트의 function이 이름으로 가리킨 묶음의 수치다. 없으면 Warning을 남기고 null이다.
    static const AttributeNode* Find(AttributeSetRecord* record, StringView function,
                                     StringView name) noexcept;
    static AttributeRef RefTo(const AttributeNode& node) noexcept;

private:
    // 곧 부를 것이면 다시 읽은 클래스에 record를 맞춘다.
    static bool Overrides(const AttributeSet& set, AttributeSetRecord* record,
                          AttributeScriptFunction function) noexcept;
    // 답하지 못한 까닭과 그래서 어떻게 되는지를 묶음의 함수마다 한 번 남긴다.
    static void ReportAnswer(AttributeSetRecord& record, AttributeScriptFunction function,
                             ErrorCode error, StringView consequence) noexcept;
    // 부른 결과에서 답을 꺼낸다. 답이 없으면 알리고 비었다.
    template <class T>
    static Optional<T> ReadAnswer(AttributeSetRecord& record, AttributeScriptFunction function,
                                  StringView consequence,
                                  const ScriptCallOutcome<Result<T>>& outcome) noexcept;
};

} // namespace detail
} // namespace rocks
