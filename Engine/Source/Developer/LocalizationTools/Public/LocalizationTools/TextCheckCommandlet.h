#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// text-check 명령이다(Docs/Design/Localization 7.4절, 7.7절 "LZ3i 구현 규칙" — text-check, LZ3i2).
// CI에서 돌아 번역 데이터와 코드 문구를 검사한다: 번역 파일이 코드와 맞는지(text-sync를 돌렸는지),
// 대소문자만 다른 키·플러그인 키 접두·CommonText와 같은 원문·문장 조각, `Text::Format`에 넘긴 인자
// 이름이 패턴과 맞는지, 언어마다 파일 진단·항목 검사(7.9절)·확정 전 낡은 항목과 개수. 언어 폴더의
// Waivers.json5가 승인한 경고(원문 revision과 번역문 확정 해시가 모두 같을 때)는 내지 않고 그
// 항목을 waived로 센다(LZ3i3). RocksCommandlet이 등록하고, 시험은 프로세스 안에서 부른다.
//
// 사용법: text-check [--root=<저장소 폴더>] [--project=<프로젝트 폴더>]
//                    [--cultures=<태그>,<태그>…] [--strict] [--invariants] [--formats] [--assets]
//   --root·--project  text-sync와 같다.
//   --cultures        검사할 언어(정규화한 태그, en 아님). 없으면 모든 루트의 언어 폴더다.
//   --strict          출시 문(7.9절): 번역 없는 문구·낡은 번역·확정 전 항목·needs-review인 확정
//                     항목·승인하지 않은 언어 경고가 오류다(코드 문구 경고와 Waivers 경고는
//                     경고로 남는다). 게임에 쿠킹하지 않는 메타데이터와 도구 모듈의 문구는 뺀다.
//   --invariants      `Invariant` 쓰인 자리 목록을 표준 출력에 낸다.
//   --formats         `Format` 호출 가운데 인자를 대조하지 못한 자리와 까닭을 표준 출력에 낸다.
//   --assets          언어별 에셋 판(6.5절 "LZ5d1 구현 규칙")을 본다: 판 경로 오류(언어 폴더 밖·
//                     판의 판·정규화하지 않은 언어 폴더·언어 아님·원문 언어·pseudo·모르는 언어·
//                     원본 없음)는 오류이고, 표준 출력에 `text-check: <N> localized assets for <N>
//                     assets`와 언어마다 `text-check: <언어> localized assets: <있음>/<원본 수>`·
//                     빠진 원본마다 `  missing <원본 경로>`를 낸다(빠진 판은 --strict에서도 오류가
//                     아니다). 에셋을 열거하는 호스트(context의 assets)가 있어야 한다.
//
// 출력: 진단은 표준 오류에 `<경로>:<행>:<열>: error|warning: <메시지>`(행이 없으면 `<경로>:
// error|warning: <메시지>`), 에셋 줄(에셋 행이 돌 때 — 언어 줄 앞)·`Format` 호출 수
// 줄(`text-check: <N> format calls, <N> not compared`)·언어마다 개수 줄과 `--formats`·
// `--invariants` 목록은 표준 출력, 끝줄 `text-check: <오류 수> errors, <경고 수> warnings`는 표준
// 오류다.
//
// 사용 예(호스트):
//   registry.Register({"text-check", "Check the translation files and the code texts.",
//                      &RunTextCheckCommand, nullptr});
namespace rocks {

// 종료 코드다. Failed는 오류가 하나라도 있음·IO·할당 실패(`text-check: failed (<오류 이름>)[ at
// <경로>]`)다. Usage는 모르는 인자·같은 인자 두 번·빈 값·틀리거나 겹치거나 원문 언어인 언어 태그,
// `Engine` 폴더가 없는 저장소 폴더·없는 프로젝트 폴더·엔진 폴더를 찾지 못함, 에셋을 열거하는
// 호스트 없이 `--assets`(`text-check: --assets needs a host that lists assets`)다.
inline constexpr int32 TextCheckCommandSuccess = 0;
inline constexpr int32 TextCheckCommandFailed = 1;
inline constexpr int32 TextCheckCommandUsage = 2;

// 명령 본체다. context는 nullptr(RocksCommandlet — 에셋 행 없음)이거나 TextSyncCommandContext*다.
// context는 빌린다(명령이 도는 동안만 쓴다). 그 assets 공급이 있으면 에셋 행도 본다(7.3절
// "LZ5c3e1 구현 규칙"): `/Engine`과 `--project`면 `/Game`의 에셋 문구를 모아(코드 문구 lexer
// 오류가 없을 때만) 에셋 번역 파일까지 비교한다. 서로 다른 에셋의 같은 id·서식 오류 등은 동기화
// 진단으로 나온다. 에셋의 CodeLiteral 키가 코드 문구에 없으면 오류다(`/Engine` 에셋은 엔진 쪽
// 루트 — 엔진·엔진 플러그인 — 의 키만). 모으지 못한 에셋이 있으면 그 진단을 오류로 세고 에셋
// 파일은 비교하지 않는다. 에셋 행이 돌면 표준 출력에 `text-check: <N> assets, <N> asset texts, <N>
// code text uses`가 붙는다. types는 쓰지 않는다. 파일은 물리 파일 시스템에서 읽는다(쓰지 않는다).
// 공급의 열거 실패는 종료 Failed(`text-check: failed (<오류 이름>)`)다. Result 실패는 출력
// 실패(그 오류), output.write가 없음(InvalidArgument), 공급 계약 위반(InvalidArgument — text-sync와
// 같다. `--assets`면 더해 공급의 path가 논리 경로 규칙을 어기거나 비교 키(대소문자 무시)가 같은
// 경로 둘)이다.
//
// 사용 예(에셋 행이 있는 호스트 — Strata 명령 모드):
//   TextSyncCommandContext context{&types, &session.Value()->Source()};
//   auto checked = RunTextCheckCommand(&context, args, output);
ROCKS_LOCALIZATIONTOOLS_API Result<int32>
RunTextCheckCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks
