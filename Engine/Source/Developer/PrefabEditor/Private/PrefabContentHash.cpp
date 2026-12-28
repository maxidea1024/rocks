#include "PrefabContentHash.h"

#include <AssetNugget/NuggetKey.h>
#include <Prefab/PrefabAsset.generated.h>
#include <WorldBodyEditor/WorldBodyContentHash.h>

namespace rocks::prefab_cook {

namespace {

// 넣는 것이나 차례를 바꾸면 올린다. prefab 처리기의 버전 Guid도 바꾼다(재사용한 항목은 옛 해시다).
constexpr uint32 PrefabContentVersion = 1;

void WriteGuids(NuggetKeyWriter& writer, Span<const Guid> values) noexcept {
    writer.WriteList(values.Size());
    for (const Guid& value : values) {
        writer.WriteGuid(value);
    }
}

void WriteNumbers(NuggetKeyWriter& writer, Span<const uint32> values) noexcept {
    writer.WriteList(values.Size());
    for (const uint32 value : values) {
        writer.WriteU32(value);
    }
}

void WriteAddress(NuggetKeyWriter& writer, const PrefabNodeAddress& address) noexcept {
    WriteGuids(writer, address.instancePath.View());
    writer.WriteGuid(address.node);
}

void WriteTransform(NuggetKeyWriter& writer, const Transform& value) noexcept {
    const double numbers[] = {value.rotation.x,    value.rotation.y,    value.rotation.z,
                              value.rotation.w,    value.translation.x, value.translation.y,
                              value.translation.z, value.scale.x,       value.scale.y,
                              value.scale.z};
    for (const double number : numbers) {
        writer.WriteF64(number);
    }
}

void WritePaths(NuggetKeyWriter& writer, const PrefabCookedFields& fields) noexcept {
    writer.WriteList(fields.cookedPaths.Size());
    for (const PrefabCookedPath& row : fields.cookedPaths) {
        WriteGuids(writer, row.path.View());
        WriteGuids(writer, row.entityPath.View());
        writer.WriteList(row.transforms.Size());
        for (const Transform& transform : row.transforms) {
            WriteTransform(writer, transform);
        }

        writer.WriteGuid(row.prefab.value);
    }

    WriteNumbers(writer, fields.cookedNodePaths.View());
    writer.WriteList(fields.cookedAliases.Size());
    for (const PrefabCookedAlias& row : fields.cookedAliases) {
        WriteAddress(writer, row.from);
        WriteAddress(writer, row.to);
    }

    writer.WriteList(fields.cookedPathAliases.Size());
    for (const PrefabCookedPathAlias& row : fields.cookedPathAliases) {
        WriteGuids(writer, row.from.View());
        WriteGuids(writer, row.to.View());
    }
}

} // namespace

Result<ContentHash> HashPrefabContent(const PrefabCookedFields& fields) noexcept {
    NuggetKeyWriter writer;
    writer.WriteString("PrefabContent");
    writer.WriteU32(PrefabContentVersion);
    WriteWorldBodyContent(writer, fields.body.View(), fields.bodyTypes.View(),
                          fields.bodySubobjects.View());
    writer.WriteList(fields.nodeInfo.Size());
    for (const PrefabNodeInfo& row : fields.nodeInfo) {
        writer.WriteGuid(row.node);
        writer.WriteU32(static_cast<uint32>(row.kind));
        writer.WriteGuid(row.subobject);
    }

    // 그래프의 지문 표는 위의 합집합이 덮는다.
    writer.WriteList(fields.cookedGraphs.Size());
    for (const PrefabCookedGraph& graph : fields.cookedGraphs) {
        writer.WriteU32(graph.byteCount);
        writer.WriteU32(graph.nodeCount);
        WriteNumbers(writer, graph.imports.View());
    }

    WritePaths(writer, fields);
    return writer.Finish();
}

} // namespace rocks::prefab_cook
