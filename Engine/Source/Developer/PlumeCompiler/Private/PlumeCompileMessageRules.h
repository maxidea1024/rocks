#pragma once

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <PlumeCompiler/PlumeCompileMessage.h>

// 컴파일 메시지 공용 규칙이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e5). 모듈 밖에 보이지 않는다.
namespace rocks::detail {

// 같은 메시지인가: (code, node, pin, subject, line, column, emitter, role, callPath, detail,
// suggestion).
inline bool PlumeSameCompileMessage(const PlumeCompileMessage& left,
                                    const PlumeCompileMessage& right) noexcept {
    if (left.code != right.code || !(left.node == right.node) || left.pin != right.pin ||
        left.subject.View() != right.subject.View() || left.line != right.line ||
        left.column != right.column || !(left.emitter == right.emitter) ||
        left.role != right.role || left.callPath.Size() != right.callPath.Size() ||
        left.detail.View() != right.detail.View() ||
        left.suggestion.View() != right.suggestion.View()) {
        return false;
    }

    for (usize index = 0; index < left.callPath.Size(); ++index) {
        if (!(left.callPath[index] == right.callPath[index])) {
            return false;
        }
    }

    return true;
}

// from 사본을 to 끝에 더한다(원소 할당자는 to의 할당자다). false는 할당 실패뿐이다.
inline bool PlumeAppendCompileMessage(const PlumeCompileMessage& from,
                                      Array<PlumeCompileMessage>& to) noexcept {
    PlumeCompileMessage message(to.GetAllocator());
    message.severity = from.severity;
    message.code = from.code;
    message.node = from.node;
    message.pin = from.pin;
    message.line = from.line;
    message.column = from.column;
    message.emitter = from.emitter;
    message.role = from.role;
    return message.subject.TryAppend(from.subject.View()) &&
           message.callPath.TryAppend(from.callPath.View()) &&
           message.detail.TryAppend(from.detail.View()) &&
           message.suggestion.TryAppend(from.suggestion.View()) && to.TryPushBack(Move(message));
}

} // namespace rocks::detail
