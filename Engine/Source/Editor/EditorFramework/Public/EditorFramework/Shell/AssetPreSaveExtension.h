#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <EditorBackend/AssetEditing/AssetPreSaveHook.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 에셋 타입 하나의 저장 전 hook 확장이다(Docs/Design/MaterialEditor 5.4절 — UE UObject::PreSave).
// 편집기 모듈이 Startup에서 등록한다. type은 대표 객체의 정확한 타입이다. lease는 등록한 모듈의
// 코드 lease다(등록이 남은 동안 hook 코드를 보존한다).
//
// 사용 예(머티리얼 편집기 모듈 Startup):
//   auto token = shell->Extensions().RegisterAssetPreSave(
//       {.type = ObjectTypeIdOf<Material>(),
//        .hook = AssetPreSaveHook::CreateRaw(this, &EditorMaterialModule::SyncReferences),
//        .lease = context.Lease()});
struct AssetPreSaveExtension {
    TypeId type{};
    AssetPreSaveHook hook{};
    ModuleLease lease{};
};

} // namespace rocks::editor
