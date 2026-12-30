#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// text-import 명령이다(Docs/Design/Localization 7.5·7.9절, 7.7절 "LZ3j 구현 규칙" — text-import,
// LZ3j2·LZ3j3b·LZ3j4c, "LZ5a2c2 구현 규칙" — 메타데이터). 번역자가 돌려준 파일(PO·CSV·XLIFF)의
// 번역을 검사해 언어 파일(JSON5)에 넣는다. 키는 코드 문구 키나 메타데이터 키(TextId 표준형 —
// `<언어>/Meta/<모듈>.json5`에 쓰고 글자 그대로 검사한다)다. 기본은 미리보기(판정만 알린다)이고
// --apply일 때만 쓴다. 항목마다 내보낼 때의 기준 지문(내보내기 기록 또는 항목의
// `#. rocks-base:`·CSV `base` 칸·XLIFF `rocks:base`)과 지금 저장소를 견주어 원문이 바뀐 번역은
// 거부하고, 저장소 번역이 그사이 바뀌었으면 충돌로 알린다. RocksCommandlet이 등록하고, 시험은
// 프로세스 안에서 부른다.
//
// 사용법: text-import <파일> --culture=<태그> [--apply] [--trust-unbased] [--allow-clear]
//                     [--root=<저장소 폴더>] [--project=<프로젝트 폴더>]
//   <파일>           가져올 파일(명령을 부른 폴더 기준). 형식은 확장자(대소문자 무시): .po,
//                    .csv, .xlf·.xliff.
//   --culture        가져올 언어(정규화한 태그, en 아님). 파일의 Language(PO 머리·CSV 주석 행·
//                    XLIFF target-language)와 같아야 한다. 필수.
//   --apply          통과한 번역을 언어 파일에 쓴다(없으면 미리보기).
//   --trust-unbased  기준 지문이 없는 항목은 지금 저장소를 기준으로 본다(없으면 거부).
//   --allow-clear    빈 번역문이면 저장소 번역을 지운다(없으면 건드리지 않음).
//
// 출력: 표준 출력에 항목마다 `imported <키> (<언어 파일>)`(미리보기는 `would import`)·`cleared`,
// 끝 줄 `text-import <언어>: <N> imported, <N> cleared, <N> unchanged, <N> not reviewed, <N> empty,
// <N> conflicts, <N> refused`. 거부·충돌·경고는 표준 오류에 `<파일>:<행>:<열>: error|warning: …`.
//
// 사용 예(호스트):
//   registry.Register({"text-import", "Import translations from a translator file (PO or CSV).",
//                      &RunTextImportCommand, nullptr});
namespace rocks {

// 종료 코드다. Failed는 충돌·거부가 하나라도 있음(통과한 항목은 --apply면 썼다), 파일 오류(없음·
// 크기·PO 문법·CSV 인코딩·따옴표·머리 행·머리·언어 불일치·깨진 내보내기 기록 — 아무것도 쓰지
// 않는다), 루트 깊이 초과·언어 폴더 없음·원문 파일을 합칠 수 없음, IO·할당 실패(`text-import:
// failed (<오류 이름>)[ at <경로>]`)다. Usage는 모르는 인자, 같은 인자 두 번, 빈 값, 파일이 없거나
// 둘, 모르거나 아직 없는 확장자, 언어 없음, 틀리거나 원문 언어인 언어 태그, `Engine` 폴더가 없는
// 저장소 폴더, 없는 프로젝트 폴더다.
inline constexpr int32 TextImportCommandSuccess = 0;
inline constexpr int32 TextImportCommandFailed = 1;
inline constexpr int32 TextImportCommandUsage = 2;

// 명령 본체다. context는 읽고 쓸 platform::FileSystem*이다(nullptr면 실제 파일 시스템). Result
// 실패는 출력 실패(그 오류)와 output.write가 없음(InvalidArgument)뿐이다.
ROCKS_LOCALIZATIONTOOLS_API Result<int32>
RunTextImportCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks
