#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// text-export 명령이다(Docs/Design/Localization 7.5절, 7.7절 "LZ3j 구현 규칙" — 내보내기 기록·
// text-export·PO·CSV·XLIFF 쓰기, "LZ5a2c2 구현 규칙" — 메타데이터). 번역자에게 줄 언어 하나의
// 파일을 만들고, 가져올 때 쓸 기준 지문을 저장소의 내보내기 기록
// (`<기록 루트>/Content/Localization/<언어>/Exports/<id>.json5` — 커밋한다)에 남긴다. 코드 문구
// (키 순) 다음 메타데이터 문구(모듈 순, 모듈 안은 키 순 — 메모 자리에 원문의 context)를 쓴다.
// 번역 파일은 바꾸지 않는다. RocksCommandlet이 등록하고, 시험은 프로세스 안에서 부른다.
//
// 사용법: text-export --culture=<태그> --out=<파일> [--format=po|xliff|csv] [--only=<상태>,…]
//                     [--scope=code|metadata] [--date=YYYY-MM-DD] [--root=<저장소 폴더>]
//                     [--project=<프로젝트 폴더>]
//   --culture   내보낼 언어(정규화한 태그, en 아님). 필수.
//   --out       만들 파일(명령을 부른 폴더 기준, 폴더는 있어야 한다). 필수.
//   --format    po(기본)·csv(BOM·CRLF — 7.7절 "CSV 쓰기")·xliff(1.2 — "XLIFF 쓰기").
//   --only      내보낼 상태(translated·reviewed·needs-review·stale·unaccepted·new·rejected,
//               todo = translated·reviewed를 뺀 다섯). 없으면 전부.
//   --scope     code(코드 문구만)·metadata(리플렉션 메타데이터 문구만). 없으면 둘 다.
//   --date      기록 날짜(없으면 오늘 UTC — id가 날짜를 담는다).
//
// 출력: 표준 출력 `text-export <언어>: <N> texts to <파일> (export <id>)`, 읽기 진단은 표준 오류.
//
// 사용 예(호스트):
//   registry.Register({"text-export", "Export one culture for translators (PO).",
//                      &RunTextExportCommand, nullptr});
namespace rocks {

// 종료 코드다. Failed는 코드 문구 lexer 오류·루트 깊이 초과·원문 파일을 합칠 수 없음(셋 다 파일을
// 쓰지 않는다)·IO·할당 실패(`text-export: failed (<오류 이름>)[ at <경로>]`)다. Usage는 모르는
// 인자·같은 인자 두 번·빈 값·언어나 출력 파일 없음·틀리거나 원문 언어인 언어 태그·모르는 형식·
// 모르는 상태 이름·같은 상태 두 번·모르는 범위·달력 날짜가 아닌 --date, `Engine` 폴더가 없는 저장소
// 폴더· 없는 프로젝트 폴더다.
inline constexpr int32 TextExportCommandSuccess = 0;
inline constexpr int32 TextExportCommandFailed = 1;
inline constexpr int32 TextExportCommandUsage = 2;

// 명령 본체다. context는 쓰지 않는다(nullptr). Result 실패는 출력 실패(그 오류)와 output.write가
// 없음(InvalidArgument)뿐이다.
ROCKS_LOCALIZATIONTOOLS_API Result<int32>
RunTextExportCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks
