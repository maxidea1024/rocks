#pragma once

#include <EditorFramework/Shell/AssetPickerExtension.h>
#include <EditorFramework/Shell/PathPickerConfig.h>

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// 경로 선택기 공장이다. 재료는 에셋 선택기와 같다(AssetPickerArgs — lease는 등록부가 채운다).
// 오류: 재료가 모자람 NotReady, 부품 오류.
using PathPickerFactory =
    Delegate<Result<SharedPtr<ui::Element>>(const AssetPickerArgs&, PathPickerConfig&&)>;

// 경로 선택기 공장 확장이다(Docs/Design/RocksStrata 38장 세부 5 — UE ContentBrowser
// CreatePathPicker). AssetBrowser 모듈이 Startup에서 하나 등록한다. lease는 등록한 모듈의 코드
// lease다.
//
// 사용 예(AssetBrowser 모듈 Startup):
//   auto token = shell->Extensions().RegisterPathPicker(
//       {.make = PathPickerFactory::CreateStatic(&MakePathPicker), .lease = context.Lease()});
struct PathPickerExtension {
    PathPickerFactory make{};
    ModuleLease lease{};
};

} // namespace rocks::editor
