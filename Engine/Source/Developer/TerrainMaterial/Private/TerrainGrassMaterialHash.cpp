// grass map의 생성 키에 드는 머티리얼 해시(Docs/Design/Terrain 6.8.2절).
#include "TerrainGrassMaterialHash.h"

#include "TerrainGatheredMaterial.h"

#include <AssetNugget/NuggetKey.h>
#include <AssetNugget/NuggetReferenceWriter.h>
#include <AssetNugget/NuggetReflected.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Text/String.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialSchema/MaterialTraitsDesc.generated.h>
#include <NodeGraph/GraphSemantic.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/ObjectRegistry.h>
#include <TerrainMaterial/TerrainGrassMaterial.h>

namespace rocks {

namespace {

constexpr StringView GrassMaterialHashDomain = "RocksTerrainGrassMaterial";

// 다른 필드에서 계산한 테이블과 쿠킹 데이터다. 저장이나 쿠킹이 다시 채워, 넣으면 뜻이 같은
// instance의 해시가 달라진다.
constexpr StringView GrassMaterialComputedFields[] = {
    "subsurfaceProfiles",        "layerTextures",
    "layerCollections",          "layerSubsurfaceProfiles",
    "layerSparseVolumeTextures", "layerVirtualTextures",
    "layerToonProfiles",         "layerSpecularProfiles",
    "layerPhysicalMaterials",    "staticPermutation",
};

// 객체 참조를 패키지의 AssetId와 객체 경로로 쓴다.
class GrassMaterialReferences final : public NuggetReferenceWriter {
public:
    GrassMaterialReferences(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
        : registry_(registry), access_(access) {
    }

    Result<void> Write(NuggetKeyWriter& writer, ObjectHandle object) noexcept override {
        auto outermost = registry_.GetOutermost(access_, object);
        if (!outermost) {
            return Result<void>::Failure(outermost.Error());
        }

        auto borrow = registry_.Resolve<Package>(access_, outermost.Value());
        auto package = borrow ? borrow.Value().Get() : Result<Package*>::Failure(borrow.Error());
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        String path(TerrainAllocator());
        if (auto got = registry_.GetObjectPath(access_, object, path); !got) {
            return got;
        }

        writer.WriteGuid(package.Value()->Id().value);
        writer.WriteString(path.View());
        return writer.Error();
    }

private:
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
};

// 잎에서 루트까지 instance마다 필드 전체를 쓴다. 사슬의 길이는 모으기가 이미 확인했다.
Result<void> WriteGrassMaterialInstances(NuggetKeyWriter& writer,
                                         const MaterialCookGatherContext& context,
                                         ObjectHandle material, ObjectHandle root) noexcept {
    ObjectRegistry& registry = *context.registry;
    GrassMaterialReferences references(registry, context.access);
    for (ObjectHandle current = material; current != root;) {
        ObjectHandle parent;
        {
            auto borrow = registry.Resolve<MaterialInstance>(context.access, current);
            auto instance =
                borrow ? borrow.Value().Get() : Result<MaterialInstance*>::Failure(borrow.Error());
            if (!instance) {
                return Result<void>::Failure(instance.Error());
            }

            parent = instance.Value()->parent.Handle();
        }

        const auto target =
            reflection_text::AssignmentTarget::Live(registry, context.access, current);
        if (auto written =
                WriteReflected(writer, target, {GrassMaterialComputedFields, &references});
            !written) {
            return written;
        }

        current = parent;
    }

    return Result<void>::Success();
}

Result<void> WriteGrassMaterialTraits(NuggetKeyWriter& writer,
                                      const MaterialCookGatherContext& context,
                                      const Material& root) noexcept {
    ObjectRegistry& registry = *context.registry;
    auto type = registry.Types().AcquireValueType(GeneratedType<material::MaterialTraitsDesc>::Id(),
                                                  TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    material::MaterialTraitsDesc traits = root.traits;
    return WriteReflected(writer, reflection_text::AssignmentTarget::Value(registry, context.access,
                                                                           type.Value(), &traits,
                                                                           TerrainAllocator()));
}

// 함수 instance가 덮은 값이다. 테이블은 이미 정렬돼 있다.
void WriteGrassFunctionOverrides(
    NuggetKeyWriter& writer,
    Span<const material::MaterialFunctionParameterOverride> overrides) noexcept {
    writer.WriteList(overrides.Size());
    for (const material::MaterialFunctionParameterOverride& entry : overrides) {
        writer.WriteGuid(entry.parameterId);
        writer.WriteList(entry.callPath.Size());
        for (const Guid& call : entry.callPath) {
            writer.WriteGuid(call);
        }

        writer.WriteU32(static_cast<uint32>(entry.type));
        for (const double value : entry.values) {
            writer.WriteF64(value);
        }

        writer.WriteGuid(entry.texture);
        // 글꼴의 페이지만 바꿔도 풀을 다시 만든다.
        if (entry.type == material::MaterialParameterType::Font) {
            writer.WriteU32(static_cast<uint32>(entry.fontPage));
        }
    }
}

// 루트 그래프와 모은 그래프의 의미 해시다. 모은 순서는 노드의 순서를 따르므로 id 순서로 쓴다.
Result<void> WriteGrassMaterialGraphs(NuggetKeyWriter& writer,
                                      const MaterialCookGatherContext& context,
                                      const TerrainGatheredMaterial& gathered) noexcept {
    // 머티리얼 schema를 등록하지 않는다. 그것은 번역 키용이라 파라미터 기본값을 뺀다.
    nodegraph::NodeTypeRegistry types(TerrainAllocator(), *context.registry->Names());
    if (auto initialized = types.Initialize(); !initialized) {
        return initialized;
    }

    auto root = nodegraph::ComputeSemanticHash(gathered.root->graph, types, TerrainAllocator());
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    writer.WriteDigest(root.Value());
    Array<const material::MaterialGraphSnapshot*> graphs(TerrainAllocator());
    for (usize index = 0; index < gathered.sources.GraphCount(); ++index) {
        if (auto added = graphs.TryPushBack(&gathered.sources.Graph(index)); !added) {
            return added;
        }
    }

    algo::Sort(graphs.View(), [](const material::MaterialGraphSnapshot* left,
                                 const material::MaterialGraphSnapshot* right) noexcept {
        return GuidLess(left->asset, right->asset);
    });
    writer.WriteList(graphs.Size());
    for (const material::MaterialGraphSnapshot* graph : graphs) {
        auto hash = nodegraph::ComputeSemanticHash(*graph->document, types, TerrainAllocator());
        if (!hash) {
            return Result<void>::Failure(hash.Error());
        }

        writer.WriteGuid(graph->asset);
        writer.WriteDigest(hash.Value());
        WriteGrassFunctionOverrides(writer, graph->overrides);
    }

    return writer.Error();
}

// 그래프가 쓰는 aggregate의 칸이다. 잇지 않은 칸은 기본값을 내므로 그 값도 번역의 입력이다.
Result<void> WriteGrassMaterialAggregates(NuggetKeyWriter& writer,
                                          const MaterialCookSources& sources) noexcept {
    for (const MaterialCookReference& reference : sources.References()) {
        if (reference.role != material::MaterialAssetReferenceRole::Aggregate) {
            continue;
        }

        // References는 (역할, 에셋 id) 순서라 해시가 노드의 순서를 따르지 않는다.
        const material::MaterialAggregateSnapshot* aggregate =
            sources.FindAggregate(reference.asset.value);
        writer.WriteGuid(reference.asset.value);
        writer.WriteBool(aggregate != nullptr);
        if (aggregate == nullptr) {
            continue;
        }

        writer.WriteList(aggregate->attributes.Size());
        for (const material::MaterialAggregateSnapshotAttribute& attribute :
             aggregate->attributes) {
            writer.WriteString(attribute.name);
            writer.WriteU32(static_cast<uint32>(attribute.type));
            writer.WriteGuid(attribute.aggregate);
            for (const float value : attribute.defaultValue) {
                writer.WriteF64(static_cast<double>(value));
            }
        }
    }

    return writer.Error();
}

} // namespace

Result<ContentHash> TerrainGrassMaterialHash(const MaterialCookGatherContext& context,
                                             ObjectHandle material,
                                             const TerrainGatheredMaterial& gathered) noexcept {
    NuggetKeyWriter writer;
    writer.WriteString(GrassMaterialHashDomain);
    writer.WriteU32(TerrainGrassMaterial::HashVersion);
    auto written = WriteGrassMaterialInstances(writer, context, material, gathered.inputs.root);
    if (written) {
        written = WriteGrassMaterialTraits(writer, context, *gathered.root);
    }

    if (written) {
        written = WriteGrassMaterialGraphs(writer, context, gathered);
    }

    if (written) {
        written = WriteGrassMaterialAggregates(writer, gathered.sources);
    }

    return written ? writer.Finish() : Result<ContentHash>::Failure(written.Error());
}

} // namespace rocks
