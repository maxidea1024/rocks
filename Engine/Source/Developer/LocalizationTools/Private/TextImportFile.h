#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

#include "TextSourceStates.h"

// 가져올 번역 파일을 읽은 항목 목록이다(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" —
// text-import의 PO 읽기·CSV 읽기·XLIFF 읽기). 형식마다 읽기(ReadTextPo·ReadTextCsv·
// ReadTextXliff)가 채우고 text-import가 형식과 상관없이 판정한다. 모듈 안에서만 쓴다.
namespace rocks {

// 읽은 값의 자리다(TextImportFile::storage 안의 byte 구간).
struct TextImportSpan {
    usize offset = 0;
    usize length = 0;
};

// XLIFF trans-unit의 꼴 문제다(판정 2가 중복 다음에 거부한다 — 7.7절 "XLIFF 읽기").
enum class TextImportUnitProblem : uint8 {
    None,
    SourceCount,  // `<source>`가 하나가 아니거나 `<target>`이 둘 이상
    InlineElement // `<source>`·`<target>` 안에 `<mrk>`가 아닌 요소(inlineElement가 그 이름)
};

// 항목 하나다. key·source·text·state는 풀어낸 값(PO 이스케이프, CSV 따옴표·수식 막기·칸 안 줄
// 끝, XLIFF 참조·`<mrk>` 안 글자 잇기)이고 base는 꼴(`<16 hex> <8 hex 또는 ->`)을 확인한 보조
// 지문이다. line·column은 진단 자리(1부터 — PO는 msgctxt 키워드, 없으면 msgid 키워드; CSV는 행
// 시작 물리 줄과 1; XLIFF는 `<trans-unit`의 `<`)다.
struct TextImportEntry {
    TextImportSpan key;           // PO msgctxt, CSV key 칸, XLIFF id 속성
    TextImportSpan source;        // PO msgid, CSV source 칸, XLIFF `<source>`
    TextImportSpan text;          // PO msgstr, CSV translation 칸, XLIFF `<target>`(없으면 빈 값)
    TextImportSpan base;          // PO `#. rocks-base: ` 값, CSV base 칸, XLIFF rocks:base
    TextImportSpan state;         // CSV state 칸, XLIFF `<target state>`(PO는 빈 값)
    TextImportSpan inlineElement; // XLIFF InlineElement 문제의 요소 이름(적힌 그대로)
    bool hasKey = false;          // PO msgctxt가 있음, CSV key 칸이 비지 않음, XLIFF id 속성이 있음
    bool hasSource = false;       // PO·XLIFF 항상, CSV source 열이 있음
    // XLIFF `<target state>` 속성이 있음(빈 값이어도 — 판정 4가 XLIFF 상태가 아님을 거부한다).
    bool stateGiven = false;
    TextImportUnitProblem problem = TextImportUnitProblem::None;
    bool hasBase = false;
    bool fuzzy = false;    // PO `#, fuzzy`
    bool plural = false;   // PO `msgid_plural`·`msgstr[N]`이 있었음(그 값은 버린다)
    bool overflow = false; // CSV 머리 행보다 많은 칸에 빈 값이 아닌 것이 있음
    // CSV state 칸이 상태 이름(대소문자 구분)이면 참이고 stateValue가 그 상태다. 칸이 비거나
    // 이름이 아니면 거짓이다(판정 4가 이름 아님을 거부한다).
    bool hasState = false;
    TextSourceState stateValue = TextSourceState::New;
    uint32 line = 0;
    uint32 column = 0;
};

// 읽은 파일이다. entries는 적힌 순이다(PO 머리·`#~` 옛 항목, CSV 주석·머리·빈 행 제외).
struct TextImportFile {
    explicit TextImportFile(Allocator& allocator) noexcept
        : entries(allocator), storage(allocator) {
    }

    StringView View(TextImportSpan span) const noexcept {
        return StringView(storage.Data() + span.offset, span.length);
    }

    Array<TextImportEntry> entries;
    // PO 머리(msgctxt 없는 `msgid ""`)의 msgstr이다.
    bool hasHeader = false;
    TextImportSpan header;
    // CSV 주석 행 `# Language: <값>`·`# X-Rocks-Export-Id: <값>`의 값(앞뒤 공백 뗀 것), XLIFF
    // `<file>`의 target-language·rocks:export-id 속성 값이다.
    bool hasLanguage = false;
    TextImportSpan language;
    bool hasExportId = false;
    TextImportSpan exportId;
    Array<char> storage;
};

} // namespace rocks
