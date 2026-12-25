#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorCreate.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/GraphEditing/NewGraphDocument.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<void> FillNewMaterialGraph(const nodegraph::NodeTypeRegistry& registry,
                                  nodegraph::GraphDocument& document,
                                  nodegraph::GraphDocumentLayout& layout) noexcept {
    return FillNewGraphDocument(registry, material::MaterialDomainName,
                                NewGraphContent::DefaultNodes, document, layout);
}

Result<void> FillNewMaterial(const nodegraph::NodeTypeRegistry& registry,
                             const AssetCreateInitArgs& args) noexcept {
    const auto fail = [&args](ErrorCode error) noexcept {
        if (args.failure != nullptr) {
            *args.failure = AssetDiagnostic{};
            args.failure->error = error;
            args.failure->asset = args.asset;
        }

        return Result<void>::Failure(error);
    };

    ObjectRegistry& objects = args.packages.Registry();
    // 그래프 Name은 패키지 Registry의 pool로 저장된다(편집기 catalog도 같은 pool로 만든다).
    if (objects.Names() != &registry.Names()) {
        return fail(ErrorCode::InvalidArgument);
    }

    auto borrowed = objects.ResolveForWrite<Material>(args.packages.Access(), args.object);
    if (!borrowed) {
        return fail(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return fail(pointer.Error());
    }

    Material& material = *pointer.Value();
    if (auto filled = FillNewMaterialGraph(registry, material.graph, material.layout); !filled) {
        return fail(filled.Error());
    }

    // 새 머티리얼은 정적 메시에 쓴다(미리보기 도형도 정적 메시다). 정점 입력이 하나도 없으면
    // 셰이더가 컴파일되지 않아 기본 머티리얼로 그려진다.
    auto staticMesh = objects.Names()->TryIntern(material::StaticMeshVertexInputName);
    if (!staticMesh) {
        return fail(staticMesh.Error());
    }

    if (auto added = material::AddVertexInput(material.usage, staticMesh.Value()); !added) {
        return fail(added.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
