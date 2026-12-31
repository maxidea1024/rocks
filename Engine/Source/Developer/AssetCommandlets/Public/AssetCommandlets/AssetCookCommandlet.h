#pragma once

#include <Core/Commandlet/Commandlet.h>

// 쿠킹 명령이다(Docs/Design/AssetSystem 13절, 10.2절 결정 12, "A4e 구현 세부" — A4e1).
// context는 AssetCommandContext*다(commandlet_host::Run이 건다).
//   asset-cook --profile=<id> [<path>…] [--verify-nuggets] [--verify-nuggets-source=local|remote]
//              [--json] [--project=<dir>] [--wait=<초>] [--workers=<n>]
//       쓰기 잠금을 잡고 색인을 만든 뒤 대상 프로파일(엔진
//       `Engine/Config/TargetProfiles/<id>.json5` 위에 프로젝트 파일)과
//       `Config/CookSettings.json5`으로 쿠킹해 `Saved/Cooked/<id>/`에 게시한다(CookProject). 경로가
//       없으면 전체 쿠킹, 있으면 부분 쿠킹(에셋·디렉터리)이다. 진단은 표준 오류에 `asset-cook:
//       <코드>: <대상>: <error|warning>[ <원인 오류>] [ (related <대상>)]` 한 줄씩, 요약은 표준
//       출력에 `asset-cook: <id> <published|not published> targets <n> cooked <n> reused <n> bytes
//       <n>[ partial]` 한 줄이다(--json이면 요약 대신 CookReport.json 내용). --verify-nuggets는
//       재사용 없이 모든 대상을 쿠킹하며 처리기가 너겟 적중을 다시 만들어 대조한다(다르면
//       NuggetMismatch). 게임 문구도 `Saved/Cooked/<id>/Localization/<언어>-<해시>.textcat`에
//       쿠킹해 매니페스트에 적고 에셋과 한 번에 게시한다(언어는 CookSettings의 cultures —
//       Docs/Design/Localization 7.6절). 번역 진단은 text-cook과 같은 줄이고 오류가 있으면 에셋도
//       게시하지 않는다(종료 코드 1 — 읽기·검사는 에셋 쿠킹 전이다). source remote는 Rockpile
//       backend가 생기기 전까지 실행 실패 Unsupported다. --workers는 에셋 처리 작업과 셰이더 컴파일
//       워커의 최대 수다(기본은 프로세서 수에 맞춘 값 — 다른 일과 함께 돌릴 때 줄인다. 결과는
//       같다). 종료 코드: 게시 0(경고만 있어도), 오류 진단으로 게시하지 않음·실행 실패 1, 사용법
//       오류 2.
namespace rocks::commandlet_host {

ROCKS_ASSETCOMMANDLETS_API Result<int32>
RunAssetCookCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

// asset-load-cooked: 쿠킹 루트의 매니페스트로 에셋 하나를 단발 로드해 확인한다(AssetSystem 13.1절
// A6). context는 AssetCommandContext다.
ROCKS_ASSETCOMMANDLETS_API Result<int32>
RunAssetLoadCookedCommand(void* context, Span<const StringView> args,
                          CommandletOutput& output) noexcept;

// nugget-gc: 프로젝트 너겟 로컬 backend의 GC다(AssetSystem 13.1절 A6, 9.1절 9). context는
// AssetCommandContext다.
ROCKS_ASSETCOMMANDLETS_API Result<int32>
RunNuggetGcCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
