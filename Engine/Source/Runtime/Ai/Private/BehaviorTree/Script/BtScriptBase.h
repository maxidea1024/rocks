#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 스크립트 기반 클래스 하나의 서술이다(BtScriptTask·BtScriptDecorator·BtScriptService —
// Docs/Design/AiRuntime 14.4절). functions는 재정의 가능 함수 이름이고 순서가 함수 번호다. 일반
// 버전 바로 뒤가 그 AI 버전이다. 글과 목록은 정적 저장이다.
struct BtScriptBase {
    StringView name;
    TypeId type;
    Span<const StringView> functions;
};

} // namespace rocks
