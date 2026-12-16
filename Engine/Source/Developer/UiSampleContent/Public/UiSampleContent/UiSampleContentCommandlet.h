#pragma once

#include <Core/Commandlet/Commandlet.h>

// UI 견본 에셋 명령이다(Docs/Design/UiToolkit/51-Ut5Completion.ko.md 51.5절 "Sandbox HUD").
// context는 commandlet_host::AssetCommandContext*다(RocksCommandlet이 다른 에셋 명령과 같은 문맥을
// 건다). 사용법 오류 2, 실행 실패 1(진단은 표준 오류에 `ui-sample-content: <코드>: <대상>: <설명>`
// 한 줄), 성공 0이다.
//   ui-sample-content [--project=<dir>] [--replace] [--wait=<초>]
//       프로젝트 쓰기 잠금을 잡고 HUD Widget 에셋(ui::SandboxHudPath, 고정 id
//       ui::SandboxHudAssetId)을 에셋 서비스로 만들어 저장한다(EditorPackageSet::Create →
//       ui::BuildSandboxHud → MarkDirty → Save). 성공하면 표준 출력에 `<경로> <AssetId>` 한 줄이다.
//       같은 경로가 있으면 `AlreadyExists`(DuplicatePath 진단)로 1이다. --replace면 먼저
//       지우고(AssetService::Delete — 참조자가 있으면 거부) 같은 id로 다시 만든다.
//
// 사용 예(Sandbox 시험 콘텐츠):
//   RocksCommandlet ui-sample-content --project=Programs/Sandbox/TestContent --replace
namespace rocks::commandlet_host {

ROCKS_UISAMPLECONTENT_API Result<int32>
RunUiSampleContentCommand(void* context, Span<const StringView> args,
                          CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
