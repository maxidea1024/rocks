#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialConvertEntries.h"

#include "MaterialOperatorEdit.h"
#include "MaterialRecordItems.h"

#include <Core/Move.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.h>
#include <MaterialSchema/Nodes/Math/ConvertMapping.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertMapping.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::editor {

namespace {

using material::ConvertValueType;
using nodegraph::NodePropertyWriter;

struct ConvertPreset {
    // GraphActionEntry::hostItem이다. 문서나 설정에 적지 않는다.
    Guid item;
    StringView name;
    StringView toolTip;
    ConvertValueType vector;
    uint32 components;
    // 벡터를 만든다(아니면 나눈다).
    bool isMake;
};

// UE와 같은 차례다.
constexpr ConvertPreset ConvertPresets[] = {
    {{0x436f6e7665727430, 1},
     "Make Vector2",
     "Adds a Make Vector2 Node",
     ConvertValueType::Vector2,
     2,
     true},
    {{0x436f6e7665727430, 2},
     "Make Vector3",
     "Adds a Make Vector3 Node",
     ConvertValueType::Vector3,
     3,
     true},
    {{0x436f6e7665727430, 3},
     "Make Vector4",
     "Adds a Make Vector4 Node",
     ConvertValueType::Vector4,
     4,
     true},
    {{0x436f6e7665727430, 4},
     "Break Float2",
     "Adds a Break Float2 Node",
     ConvertValueType::Vector2,
     2,
     false},
    {{0x436f6e7665727430, 5},
     "Break Float3",
     "Adds a Break Float3 Node",
     ConvertValueType::Vector3,
     3,
     false},
    {{0x436f6e7665727430, 6},
     "Break Float4",
     "Adds a Break Float4 Node",
     ConvertValueType::Vector4,
     4,
     false},
};

const ConvertPreset* FindPreset(Guid item) noexcept {
    for (const ConvertPreset& preset : ConvertPresets) {
        if (preset.item == item) {
            return &preset;
        }
    }

    return nullptr;
}

// field에 타입이 type인 핀 count개를 쓴다.
Result<void> WritePins(Allocator& allocator, StringView field, const TypeSchema& element,
                       ConvertValueType type, uint32 count, NodePropertyWriter& writer) noexcept {
    Array<Array<uint8>> items(allocator);
    for (uint32 index = 0; index < count; ++index) {
        NodePropertyWriter item(allocator, element);
        auto written = item.WriteEnum("type", type);
        if (written) {
            written = AddRecordItem(item, items);
        }

        if (!written) {
            return written;
        }
    }

    return writer.WriteRecordArray(field, element, items.View());
}

// 벡터의 성분마다 같은 차례의 Scalar 핀과 잇는다.
Result<void> WriteMappings(Allocator& allocator, const ConvertPreset& preset,
                           NodePropertyWriter& writer) noexcept {
    const TypeSchema& schema = GeneratedType<material::ConvertMapping>::Schema();
    Array<Array<uint8>> items(allocator);
    for (uint32 index = 0; index < preset.components; ++index) {
        NodePropertyWriter item(allocator, schema);
        auto written =
            item.WriteInteger(preset.isMake ? "inputIndex" : "inputComponentIndex", index);
        if (written) {
            written =
                item.WriteInteger(preset.isMake ? "outputComponentIndex" : "outputIndex", index);
        }

        if (written) {
            written = AddRecordItem(item, items);
        }

        if (!written) {
            return written;
        }
    }

    return writer.WriteRecordArray("convertMappings", schema, items.View());
}

} // namespace

Result<void> AppendMaterialConvertEntries(const nodegraph::GraphActionEntry& convert,
                                          Array<nodegraph::GraphActionEntry>& out) noexcept {
    for (const ConvertPreset& preset : ConvertPresets) {
        nodegraph::GraphActionEntry entry = convert;
        entry.displayName = preset.name;
        entry.tooltip = preset.toolTip;
        entry.hostItem = preset.item;
        entry.order = static_cast<uint32>(out.Size());
        if (auto added = out.TryPushBack(entry); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<bool> FillNewConvert(Allocator& allocator, const material::MaterialNodeCatalog& catalog,
                            const nodegraph::GraphNodePrepareArgs& args,
                            Array<uint8>& properties) noexcept {
    const ConvertPreset* preset = FindPreset(args.hostItem);
    const material::MaterialNodeDefinition* definition = catalog.Find(args.type.type);
    if (preset == nullptr || definition == nullptr ||
        !(definition->type == MaterialConvertNodeType)) {
        return Result<bool>::Success(false);
    }

    NodePropertyWriter writer(allocator, definition->propertiesSchema());
    const ConvertValueType inputType = preset->isMake ? ConvertValueType::Scalar : preset->vector;
    const ConvertValueType outputType = preset->isMake ? preset->vector : ConvertValueType::Scalar;
    auto written = writer.WriteText("nodeName", preset->name);
    if (written) {
        written =
            WritePins(allocator, "convertInputs", GeneratedType<material::ConvertInput>::Schema(),
                      inputType, preset->isMake ? preset->components : 1, writer);
    }

    if (written) {
        written =
            WritePins(allocator, "convertOutputs", GeneratedType<material::ConvertOutput>::Schema(),
                      outputType, preset->isMake ? 1 : preset->components, writer);
    }

    if (written) {
        written = WriteMappings(allocator, *preset, writer);
    }

    if (!written) {
        return Result<bool>::Failure(written.Error());
    }

    auto record = writer.Finish();
    if (!record) {
        return Result<bool>::Failure(record.Error());
    }

    properties = Move(record.Value());
    return Result<bool>::Success(true);
}

Result<void> AppendConnectableConvertEntries(Allocator& allocator,
                                             const material::MaterialNodeCatalog& catalog,
                                             const nodegraph::GraphMenuQuery& query,
                                             Span<const nodegraph::GraphActionEntry> entries,
                                             Array<nodegraph::GraphActionEntry>& out) noexcept {
    const auto prepare = nodegraph::GraphNodePrepare::CreateLambda(
        [&allocator, &catalog](const nodegraph::GraphNodePrepareArgs& args,
                               Array<uint8>& properties) noexcept {
            const Result<bool> filled = FillNewConvert(allocator, catalog, args, properties);
            return filled ? Result<void>::Success() : Result<void>::Failure(filled.Error());
        });
    nodegraph::GraphMenuQuery probe = query;
    probe.prepareNode = &prepare;
    for (const nodegraph::GraphActionEntry& entry : entries) {
        if (!query.fromPins.IsEmpty()) {
            const auto block = nodegraph::CheckGraphAction(probe, entry, allocator);
            if (!block) {
                return Result<void>::Failure(block.Error());
            }

            if (block.Value() != nodegraph::GraphActionBlock::None) {
                continue;
            }
        }

        if (auto added = out.TryPushBack(entry); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
