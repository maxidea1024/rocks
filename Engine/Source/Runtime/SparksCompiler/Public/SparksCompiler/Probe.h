#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <SparksCompiler/Source.h>

// 디버거가 멈춘 자리에서 계산할 식을 원문에 넣는다(Docs/Design/SparksDebugger.ko.md 6.3절 DB-D15).
// 넣은 원문을 컴파일하면 식은 그 자리의 이름·타입·좁힘을 그대로 본다.
//
// 사용 예(`Health < 10`을 12번 줄 5번째 열의 문장 앞에서 계산):
//   ProbeSource probe(allocator);
//   StringBuilder<256> reason(allocator);
//   if (!InsertProbe(allocator, text, SourceLocation{12, 5}, "Health < 10", probe, reason)) {
//       return Show(reason.View());        // 식이 틀렸거나 문장이 없는 자리다
//   }
//   // probe.text를 그 모듈의 원문으로 하는 컴파일을 만들고
//   compilation.SetProbe(module, probe.position, ProbeKind::Condition);
//   compilation.Check(diagnostics);
//   const BytecodeModule* code = compilation.ProbeBytecode(); // 진단이 있으면 nullptr

namespace rocks::sparks {

struct ProbeSource {
    explicit ProbeSource(Allocator& allocator) noexcept : text(allocator) {
    }

    String text;         // 식 문장을 넣은 원문
    uint32 position = 0; // 그 문장의 첫 byte
    uint32 begin = 0;    // 식의 첫 byte
    uint32 end = 0;      // 식의 끝 byte 다음
};

// source에서 location을 담은 문장 앞에 식 expression을 넣은 원문을 out에 둔다. location은 멈춘
// 문장이나 호출의 줄·열이다(블록의 닫는 `}`면 그 앞에 넣는다). 실패: 원문이나 식에 구문 오류가
// 있거나, 식 하나가 아니거나, 문장이 없는 자리(필드 초기값)면 InvalidArgument이고 까닭 한 줄을
// reason에 붙인다. 할당 실패는 그 오류다.
ROCKS_SPARKSCOMPILER_API Result<void> InsertProbe(Allocator& allocator, StringView source,
                                                  SourceLocation location, StringView expression,
                                                  ProbeSource& out,
                                                  StringBuilderBase& reason) noexcept;

} // namespace rocks::sparks
