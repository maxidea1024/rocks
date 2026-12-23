#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksCompiler/SyntaxTree.h>

// 스크립트 파일 하나의 `Loc` 호출을 구문만으로 모은다(Docs/Design/Localization 7.3절 "LZ6 구현
// 규칙").
//
// 언제 쓰나: 번역 원문을 모으는 도구(text-sync·text-check)가 쓴다. 이름·타입 검사를 하지 않으므로
// 엔진 binding schema(빌드 출력) 없이 돈다. `Loc`은 예약 이름(S0307)이라 스크립트가 다시 선언할 수
// 없으므로 구문만 보아도 문구를 빠뜨리지 않는다. 다만 C++ 기반 클래스가 `Loc`이라는 멤버를
// 노출하면 파생 클래스 안의 `Loc(...)`은 그 멤버를 부르는데, 여기서는 가리지 못하고 함께 모은다.
// 검사를 마친 컴파일에서 문구를 읽을 때는 Compilation::LocTextAt을 쓴다.
//
// 사용 예:
//   SyntaxTree tree(allocator);
//   auto parsed = ParseFile(sources, id, diagnostics, tree);
//   Array<LocCall> calls(allocator);
//   if (parsed && diagnostics.IsEmpty()) {
//       auto collected = CollectLocCalls(allocator, sources, tree, diagnostics, calls);
//       // call.key.View(), call.source.View(), 위치는 sources.Get(id).Locate(call.span.begin)
//   }

namespace rocks::sparks {

// `Loc(...)` 호출 하나다. 문자열은 escape를 푼 값이고 키 문법·서식 문법은 검사하지 않는다(쓰는
// 쪽이 본다). 범위는 원문의 그 값(따옴표 포함)이다.
struct LocCall {
    explicit LocCall(Allocator& allocator) noexcept;

    SourceSpan span; // `Loc(...)` 식 전체
    String key;
    SourceSpan keySpan;
    String source;
    SourceSpan sourceSpan;
    // `Note:` 값이다. 없으면 비어 있고 hasNote가 거짓이다.
    String note;
    SourceSpan noteSpan;
    bool hasNote = false;
    // `MaxChars:` 값이다. 없으면 0이다.
    uint32 maxChars = 0;
    SourceSpan maxCharsSpan;
};

// tree의 `Loc(...)` 호출을 원문에 나온 순서로 out에 담는다(out을 먼저 비운다). 다른 `Loc`의 인자
// 안도 본다(바깥 호출이 먼저다). `x.Loc(...)` 같은 멤버 호출은 아니다.
//
// tree는 sources의 파일을 구문 진단 없이 분석한 것이어야 한다(진단이 있는 트리는 복구한 모양이라
// 값이 틀릴 수 있다).
//
// 읽을 수 없는 꼴은 diagnostics에 호출마다 처음 하나만 붙이고 그 호출은 out에 넣지 않는다: 인자 둘
// 미만 S0403, 키·원문이 이름 없는 보간 없는 문자열 리터럴이 아님 S0424, `Note`·`MaxChars`를 두 번
// S0404, `Note`가 보간 없는 문자열 리터럴이 아니거나 `MaxChars`가 1–4096(MaxTextLiteralBytes)의
// 정수 리터럴이 아님 S0430. 그 밖의 인자는 보지 않는다(컴파일이 원문과 대조한다).
//
// allocator는 out의 문자열과 임시 목록에 쓴다(out보다 오래 산다). 실패: 분석하지 않은 트리
// (Root() == NoNode)는 InvalidArgument, 할당 실패는 그 오류(out·diagnostics는 부분 결과다).
ROCKS_SPARKSCOMPILER_API Result<void>
CollectLocCalls(Allocator& allocator, const SourceSet& sources, const SyntaxTree& tree,
                DiagnosticList& diagnostics, Array<LocCall>& out) noexcept;

} // namespace rocks::sparks
