#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// inventory 견본 에셋
// 명령이다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.5절 6항 c). context는
// commandlet_host::AssetCommandContext*다. 사용법 오류 2, 실행 실패 1(진단은 표준 오류 한 줄), 성공
// 0이다.
//   ui-inventory-content [--project=<dir>] [--replace] [--wait=<초>]
//       입력 액션 둘·입력 context·엔트리·화면 WidgetAsset(InventorySampleAssets.h의 경로)을 고정
//       id로 써서 저장하고 에셋마다 `<경로> <AssetId>` 줄을 낸다. 프로젝트가 UiInventorySample
//       플러그인을 켜지 않았으면 `ui-inventory-content: NotEnabled: ...` 줄과 1이고 아무것도 쓰지
//       않는다. 이미 있는 경로·--replace·되돌리기는 ui-sample-content와
//       같다(RunSampleContentCommand — 휴지통은 Saved/UiInventoryContent/Trash).
//
// 사용 예(Sandbox 시험 콘텐츠):
//   RocksCommandlet ui-inventory-content --project=Programs/Sandbox/TestContent --replace
namespace rocks::inventory_sample {

inline constexpr StringView InventoryContentCommandName = "ui-inventory-content";

ROCKS_UIINVENTORYSAMPLETOOLS_API Result<int32>
RunInventoryContentCommand(void* context, Span<const StringView> args,
                           CommandletOutput& output) noexcept;

} // namespace rocks::inventory_sample
