#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class ObjectRegistry;
} // namespace rocks

// UI 견본 에셋 명령이다(Docs/Design/UiToolkit/51-Ut5Completion/51.05-Ug1Design.ko.md 51.5절
// "Sandbox HUD"). context는 commandlet_host::AssetCommandContext*다(RocksCommandlet이 다른 에셋
// 명령과 같은 문맥을 건다). 사용법 오류 2, 실행 실패 1(진단은 표준 오류에 `ui-sample-content:
// <코드>: <대상>: <설명>` 한 줄), 성공 0이다.
//   ui-sample-content [--project=<dir>] [--replace] [--wait=<초>]
//       프로젝트 쓰기 잠금을 잡고 HUD Widget 에셋(ui::SandboxHudPath, 고정 id
//       ui::SandboxHudAssetId)을 에셋 서비스로 만들어 저장한다(EditorPackageSet::Create →
//       ui::BuildSandboxHud → Save). 성공하면 표준 출력에 `<경로> <AssetId>` 한 줄이다.
//       같은 경로가 있으면 `AlreadyExists`(DuplicatePath 진단)로 1이다. --replace면 원본을
//       휴지통(<프로젝트>/Saved/UiSampleContent/Trash)으로 옮기고(참조자가 있어도 — 같은 id라
//       참조가 이어진다) 다시 쓴 뒤 휴지통 파일을 지운다. 다시 쓰기가 실패하면 원본을 되돌린다.
//       옮길 때 이 경로를 가리키는 별칭은 지워지고 되돌려도 되살리지 않는다(AssetService::Restore
//       규칙 — 지운 별칭은 경고 줄로 알린다).
//
// 사용 예(Sandbox 시험 콘텐츠):
//   RocksCommandlet ui-sample-content --project=Programs/Sandbox/TestContent --replace
namespace rocks::commandlet_host {

ROCKS_UISAMPLECONTENT_API Result<int32>
RunUiSampleContentCommand(void* context, Span<const StringView> args,
                          CommandletOutput& output) noexcept;

// HUD 트리를 짓는 함수다(ui::BuildSandboxHud와 같은 꼴 — asset은 열린 WidgetAsset).
using SandboxHudBuildFunction = Result<void> (*)(ObjectRegistry& objects,
                                                 ObjectHandle asset) noexcept;

// RunUiSampleContentCommand와 같고 트리 짓기만 build로 한다. 시험이 실패하는 build를 넘겨
// --replace의 되돌리기 경로를 본다. build가 null이면 InvalidArgument다.
// 예: RunUiSampleContentCommandWith(&context, args, output, &FailingBuild)
ROCKS_UISAMPLECONTENT_API Result<int32>
RunUiSampleContentCommandWith(void* context, Span<const StringView> args, CommandletOutput& output,
                              SandboxHudBuildFunction build) noexcept;

} // namespace rocks::commandlet_host
