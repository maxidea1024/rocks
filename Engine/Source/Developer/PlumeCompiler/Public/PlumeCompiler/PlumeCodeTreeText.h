#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <PlumeCompiler/PlumeCodeTree.h>

// Plume 코드 구문 나무의 글이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d3). 시험 golden과 편집기 진단 보기(PU19)가 쓴다.
//
// 꼴: 마디 하나가 한 줄이고(끝 '\n') 깊이마다 두 칸 들여 쓴다. 줄은
// `종류[ 연산 기호][ "text"][ literal 0xHHHHHHHH] @줄:열`이다. text는 이름·타입·함수 마디만
// 쓰고(수 마디는 literal) '"'·'\\'는 앞에 '\\'다. 결함이 있으면 한 줄
// `error 코드번호 "subject" @줄:열`이다.
//
//   Body @1:1
//     Assign = @1:1
//       Name "x" @1:1
//       Binary + @1:5
//         IntLiteral literal 0x00000001 @1:5
//         FloatLiteral literal 0x40000000 @1:9
//
// 사용 예:
//   StringBuilder<> text(allocator);
//   auto written = WritePlumeCodeTreeText(tree, text);
//
// 오류: out의 할당 실패·용량 초과. 실패하면 out에 쓰다 만 내용이 남는다.
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<void> WritePlumeCodeTreeText(const PlumeCodeTree& tree,
                                                            StringBuilderBase& out) noexcept;

} // namespace rocks
