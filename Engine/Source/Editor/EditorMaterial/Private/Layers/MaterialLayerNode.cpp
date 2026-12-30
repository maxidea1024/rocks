#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialLayerNode.h"

#include <Core/Move.h>
#include <MaterialCook/MaterialLayerStackView.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::editor {

namespace {

constexpr StringView DefaultLayersField = "defaultLayers";

Result<void> WriteFunction(Allocator& allocator, StringView field, Guid function,
                           nodegraph::NodePropertyWriter& out) noexcept {
    const TypeSchema& schema = GeneratedType<material::MaterialAssetReference>::Schema();
    nodegraph::NodePropertyWriter reference(allocator, schema);
    if (auto written = reference.WriteGuid("assetId", function); !written) {
        return written;
    }

    auto bytes = reference.Finish();
    return bytes ? out.WriteRecord(field, schema, bytes.Value().View())
                 : Result<void>::Failure(bytes.Error());
}

Result<Array<uint8>> WriteLayer(Allocator& allocator, const MaterialLayerView& layer) noexcept {
    nodegraph::NodePropertyWriter out(allocator,
                                      GeneratedType<material::LayerStackLayer>::Schema());
    Result<void> written = out.WriteGuid("layerId", layer.value.layerId);
    if (written) {
        written = WriteFunction(allocator, "layer", layer.value.layer, out);
    }

    if (written) {
        written = WriteFunction(allocator, "blend", layer.value.blend, out);
    }

    if (written) {
        written = out.WriteBool("visible", layer.value.visible);
    }

    if (written) {
        written = out.WriteText("displayName", layer.displayName.View());
    }

    if (written) {
        written = out.WriteBool("restrictToLayerRelatives", layer.restrictsLayer);
    }

    if (written) {
        written = out.WriteBool("restrictToBlendRelatives", layer.restrictsBlend);
    }

    return written ? out.Finish() : Result<Array<uint8>>::Failure(written.Error());
}

} // namespace

Result<void> WriteMaterialNodeLayers(Allocator& allocator, const MaterialLayerStackView& stack,
                                     nodegraph::NodePropertyWriter& out) noexcept {
    Array<Array<uint8>> layers(allocator);
    for (const MaterialLayerView& layer : stack.layers) {
        auto record = WriteLayer(allocator, layer);
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        if (auto added = layers.TryPushBack(Move(record.Value())); !added) {
            return added;
        }
    }

    const TypeSchema& schema = GeneratedType<material::LayerStackDefaults>::Schema();
    nodegraph::NodePropertyWriter defaults(allocator, schema);
    if (auto written = defaults.WriteRecordArray(
            "layers", GeneratedType<material::LayerStackLayer>::Schema(), layers.View());
        !written) {
        return written;
    }

    auto bytes = defaults.Finish();
    return bytes ? out.WriteRecord(DefaultLayersField, schema, bytes.Value().View())
                 : Result<void>::Failure(bytes.Error());
}

Result<Array<uint8>> ReplaceMaterialNodeLayers(Allocator& allocator, Span<const uint8> record,
                                               const TypeSchema& schema,
                                               const MaterialLayerStackView& stack) noexcept {
    using RecordResult = Result<Array<uint8>>;
    auto reader = nodegraph::NodePropertyReader::Open(allocator, record, schema);
    if (!reader) {
        return RecordResult::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    Result<void> written = WriteMaterialNodeLayers(allocator, stack, writer);
    if (written) {
        const StringView replaced[] = {DefaultLayersField};
        written = writer.CopyFieldsExcept(reader.Value(), replaced);
    }

    return written ? writer.Finish() : RecordResult::Failure(written.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
