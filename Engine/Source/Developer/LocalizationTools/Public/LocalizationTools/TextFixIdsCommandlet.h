#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// text-fix-ids 명령이다(Docs/Design/Localization 6.4절 "검사", 7.3절 "LZ5c3e2a 구현 규칙").
// 서로 다른 에셋이 같은 에셋 문구 id를 쓰거나(탐색기·git으로 파일을 복사한 경우) 에셋 문구 id가
// 메타데이터 문구 id와 겹치면, 어느 에셋의 id를 무엇으로 바꿀지 결정적으로 정해 보여 준다. 같은 id
// 묶음은 에셋 경로 순(`/Engine` 다음 `/Game`, 마운트 안은 경로 순) 첫 에셋이나 `--keep`이 고른
// 에셋을 남기고 나머지를 바꾼다. 메타데이터 id와 겹친 id는 쓰는 모든 에셋이 바뀐다. 새 id는 에디터
// 복제와 같은 `DeriveDuplicatedTextId(바뀌는 에셋의 AssetId, 옛 id)`다. 기본은 미리보기이고
// `--apply`면 호스트 writer(TextSyncAssetWriter)로 에셋을 저장한다(7.3절 "LZ5c3e2b2 구현 규칙" —
// 번역 파일은 바꾸지 않는다, 저장 뒤 text-sync를 돌린다).
//
// 사용법: text-fix-ids [--root=<저장소 폴더>] [--project=<프로젝트 폴더>] [--keep=<에셋 경로>]…
//         [--apply]
//   --root·--project  text-sync와 같다.
//   --keep            그 에셋이 든 같은 id 묶음에서 이 에셋을 남긴다(여럿 줄 수 있다). 같은 id
//                     묶음에 든 에셋의 경로가 아니거나(메타데이터 겹침 묶음에만 든 에셋 포함 —
//                     그 에셋도 바뀐다), 한 묶음에 둘이면 사용법 오류다.
//   --apply           계획을 저장한다(context의 writer가 없으면 사용법 오류).
//
// 출력(미리보기): 바뀜마다 표준 출력 한 줄(id 순, 같은 id 안은 에셋 순) `<파일>: would change
// text id <옛 id> of <에셋 경로> to <새 id> (shared with <남긴 에셋 경로>)`(메타데이터 겹침이면
// `(also a metadata text id)`), 끝줄 `text-fix-ids: <N> text ids, <N> changes (preview; nothing
// was saved)`도 표준 출력이다. 모으기 진단과 실패 줄은 표준 오류다.
// 출력(`--apply`): 저장한 에셋마다(에셋 순, 에셋 안은 id 순) 바뀜 줄이 `changed text id …`이고,
// 끝줄은 `text-fix-ids: <N> text ids, <N> changes saved in <N> assets; run text-sync to update
// the source files`다. 못 쓴 에셋은 진단(`<파일>: error: the text ids of asset <경로> could not be
// saved (<오류 이름>)[: <이유>]`) 뒤 남은 에셋을 계속 쓰고 끝줄(표준 오류)이 `text-fix-ids: <N>
// assets could not be saved; <N> assets were saved`다.
//
// 사용 예(호스트 — Strata 명령 모드):
//   TextSyncCommandContext context{&types, &session.Value()->Source(), &writer};
//   auto planned = RunTextFixIdsCommand(&context, args, output);
namespace rocks {

// 종료 코드다. Success는 바뀜이 있어도 0이다(CI 문은 text-check다). Failed는 코드 문구 lexer
// 오류·메타데이터 모으기 오류·모으지 못한 에셋·표준형이 아닌 에셋 문구 id·한 묶음에서 바뀔 두
// 에셋의 같은 AssetId(파일 복사본 — 새 id가 다시 같아진다)(계획을 내지 않는다 — `text-fix-ids: …
// no plan was made`), `--apply`에서 못 쓴 에셋, 열거 실패·IO·할당 실패(`text-fix-ids: failed
// (<오류 이름>)[ at <경로>]` — writer의 OutOfMemory와, 계획을 지난 id가 표준형이 아닌 계약
// 위반의 InvalidArgument 포함)다. Usage는 모르는 인자·같은 인자 두
// 번·빈 값·`--keep` 오류·writer 없는 `--apply`, 없는 저장소·프로젝트 폴더다.
inline constexpr int32 TextFixIdsCommandSuccess = 0;
inline constexpr int32 TextFixIdsCommandFailed = 1;
inline constexpr int32 TextFixIdsCommandUsage = 2;

// 명령 본체다. context는 TextSyncCommandContext*이고 types(메타데이터 id 겹침을 보려고 모은다)와
// assets가 둘 다 있어야 한다(writer는 `--apply`에만 — null 가능). context는 빌린다(명령이 도는
// 동안만 쓴다). 파일은 물리 파일 시스템에서 읽는다(명령은 쓰지 않는다 — 에셋 저장은 writer). Result
// 실패는 context가 null이거나 types·assets가 없음(InvalidArgument — 호스트 계약, RocksCommandlet은
// 이 명령을 등록하지 않는다), output.write가 없음(InvalidArgument), 공급 계약 위반(InvalidArgument
// — text-sync와 같다), 출력 실패(그 오류)다.
ROCKS_LOCALIZATIONTOOLS_API Result<int32>
RunTextFixIdsCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks
