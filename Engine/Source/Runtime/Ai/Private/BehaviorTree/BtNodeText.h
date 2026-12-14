#pragma once

#include "../Blackboard/BlackboardKeyRules.h"

#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>

// 표준 노드 설명 글자 도우미다(UE GetStaticDescription의 "%s: %s" 모양 — Docs/Design/AiRuntime
// 8.8절). decorator·task·service 실행 노드 파일들이 같이 쓴다.
namespace rocks::bt_text {

// 기반 설명(클래스 이름) 뒤에 `: {description}`을 붙인다(UE "%s: %s" Super::GetStaticDescription).
inline Result<void> AppendDecoratorDescription(const BtRuntimeNode& node, StringView description,
                                               String& out) noexcept {
    auto base = node.BtRuntimeNode::StaticDescription(out);
    if (!base) {
        return base;
    }

    auto separated = out.TryAppend(": ");
    if (!separated) {
        return separated;
    }

    return out.TryAppend(description);
}

// 글자 조각들을 차례로 out 끝에 붙인다(첫 실패에서 멈춘다).
template <class... Parts>
Result<void> AppendDecoratorTexts(String& out, const Parts&... parts) noexcept {
    Result<void> appended = Result<void>::Success();
    ((appended ? static_cast<void>(appended = out.TryAppend(StringView(parts)))
               : static_cast<void>(0)),
     ...);
    return appended;
}

// 선택자 key 이름 글자를 out 끝에 붙인다(UE SelectedKeyName.ToString()).
inline Result<void> AppendSelectorName(const BtBuildContext& context,
                                       const BlackboardKeySelector& selector,
                                       String& out) noexcept {
    return blackboard::AppendNameText(context.Assets().Names(), selector.selectedKeyName, out);
}

} // namespace rocks::bt_text
