#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <TextCatalog/CatalogFiles.h>

// PO 파일 읽기다(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — text-import의 PO 읽기). 항목의
// msgctxt·msgid·msgstr과 가져오기가 보는 표지(`#, fuzzy`, `#. rocks-base: `)만 읽고 나머지 주석은
// 버린다. 모듈 안에서만 쓴다.
namespace rocks {

// 읽은 값의 자리다(TextPoFile::storage 안의 byte 구간).
struct TextPoSpan {
    usize offset = 0;
    usize length = 0;
};

// 항목 하나다. context·id·text는 이스케이프를 푼 값이고, base는 마지막 맞는 `#. rocks-base: ` 줄의
// 값(`<16 hex> <8 hex 또는 ->`)이다. line·column은 msgctxt 키워드(없으면 msgid 키워드)의 자리다
// (1부터). plural은 `msgid_plural`이나 `msgstr[N]`이 있었는지다(그 값은 버린다).
struct TextPoEntry {
    TextPoSpan context;
    TextPoSpan id;
    TextPoSpan text;
    TextPoSpan base;
    bool hasContext = false;
    bool hasBase = false;
    bool fuzzy = false;
    bool plural = false;
    uint32 line = 0;
    uint32 column = 0;
};

// 읽은 파일이다. entries는 머리(msgctxt 없는 `msgid ""`)를 뺀 항목(적힌 순, `#~` 옛 항목 제외)이고,
// header는 머리의 msgstr이다(hasHeader일 때).
struct TextPoFile {
    explicit TextPoFile(Allocator& allocator) noexcept : entries(allocator), storage(allocator) {
    }

    StringView View(TextPoSpan span) const noexcept {
        return StringView(storage.Data() + span.offset, span.length);
    }

    Array<TextPoEntry> entries;
    bool hasHeader = false;
    TextPoSpan header;
    Array<char> storage;
};

// 문법 오류의 자리(1부터 — 열은 줄 첫 byte부터 센 byte, 파일 첫 BOM 뒤)와 영어 메시지(정적
// 문자열)다.
struct TextPoSyntaxError {
    uint32 line = 0;
    uint32 column = 0;
    StringView message;
};

// bytes(UTF-8 — 첫 BOM은 건너뛴다, 줄 끝 LF·CRLF)를 out(비어 있어야 한다)에 읽는다. 문법 오류
// (차례·키워드·문자열·이스케이프, 풀어낸 msgctxt·msgid·msgstr이 잘못된 UTF-8이거나 NUL을 담음, 머리
// 둘)면 거짓이고 error를 채운다(out은 쓰지 않는다). 오류: 할당 실패.
//
// 사용 예:
//   TextPoFile po(allocator);
//   TextPoSyntaxError error;
//   auto read = ReadTextPo(bytes, po, error);
//   if (read && !read.Value()) { /* error.line:error.column: error.message */ }
Result<bool> ReadTextPo(StringView bytes, TextPoFile& out, TextPoSyntaxError& error) noexcept;

// 머리 값(`Name: value\n` 줄들)에서 name 필드(ASCII 대소문자 무시)의 값(앞뒤 공백 뗀 것)을 찾는다.
// 없으면 거짓이다.
bool FindTextPoHeaderField(StringView header, StringView name, StringView& value) noexcept;

// 보조 지문 값(`<16 hex> <8 hex 또는 ->` — `#. rocks-base: ` 뒤)을 읽는다. revision은 원문
// revision, hasText는 번역문이 있었는지(`-`면 거짓), hash는 그 번역문 해시다. 꼴이 아니면 거짓이고
// 출력은 그대로다.
bool ParseTextPoBase(StringView value, uint64& revision, TextAcceptance& hash,
                     bool& hasText) noexcept;

} // namespace rocks
