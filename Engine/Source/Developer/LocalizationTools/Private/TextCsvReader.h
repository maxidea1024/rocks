#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

#include "TextImportFile.h"

// 번역 CSV 읽기다(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — text-import의 CSV 읽기).
// text-export `--format=csv`가 쓴 꼴(TextCsvFormat.h)과 표 계산기가 다시 저장한 꼴을 가져오기 항목
// 목록(TextImportFile)으로 읽는다. 모듈 안에서만 쓴다.
namespace rocks {

// 읽기 오류다. line이 0이면 파일 전체 오류(`<파일>: error: …`), 아니면 자리(1부터 — 열은 줄 첫
// byte부터 센 byte, 파일 첫 BOM 뒤)다. message는 영어다.
struct TextCsvReadError {
    explicit TextCsvReadError(Allocator& allocator) noexcept : message(allocator) {
    }

    uint32 line = 0;
    uint32 column = 0;
    String message;
};

// bytes(첫 BOM은 건너뛴다)를 out(비어 있어야 한다 — 아니면 계약 위반(Fatal))에 읽는다. 차례:
//   1. 나머지가 UTF-8이 아니거나 NUL을 담으면 파일 오류다.
//   2. 따옴표 구조가 RFC 4180을 어기면(따옴표로 시작하지 않은 칸 안의 `"`, 닫는 따옴표 뒤가 `,`·줄
//      끝·파일 끝이 아님, 닫히지 않은 따옴표) 자리 있는 오류다.
//   3. Core TryParseCsv로 나눈 행마다: 첫 칸이 `#`인 주석 행(머리 뒤에는 key 열이 첫 열이거나
//      key 칸이 빌 때만 — `Language`·`X-Rocks-Export-Id`만 보며 같은 이름이 둘이면 파일 오류),
//      칸이 모두 빈 행은 건너뛰고, 첫 남은 행이 머리 행(열 이름은 앞뒤 공백을 떼고 ASCII 대소문자
//      무시 — key·translation 열이 없거나 아는 열이 두 번이면 파일 오류, 머리 폭은 이름 있는
//      마지막 칸까지), 그 뒤가 항목 행이다.
// 항목의 칸 값은 수식 막기를 되돌리고(TextCsvCellValue) 칸 안 CRLF·CR을 LF로 바꾼 값이다. base는
// 꼴이 맞을 때만, state는 상태 이름일 때만 있다. 오류면 거짓이고 error를 채운다(out은 쓰다 만
// 상태일 수 있다 — 버린다). 오류: 할당 실패.
//
// 사용 예:
//   TextImportFile file(allocator);
//   TextCsvReadError error(allocator);
//   auto read = ReadTextCsv(bytes, file, error);
//   if (read && !read.Value()) { /* error.line:error.column: error.message */ }
Result<bool> ReadTextCsv(StringView bytes, TextImportFile& out, TextCsvReadError& error) noexcept;

} // namespace rocks
