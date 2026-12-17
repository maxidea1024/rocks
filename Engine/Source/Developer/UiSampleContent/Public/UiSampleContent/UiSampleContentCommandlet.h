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
//       프로젝트 쓰기 잠금을 잡고 HUD 견본 에셋을 고정 id로 에셋 서비스에 만들어 저장한다
//       (51.07-Ug3Design.ko.md "UG3c 구현 세부" 8항 UG3c4b — 쓰는 순서): 아이콘 그림 넷
//       (ui::SandboxIconImages — SVG를 `<프로젝트>/Sources/Ui/Icons/` PNG로 그려 Texture2D로
//       임포트), 점프 입력 액션, HUD 입력 context, 아이콘 자료 둘(키보드·패드), HUD Widget
//       에셋(ui::SandboxHudPath — EditorPackageSet::Create → build → Save). 성공하면 표준 출력에
//       쓴 순서대로 에셋마다 `<경로> <AssetId>` 한 줄이다. 생성 경로 중 하나라도 패키지가 있으면
//       아무것도 쓰지 않고 DuplicatePath 줄과 1이다. --replace면 있는 원본을 거꾸로(HUD부터)
//       휴지통(<프로젝트>/Saved/UiSampleContent/Trash)으로 옮기고(참조자가 있어도 — 같은 id라
//       참조가 이어진다) 다시 쓴 뒤 휴지통 파일을 지운다. 쓰다가 실패하면 이번에 쓴 것을 지우고
//       원본을 모두 되돌린다(PNG 원본은 되돌리지 않는다 — 같은 코드면 같은 byte다). 옮길 때 그
//       경로를 가리키는 별칭은 지워지고 되돌려도 되살리지 않는다(AssetService::Restore 규칙 —
//       지운 별칭은 경고 줄로 알린다). 그림 임포트는 문맥의 `texture` 임포터를 쓴다.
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

// RunUiSampleContentCommand와 같고 HUD 트리 짓기만 build로 한다. 시험이 실패하는 build를 넘겨
// 되돌리기 경로를 본다(HUD는 마지막이라 다른 에셋을 모두 쓴 뒤 실패한다). build가 null이면
// InvalidArgument다.
// 예: RunUiSampleContentCommandWith(&context, args, output, &FailingBuild)
ROCKS_UISAMPLECONTENT_API Result<int32>
RunUiSampleContentCommandWith(void* context, Span<const StringView> args, CommandletOutput& output,
                              SandboxHudBuildFunction build) noexcept;

} // namespace rocks::commandlet_host
