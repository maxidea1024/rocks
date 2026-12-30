#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// assets를 뿌리로 Reference Viewer를 보이는 함수다(패널을 열고 앞으로 낸 뒤 뿌리를 바꾼다).
// assets는 비지 않았다. 오류: 패널 열기·뿌리 바꾸기의 오류.
using ReferenceViewerShow = Delegate<Result<void>(Span<const AssetId>)>;

// Reference Viewer 열기 확장이다(Docs/Design/RocksStrata 33.14절 4 — UE
// IAssetManagerEditorModule::OpenReferenceViewerUI). AssetBrowser 모듈이 Startup에서 하나 등록한다.
// lease는 등록한 모듈의 코드 lease다.
//
// 사용 예(AssetBrowser 모듈 Startup):
//   auto token = shell->Extensions().RegisterReferenceViewer(
//       {.show = ReferenceViewerShow::CreateRaw(this, &AssetBrowserModule::ShowReferences),
//        .lease = context.Lease()});
struct ReferenceViewerExtension {
    ReferenceViewerShow show{};
    ModuleLease lease{};
};

} // namespace rocks::editor
