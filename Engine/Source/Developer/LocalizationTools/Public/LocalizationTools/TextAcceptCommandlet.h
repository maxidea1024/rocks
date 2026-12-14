#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// text-accept 명령이다(Docs/Design/Localization 7.5절, 7.7절 "LZ3i 구현 규칙" — text-accept,
// LZ3i4). 번역자가 언어 파일(JSON5)을 손으로 고친 뒤 확정한다: 확정 전 항목(`text` 해시 ≠
// `accepted`)과 text-sync가 확인을 요청한 확정 항목(`state: needs-review`)을 항목 검사(7.9절)에
// 통과시키고 `translatedFrom`을 지금 원문, `state`를 `translated`, `accepted`를 번역문 확정 해시로
// 고친다. 파일은 text-sync와 같은 모양으로 다시 쓴다(주석은 남지 않는다). RocksCommandlet이
// 등록하고, 시험은 프로세스 안에서 부른다.
//
// 사용법: text-accept --culture=<태그> (--key=<키> | --all-unaccepted)
//                     [--root=<저장소 폴더>] [--project=<프로젝트 폴더>]
//   --culture         확정할 언어(정규화한 태그, en 아님). 필수.
//   --key             그 키의 항목 하나를 확정한다.
//   --all-unaccepted  그 언어의 대상 항목을 모두 확정한다(없으면 성공).
//   --root·--project  text-sync와 같다.
//
// 출력: 진단·발견·거절은 표준 오류에 `<경로>:<행>:<열>: error|warning: <메시지>`, 확정한 항목마다
// 표준 출력에 `accepted <키> (<경로>)`, 끝줄 `text-accept: <확정 수> accepted, <거절 수> refused`는
// 표준 오류다.
//
// 사용 예(호스트):
//   registry.Register({"text-accept", "Accept hand-edited translations after checking them.",
//                      &RunTextAcceptCommand, nullptr});
namespace rocks {

// 종료 코드다. Failed는 거절이 하나라도 있음(대상이 아님·항목 검사 오류·확인 뒤 바뀐 번역문·원문
// 파일을 합칠 수 없음)·IO·할당 실패(`text-accept: failed (<오류 이름>)[ at <경로>]`)다. Usage는
// 모르는 인자·같은 인자 두 번·빈 값·언어 없음·틀리거나 원문 언어인 언어 태그·`--key`와
// `--all-unaccepted`가 둘 다이거나 둘 다 없음·키 문법 밖의 키, `Engine` 폴더가 없는 저장소
// 폴더·없는 프로젝트 폴더다.
inline constexpr int32 TextAcceptCommandSuccess = 0;
inline constexpr int32 TextAcceptCommandFailed = 1;
inline constexpr int32 TextAcceptCommandUsage = 2;

// 명령 본체다. context가 nullptr이면 물리 파일 시스템에서 읽고 쓰고, 아니면 context는 읽고 쓸
// `platform::FileSystem*`이다(시험이 파일 시스템을 바꿔 끼운다 — 호출 동안 살아 있어야 한다).
// Result 실패는 출력 실패(그 오류)와 output.write가 없음(InvalidArgument)뿐이다.
ROCKS_LOCALIZATIONTOOLS_API Result<int32>
RunTextAcceptCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks
