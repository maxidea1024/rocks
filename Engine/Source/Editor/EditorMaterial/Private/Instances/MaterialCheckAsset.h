#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCheckGraph.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

// self-test가 새 에셋을 만드는 동안(EditorAssetSession::CreateAsset의 init) 그 그래프를 채운다.
// T는 graph와 layout이 있는 에셋(Material, MaterialFunction)이고 build는
// Result<void>(MaterialCheckGraph&, T&)다. 오류: 객체 조회의 오류, build의 오류.
//
// 사용 예:
//   return FillMaterialCheckAsset<Material>(allocator, catalog, args,
//       [&](MaterialCheckGraph& graph, Material& material) noexcept { ... return graph.Finish();
//       });
template <class T, class Build>
Result<void> FillMaterialCheckAsset(Allocator& allocator, const MaterialCookCatalog& catalog,
                                    const AssetCreateInitArgs& args, const Build& build) noexcept {
    ObjectRegistry& objects = args.packages.Registry();
    auto borrowed = objects.ResolveForWrite<T>(args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    MaterialCheckGraph graph(allocator, catalog, *objects.Names(), pointer.Value()->graph,
                             pointer.Value()->layout);
    return build(graph, *pointer.Value());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
