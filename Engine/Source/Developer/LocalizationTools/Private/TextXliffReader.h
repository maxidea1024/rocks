#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

#include "TextImportFile.h"

// 번역 XLIFF 1.2 읽기다(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — XLIFF 읽기).
// text-export `--format=xliff`가 쓴 꼴(TextXliffFormat.h)과 번역 도구가 다시 저장한 꼴을 가져오기
// 항목 목록(TextImportFile)으로 읽는다. 모듈 안에서만 쓴다.
namespace rocks {

// 읽기 오류다. line이 0이면 파일 전체 오류(`<파일>: error: …`), 아니면 자리(1부터 — 열은 줄 첫
// byte부터 센 byte)다. message는 영어다.
struct TextXliffReadError {
    explicit TextXliffReadError(Allocator& allocator) noexcept : message(allocator) {
    }

    uint32 line = 0;
    uint32 column = 0;
    String message;
};

// bytes를 Core XML(TryParseXml — BOM·UTF-8·문법)로 읽어 out(비어 있어야 한다 — 아니면 계약
// 위반(Fatal))에 채운다. 차례:
//   1. XML 문법 오류는 Core 읽기의 자리와 메시지다.
//   2. 파일 오류: 루트가 XLIFF 1.2 네임스페이스의 `xliff`이고 version="1.2"인지, `<file>`이
//      하나인지, source-language가 en인지, `<file>` 자식이 `header`·`body`뿐인지(아니면 그 자리),
//      `<body>`가 하나인지.
//   3. `<body>` 아래(`<group>` 안 포함): `group`·`trans-unit`이 아닌 요소와 공백이 아닌 글자는 그
//      자리의 오류다. `<group>` 안의 메타 요소(note·context-group·count-group·prop-group)는
//      넘어간다.
//   4. trans-unit마다 항목 하나(문서 순): id 속성이 키, rocks:base는 꼴이 맞을 때만 보조 지문,
//      `<source>`·`<target>`은 자식 글자와 `<mrk>` 안 글자를 이은 값, `<target state>`는 state다.
//      source·target 수나 안쪽 요소의 문제는 항목의 problem에 적는다(판정 2가 거부한다).
// out.language·exportId는 `<file>`의 target-language·rocks:export-id다(언어 비교와 id 꼴 확인은
// text-import 머리 확인 몫). 오류면 거짓이고 error를 채운다(out은 쓰다 만 상태일 수 있다 —
// 버린다). 오류: 할당 실패.
//
// 사용 예:
//   TextImportFile file(allocator);
//   TextXliffReadError error(allocator);
//   auto read = ReadTextXliff(bytes, file, error);
//   if (read && !read.Value()) { /* error.line:error.column: error.message */ }
Result<bool> ReadTextXliff(StringView bytes, TextImportFile& out,
                           TextXliffReadError& error) noexcept;

} // namespace rocks
