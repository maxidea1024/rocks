#pragma once

#include <EditorFramework/Shell/AssetPickerConfig.h>

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class Allocator;
class TypeRegistry;

} // namespace rocks

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class AssetThumbnailService;
class EditorAssetSession;

// 에셋 선택기를 만들 재료다(Docs/Design/RocksStrata 33.13절 4). 셸이 채워
// ShellExtensions::MakeAssetPicker로 넘긴다. assets·types·kinds·shaper는 선택기보다 오래 산다.
// lease는 ShellExtensions가 채우는 확장 lease 사본이다 — 선택기가 쥐어 자기 코드를 보존한다.
struct AssetPickerArgs {
    Allocator* allocator = nullptr;
    EditorAssetSession* assets = nullptr;
    TypeRegistry* types = nullptr;
    const AssetKindRegistry* kinds = nullptr;
    // 타일 썸네일 서비스다(없으면 null — 종류 그림만 보인다, 52장).
    AssetThumbnailService* thumbnails = nullptr;
    SharedPtr<ui::TextShaper> shaper{};
    ModuleLease lease{};
};

// 에셋 선택기 공장이다. 오류: 재료가 모자람 NotReady, 부품 오류.
using AssetPickerFactory =
    Delegate<Result<SharedPtr<ui::Element>>(const AssetPickerArgs&, AssetPickerConfig&&)>;

// 에셋 선택기 공장 확장이다(33.13절 4 — UE IContentBrowserSingleton::CreateAssetPicker).
// AssetBrowser 모듈이 Startup에서 하나 등록한다. lease는 등록한 모듈의 코드 lease다.
//
// 사용 예(AssetBrowser 모듈 Startup):
//   auto token = shell->Extensions().RegisterAssetPicker(
//       {.make = AssetPickerFactory::CreateStatic(&MakeAssetPicker), .lease = context.Lease()});
struct AssetPickerExtension {
    AssetPickerFactory make{};
    ModuleLease lease{};
};

} // namespace rocks::editor
