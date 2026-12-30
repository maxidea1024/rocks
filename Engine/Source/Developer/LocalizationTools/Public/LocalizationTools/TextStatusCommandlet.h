#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// text-status 명령이다(Docs/Design/Localization 7.7절 "진행 현황"·"LZ3i 구현 규칙" — text-status,
// LZ3i5). 언어마다 영역(키의 첫 segment)별로 원문 수를 여섯으로 나눠(translated·reviewed·stale·
// unaccepted·new·rejected) 세고 원문 단어 수(words)와 아직 번역할 단어 수(todo)를 낸다. 번역
// 발주(분량 산정)와 출시 판단에 쓴다. 파일은 바꾸지 않는다. RocksCommandlet이 등록하고, 시험은
// 프로세스 안에서 부른다.
//
// 사용법: text-status [--culture=<태그>] [--format=table|csv]
//                     [--root=<저장소 폴더>] [--project=<프로젝트 폴더>]
//   --culture         그 언어만 센다(정규화한 태그, en 아님). 없으면 언어 폴더 전부다.
//   --format          table(기본 — 언어마다 정렬한 표)·csv(머리 한 번, 언어·영역마다 한 줄).
//   --root·--project  text-sync와 같다.
//
// 출력: 표·CSV는 표준 출력, 읽기 진단은 표준 오류(`<경로>:<행>:<열>: error|warning: <메시지>` —
// 종료 코드를 바꾸지 않는다). 예(표):
//   text-status ko
//   area     total  translated  reviewed  stale  unaccepted  new  rejected  words  todo
//   Alpha        2           1         0      0           0    1         0      3     1
//   (total)      2           1         0      0           0    1         0      3     1
//
// 사용 예(호스트):
//   registry.Register({"text-status", "Report translation progress per culture and area.",
//                      &RunTextStatusCommand, nullptr});
namespace rocks {

// 종료 코드다. Failed는 루트를 다 찾지 못함(폴더가 너무 깊음)·원문 파일을 합칠 수 없음(둘 다 표를
// 내지 않는다)·IO·할당 실패(`text-status: failed (<오류 이름>)[ at <경로>]`)다. Usage는 모르는
// 인자·같은 인자 두 번·빈 값·틀리거나 원문 언어인 언어 태그·table·csv가 아닌 형식, `Engine` 폴더가
// 없는 저장소 폴더·없는 프로젝트 폴더다.
inline constexpr int32 TextStatusCommandSuccess = 0;
inline constexpr int32 TextStatusCommandFailed = 1;
inline constexpr int32 TextStatusCommandUsage = 2;

// 명령 본체다. context는 쓰지 않는다(nullptr). Result 실패는 출력 실패(그 오류)와 output.write가
// 없음(InvalidArgument)뿐이다.
ROCKS_LOCALIZATIONTOOLS_API Result<int32>
RunTextStatusCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks
