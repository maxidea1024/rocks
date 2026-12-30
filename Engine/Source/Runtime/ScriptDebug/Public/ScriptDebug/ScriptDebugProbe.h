#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/VmHost.h>
#include <SparksVm/VmDebugger.h>
#include <SparksVm/VmValueView.h>

namespace rocks {

// adapter가 컴파일해 보낸 식 하나다(Docs/Design/SparksDebugger.ko.md 6.3절). 결과가 이 모듈의 타입
// 표를 가리키므로, 결과를 보는 동안 옮기거나 놓지 않는다.
//
//   ScriptDebugProbe probe(allocator);
//   if (probe.Read(text, reason) && probe.Evaluate(debugger, 0, 0, value, reason)) { … }
class ScriptDebugProbe final {
public:
    explicit ScriptDebugProbe(Allocator& allocator) noexcept
        : allocator_(allocator), code_(allocator), link_(allocator) {
    }

    ScriptDebugProbe(const ScriptDebugProbe&) = delete;
    ScriptDebugProbe& operator=(const ScriptDebugProbe&) = delete;

    // Base64로 적은 `.sparkc`를 읽는다. 한 번만 부른다. 실패하면 까닭을 reason에 붙인다.
    Result<void> Read(StringView text, StringBuilderBase& reason) noexcept;

    // 그 frame의 모듈에 잇는다. 이미 이었고 모듈 구성이 그대로면 아무 일도 하지 않는다. 실패:
    // 이을 수 없으면(가져오는 선언이 바뀌었다) InvalidArgument이고 까닭을 reason에 붙인다.
    Result<void> Link(sparks::VmDebugger& debugger, uint32 stack, uint32 frame,
                      StringBuilderBase& reason) noexcept;

    // 멈춘 자리에서 계산해 value로 연다(먼저 Link한다). value의 버퍼는 debugger가 다음 식을
    // 계산하거나 이어 갈 때까지 유효하다. 실패하면 까닭을 reason에 붙인다.
    Result<void> Evaluate(sparks::VmDebugger& debugger, uint32 stack, uint32 frame,
                          sparks::VmValueView& value, StringBuilderBase& reason) noexcept;

private:
    Allocator& allocator_;
    sparks::BytecodeModule code_;
    sparks::VmLinkedModule link_;
    // 이은 frame의 모듈과 그때의 모듈 구성이다(nullptr이면 아직 잇지 않았다). 하나라도 다르면 다시
    // 잇는다: 놓은 모듈을 가리키지 않는다.
    const sparks::VmLinkedModule* target_ = nullptr;
    uint64 revision_ = 0;
};

} // namespace rocks
