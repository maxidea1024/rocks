#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// text-cook 명령이다(Docs/Design/Localization 7.6절 "LZ5b2a 구현 규칙"). 번역 파일(JSON5)에서
// 쿠킹한 이진 catalog(`en.textcat`과 언어마다 `<언어>.textcat`)를 한 폴더에 쓴다
// (CookTextCatalogs). 오류 진단이 하나라도 있으면 아무 파일도 바꾸지 않는다. RocksCommandlet이
// 등록하고, 시험은 프로세스 안에서 부른다.
//
// 사용법: text-cook --out=<폴더> [--root=<저장소 폴더>] [--project=<프로젝트 폴더>]
//                   [--cultures=<태그>,<태그>…] [--domains=<이름>,<이름>…] [--tool-texts]
//   --out             출력 폴더(없으면 만든다).
//   --root·--project  text-check와 같다.
//   --cultures        쿠킹할 언어(정규화한 태그, en·pseudo 아님). 없으면 모든 루트의 언어 폴더다.
//   --domains         넣을 domain(번역 파일 이름). 없으면 모든 domain이다. 도구 모듈의 domain은
//                     `--tool-texts`와 함께 주어야 문구가 들어간다.
//   --tool-texts      도구 모듈(Developer·Editor·Programs)의 문구도 넣는다. 없으면 게임 문구만이다
//                     (7.6절 "LZ5b2b 구현 규칙").
//
// 출력: 진단은 표준 오류에 `<경로>:<행>:<열>: error|warning: <메시지>`, 쓴 파일과 지운 파일은
// 표준 출력에 한 줄씩(`wrote <경로>`·`removed <경로>`), 디렉터리 동기화를 확인하지 못한 파일은
// 경고 진단 줄, 끝줄 `text-cook: <오류 수> errors, <경고
// 수> warnings, <쓴 파일 수> files written`은 표준 오류다.
//
// 사용 예(호스트):
//   registry.Register({"text-cook", "Cook the translation files into binary catalogs.",
//                      &RunTextCookCommand, nullptr});
namespace rocks {

// 종료 코드다. Failed는 오류 진단이 하나라도 있음·루트를 다 찾지 못함·IO·할당 실패(`text-cook:
// failed (<오류 이름>)[ at <경로>]`)다. Usage는 모르는 인자·같은 인자 두 번·빈 값·`--out` 없음·
// 틀리거나 겹치거나 원문 언어·pseudo인 언어 태그·틀리거나 겹치는 domain 이름, `Engine` 폴더가 없는
// 저장소 폴더·없는 프로젝트 폴더다.
inline constexpr int32 TextCookCommandSuccess = 0;
inline constexpr int32 TextCookCommandFailed = 1;
inline constexpr int32 TextCookCommandUsage = 2;

// 명령 본체다. context는 쓰지 않는다(nullptr). Result 실패는 출력 실패(그 오류)와 output.write가
// 없음(InvalidArgument)뿐이다.
ROCKS_LOCALIZATIONTOOLS_API Result<int32>
RunTextCookCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks
