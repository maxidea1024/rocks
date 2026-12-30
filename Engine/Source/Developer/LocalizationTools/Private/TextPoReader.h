#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <TextCatalog/CatalogFiles.h>

#include "TextImportFile.h"

// PO 파일 읽기다(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — text-import의 PO 읽기). 항목의
// msgctxt·msgid·msgstr과 가져오기가 보는 표지(`#, fuzzy`, `#. rocks-base: `)만 읽어 가져오기 항목
// 목록(TextImportFile)에 넣고 나머지 주석은 버린다. 모듈 안에서만 쓴다.
namespace rocks {

// 문법 오류의 자리(1부터 — 열은 줄 첫 byte부터 센 byte, 파일 첫 BOM 뒤)와 영어 메시지(정적
// 문자열)다.
struct TextPoSyntaxError {
    uint32 line = 0;
    uint32 column = 0;
    StringView message;
};

// bytes(UTF-8 — 첫 BOM은 건너뛴다, 줄 끝 LF·CRLF)를 out(비어 있어야 한다 — 아니면 계약
// 위반(Fatal))에 읽는다. 문법 오류(차례·키워드·문자열·이스케이프, 풀어낸 msgctxt·msgid·msgstr이
// 잘못된 UTF-8이거나 NUL을 담음, 머리 둘)면 거짓이고 error를 채운다(out은 쓰지 않는다).
// 오류: 할당 실패.
//
// 사용 예:
//   TextImportFile po(allocator);
//   TextPoSyntaxError error;
//   auto read = ReadTextPo(bytes, po, error);
//   if (read && !read.Value()) { /* error.line:error.column: error.message */ }
Result<bool> ReadTextPo(StringView bytes, TextImportFile& out, TextPoSyntaxError& error) noexcept;

// 머리 값(`Name: value\n` 줄들)에서 name 필드(ASCII 대소문자 무시)의 값(앞뒤 공백 뗀 것)을 찾는다.
// 없으면 거짓이다.
bool FindTextPoHeaderField(StringView header, StringView name, StringView& value) noexcept;

// 보조 지문 값(`<16 hex> <8 hex 또는 ->` — `#. rocks-base: ` 뒤)을 읽는다. revision은 원문
// revision, hasText는 번역문이 있었는지(`-`면 거짓), hash는 그 번역문 해시다. 꼴이 아니면 거짓이고
// 출력은 그대로다.
bool ParseTextPoBase(StringView value, uint64& revision, TextAcceptance& hash,
                     bool& hasText) noexcept;

} // namespace rocks
