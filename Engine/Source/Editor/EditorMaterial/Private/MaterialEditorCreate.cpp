#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorCreate.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// 새 머티리얼 그래프 적용의 mutator source다(기록하지 않는 한 번 적용 — 값은 통지 구분에만 쓴다).
constexpr uint64 NewMaterialGraphSource = 1;

// 새 그래프 만들기 실패 때 document·layout을 빈 상태로 되돌린다.
void ClearNewMaterialGraph(nodegraph::GraphDocument& document,
                           nodegraph::GraphDocumentLayout& layout) noexcept {
    document.graphs.Clear();
    document.mainGraph = Guid{};
    document.domain = Name{};
    document.documentFormatVersion = nodegraph::GraphDocumentFormatVersion;
    layout.graphs.Clear();
}

// 빈 document·layout에 도메인과 Main 그래프 하나, 그 배치 그래프를 두고 기본 노드를 적용한다.
Result<void> BuildNewMaterialGraph(const nodegraph::NodeTypeRegistry& registry,
                                   const nodegraph::GraphSchema& schema, Name domain,
                                   nodegraph::GraphDocument& document,
                                   nodegraph::GraphDocumentLayout& layout) noexcept {
    nodegraph::RandomGraphIdSource ids;
    auto mainId = ids.Next();
    if (!mainId) {
        return Result<void>::Failure(mainId.Error());
    }

    document.domain = domain;
    document.documentFormatVersion = nodegraph::GraphDocumentFormatVersion;
    document.mainGraph = mainId.Value();
    nodegraph::Graph mainGraph(document.graphs.GetAllocator());
    mainGraph.id = mainId.Value();
    mainGraph.role = nodegraph::GraphRole::Main;
    if (auto pushed = document.graphs.TryPushBack(Move(mainGraph)); !pushed) {
        return pushed;
    }

    nodegraph::GraphLayout mainLayout(layout.graphs.GetAllocator());
    mainLayout.graph = mainId.Value();
    if (auto pushed = layout.graphs.TryPushBack(Move(mainLayout)); !pushed) {
        return pushed;
    }

    nodegraph::GraphMutator mutator(document, layout, registry, ids);
    if (auto initialized = mutator.Initialize(); !initialized) {
        return initialized;
    }

    nodegraph::GraphCommandList commands(document.graphs.GetAllocator());
    if (auto made =
            schema.CreateDefaultNodes(nodegraph::GraphRole::Main, mainId.Value(), ids, commands);
        !made) {
        return made;
    }

    auto applied = mutator.Execute(NewMaterialGraphSource, mutator.Revision(), commands);
    if (!applied) {
        return Result<void>::Failure(applied.Error());
    }

    return Result<void>::Success();
}

} // namespace

Result<void> FillNewMaterialGraph(const nodegraph::NodeTypeRegistry& registry,
                                  nodegraph::GraphDocument& document,
                                  nodegraph::GraphDocumentLayout& layout) noexcept {
    // 새 대표 객체를 몰래 덮어쓰지 않는다.
    if (!document.graphs.IsEmpty() || document.mainGraph != Guid{} || !layout.graphs.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto domain = registry.Names().TryIntern(material::MaterialDomainName);
    if (!domain) {
        return Result<void>::Failure(domain.Error());
    }

    const nodegraph::GraphSchema* schema = registry.FindSchema(domain.Value());
    if (schema == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto built = BuildNewMaterialGraph(registry, *schema, domain.Value(), document, layout);
        !built) {
        ClearNewMaterialGraph(document, layout);
        return built;
    }

    return Result<void>::Success();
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

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
