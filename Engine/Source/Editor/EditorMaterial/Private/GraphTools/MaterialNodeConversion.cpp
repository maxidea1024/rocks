#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeConversion.h"

#include "../MaterialNodeAssets.h"
#include "MaterialNodeDraft.h"

#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialParameterName.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::editor {

namespace {

using material::IrTextureKind;
using material::MaterialNodeDefinition;
using nodegraph::NodePropertyReader;
using nodegraph::NodePropertyWriter;

constexpr usize ConversionChannels = 4;
constexpr StringView ConversionParameterName = "parameterName";
constexpr StringView ConversionParameterId = "parameterId";

// 노드가 값을 담는 모양이다.
enum class NodeValueForm : uint8 {
    // 옮길 값이 없다.
    None,
    // float 필드들이다.
    Floats,
    // bool 필드들이다.
    Bools,
    // LinearColor 필드 하나다.
    Color,
    // Vec4d 필드 하나다.
    Doubles
};

// 값의 모양과 필드 이름이다. Color와 Doubles는 첫 이름만 쓴다.
struct NodeValueFields {
    NodeValueForm form = NodeValueForm::None;
    StringView fields[ConversionChannels] = {};
    // 넷째 값이 뜻이 없다(Constant3).
    bool ignoresAlpha = false;
};

constexpr NodeValueFields NoValue{};
constexpr NodeValueFields ConstantValue{NodeValueForm::Floats, {"r"}};
constexpr NodeValueFields Constant2Value{NodeValueForm::Floats, {"r", "g"}};
constexpr NodeValueFields Constant3Value{NodeValueForm::Color, {"constant"}, true};
constexpr NodeValueFields Constant4Value{NodeValueForm::Color, {"constant"}};
constexpr NodeValueFields MaskValue{NodeValueForm::Bools, {"r", "g", "b", "a"}};
constexpr NodeValueFields ScalarDefault{NodeValueForm::Floats, {"defaultValue"}};
constexpr NodeValueFields ColorDefault{NodeValueForm::Color, {"defaultValue"}};
constexpr NodeValueFields DoubleDefault{NodeValueForm::Doubles, {"defaultValue"}};
constexpr NodeValueFields MaskDefault{NodeValueForm::Bools,
                                      {"defaultR", "defaultG", "defaultB", "defaultA"}};

constexpr StringView ColorChannelNames[ConversionChannels] = {"r", "g", "b", "a"};
constexpr StringView VectorChannelNames[ConversionChannels] = {"x", "y", "z", "w"};

struct ConversionRow {
    StringView from;
    MaterialNodeConversion conversion;
    StringView to;
    NodeValueFields source = NoValue;
    NodeValueFields target = NoValue;
    // to가 텍스처를 담으면 그 참조 필드다. 샘플러 종류를 다시 정한다.
    StringView texture = {};
};

constexpr StringView TextureSampleType = "Material.TextureSample";
constexpr StringView TextureField = "texture";

// 변환 표다(13.4절). 이름과 형이 같은 필드는 표에 없어도 옮긴다.
constexpr ConversionRow ConversionRows[] = {
    {"Material.Constant", MaterialNodeConversion::Parameter, "Material.ScalarParameter",
     ConstantValue, ScalarDefault},
    {"Material.Constant2", MaterialNodeConversion::Parameter, "Material.VectorParameter",
     Constant2Value, ColorDefault},
    {"Material.Constant3", MaterialNodeConversion::Parameter, "Material.VectorParameter",
     Constant3Value, ColorDefault},
    {"Material.Constant4", MaterialNodeConversion::Parameter, "Material.VectorParameter",
     Constant4Value, ColorDefault},
    {"Material.ComponentMask", MaterialNodeConversion::Parameter,
     "Material.StaticComponentMaskParameter", MaskValue, MaskDefault},
    {"Material.ParticleSubUv", MaterialNodeConversion::Parameter,
     "Material.TextureSampleParameterSubUv", NoValue, NoValue, TextureField},
    // 실제 종류는 텍스처가 정한다(TextureParameterTypes).
    {TextureSampleType, MaterialNodeConversion::Parameter, "Material.TextureSampleParameter2D",
     NoValue, NoValue, TextureField},
    {"Material.TextureObject", MaterialNodeConversion::Parameter, "Material.TextureObjectParameter",
     NoValue, NoValue, TextureField},
    {"Material.RuntimeVirtualTextureSample", MaterialNodeConversion::Parameter,
     "Material.RuntimeVirtualTextureSampleParameter"},
    {"Material.SparseVolumeTextureSample", MaterialNodeConversion::Parameter,
     "Material.SparseVolumeTextureSampleParameter"},
    {"Material.SparseVolumeTextureObject", MaterialNodeConversion::Parameter,
     "Material.SparseVolumeTextureObjectParameter"},

    {"Material.ScalarParameter", MaterialNodeConversion::Constant, "Material.Constant",
     ScalarDefault, ConstantValue},
    {"Material.VectorParameter", MaterialNodeConversion::Constant, "Material.Constant4",
     ColorDefault, Constant4Value},
    {"Material.TextureObjectParameter", MaterialNodeConversion::Constant, "Material.TextureObject",
     NoValue, NoValue, TextureField},
    {"Material.SparseVolumeTextureObjectParameter", MaterialNodeConversion::Constant,
     "Material.SparseVolumeTextureObject"},

    {TextureSampleType, MaterialNodeConversion::TextureObject, "Material.TextureObject", NoValue,
     NoValue, TextureField},
    {"Material.SparseVolumeTextureSample", MaterialNodeConversion::TextureObject,
     "Material.SparseVolumeTextureObject"},
    {"Material.TextureObject", MaterialNodeConversion::TextureSample, TextureSampleType, NoValue,
     NoValue, TextureField},
    {"Material.SparseVolumeTextureObject", MaterialNodeConversion::TextureSample,
     "Material.SparseVolumeTextureSample"},

    {"Material.VectorParameter", MaterialNodeConversion::Double, "Material.DoubleVectorParameter",
     ColorDefault, DoubleDefault},
    {"Material.DoubleVectorParameter", MaterialNodeConversion::Float, "Material.VectorParameter",
     DoubleDefault, ColorDefault},
};

// Texture Sample이 되는 파라미터의 종류다. 없는 모양은 표의 종류(2D)다.
struct TextureParameterType {
    IrTextureKind kind;
    StringView type;
};

constexpr TextureParameterType TextureParameterTypes[] = {
    {IrTextureKind::TextureCube, "Material.TextureSampleParameterCube"},
    {IrTextureKind::Texture2DArray, "Material.TextureSampleParameter2DArray"},
    {IrTextureKind::TextureCubeArray, "Material.TextureSampleParameterCubeArray"},
    {IrTextureKind::Texture3D, "Material.TextureSampleParameterVolume"},
};

const ConversionRow* FindConversionRow(StringView type,
                                       MaterialNodeConversion conversion) noexcept {
    for (const ConversionRow& row : ConversionRows) {
        if (row.conversion == conversion && row.from == type) {
            return &row;
        }
    }

    return nullptr;
}

struct NodeValue {
    // 없는 칸의 값이다(UE FLinearColor(R, G, 0) — a는 1).
    double channels[ConversionChannels] = {0.0, 0.0, 0.0, 1.0};
};

Result<void> ReadNodeValue(NodePropertyReader& reader, const NodeValueFields& shape,
                           NodeValue& out) noexcept {
    const auto store = [&out](usize channel, auto&& read) noexcept {
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        out.channels[channel] = static_cast<double>(read.Value());
        return Result<void>::Success();
    };

    if (shape.form == NodeValueForm::Color || shape.form == NodeValueForm::Doubles) {
        const bool isColor = shape.form == NodeValueForm::Color;
        auto nested =
            reader.OpenStruct(shape.fields[0], isColor ? GeneratedType<LinearColor>::Schema()
                                                       : GeneratedType<Vec4d>::Schema());
        if (!nested) {
            return Result<void>::Failure(nested.Error());
        }

        const usize count = shape.ignoresAlpha ? ConversionChannels - 1 : ConversionChannels;
        for (usize index = 0; index < count; ++index) {
            const Result<void> stored =
                isColor ? store(index, nested.Value().ReadFloat(ColorChannelNames[index], 0.0f))
                        : store(index, nested.Value().ReadDouble(VectorChannelNames[index], 0.0));
            if (!stored) {
                return Result<void>::Failure(stored.Error());
            }
        }

        return Result<void>::Success();
    }

    for (usize index = 0; index < ConversionChannels && !shape.fields[index].IsEmpty(); ++index) {
        const Result<void> stored = shape.form == NodeValueForm::Bools
                                        ? store(index, reader.ReadBool(shape.fields[index], false))
                                        : store(index, reader.ReadFloat(shape.fields[index], 0.0f));
        if (!stored) {
            return Result<void>::Failure(stored.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> WriteNodeValue(Allocator& allocator, NodePropertyWriter& writer,
                            const NodeValueFields& shape, const NodeValue& value) noexcept {
    if (shape.form == NodeValueForm::Color || shape.form == NodeValueForm::Doubles) {
        const bool isColor = shape.form == NodeValueForm::Color;
        const TypeSchema& schema =
            isColor ? GeneratedType<LinearColor>::Schema() : GeneratedType<Vec4d>::Schema();
        NodePropertyWriter nested(allocator, schema);
        for (usize index = 0; index < ConversionChannels; ++index) {
            const Result<void> written =
                isColor ? nested.WriteFloat(ColorChannelNames[index],
                                            static_cast<float>(value.channels[index]))
                        : nested.WriteDouble(VectorChannelNames[index], value.channels[index]);
            if (!written) {
                return Result<void>::Failure(written.Error());
            }
        }

        auto record = nested.Finish();
        return record ? writer.WriteRecord(shape.fields[0], schema, record.Value().View())
                      : Result<void>::Failure(record.Error());
    }

    for (usize index = 0; index < ConversionChannels && !shape.fields[index].IsEmpty(); ++index) {
        const double channel = value.channels[index];
        const Result<void> written =
            shape.form == NodeValueForm::Bools
                ? writer.WriteBool(shape.fields[index], channel != 0.0)
                : writer.WriteFloat(shape.fields[index], static_cast<float>(channel));
        if (!written) {
            return Result<void>::Failure(written.Error());
        }
    }

    return Result<void>::Success();
}

// 함께 만든 파라미터의 이름이다. 겹침은 종류마다 따로 본다.
struct ConvertedNames {
    explicit ConvertedNames(Allocator& allocator) noexcept : names(allocator) {
    }

    StringView type;
    Array<String> names;
};

// 옛 노드와 새 노드의 핀 대응이다.
struct ConvertedPins {
    explicit ConvertedPins(Allocator& allocator) noexcept : before(allocator), after(allocator) {
    }

    nodegraph::PinList before;
    nodegraph::PinList after;
};

// 노드들을 바꾸는 명령을 만든다.
class MaterialNodeConverter final {
public:
    MaterialNodeConverter(const MaterialGraphEditContext& context, const nodegraph::Graph& graph,
                          MaterialNodeAssets& assets, Array<MaterialConvertedNode>& converted,
                          nodegraph::GraphCommandList& commands) noexcept
        : context_(context), graph_(graph), assets_(assets), converted_(converted),
          commands_(commands), names_(context.allocator), pins_(context.allocator),
          places_(context.allocator) {
    }

    Result<void> Convert(const nodegraph::GraphNode& node, const MaterialNodeDefinition& definition,
                         const ConversionRow& row) noexcept {
        Allocator& allocator = context_.allocator;
        auto reader = NodePropertyReader::Open(allocator, node.properties.bytes.View(),
                                               definition.propertiesSchema());
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        const Result<StringView> type = TargetType(row, reader.Value());
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        MaterialNodeDraft draft(allocator);
        if (auto made = MakeMaterialNodeDraft(context_, type.Value(), {}, draft); !made) {
            return made;
        }

        if (auto written = WriteProperties(row, reader.Value(), draft); !written) {
            return written;
        }

        // 자리·크기·펼침·설명은 옛 노드의 것이다.
        if (const nodegraph::NodeLayout* layout =
                nodegraph::FindNodeLayout(context_.layout, graph_.id, node.id)) {
            if (auto copied = nodegraph::CloneNodeLayout(*layout, draft.layout); !copied) {
                return copied;
            }

            draft.layout.node = draft.node.id;
        }

        ConvertedPins pins(allocator);
        Result<void> collected = context_.view.CollectPins(graph_, node, pins.before);
        if (collected) {
            collected = context_.view.CollectPins(graph_, draft.node, pins.after);
        }

        if (collected) {
            collected = CopyInputValues(node, pins, draft.node);
        }

        if (collected) {
            collected = commands_.InsertNode(graph_.id, draft.node, draft.layout);
        }

        if (collected) {
            collected = converted_.TryPushBack({node.id, draft.node.id});
        }

        if (collected) {
            collected = pins_.TryPushBack(Move(pins));
        }

        if (!collected) {
            return collected;
        }

        auto placed = places_.InsertOrAssign(Guid(node.id), converted_.Size() - 1);
        return placed ? Result<void>::Success() : Result<void>::Failure(placed.Error());
    }

    // 옛 노드를 지우고 그 연결을 새 노드에 잇는다. 노드를 모두 바꾼 뒤에 부른다.
    Result<void> Finish() noexcept {
        if (converted_.IsEmpty()) {
            return Result<void>::Success();
        }

        Array<Guid> old(context_.allocator);
        for (const MaterialConvertedNode& node : converted_) {
            if (auto pushed = old.TryPushBack(node.before); !pushed) {
                return pushed;
            }
        }

        if (auto removed = commands_.RemoveNodes(graph_.id, old.View()); !removed) {
            return removed;
        }

        for (const nodegraph::GraphEdge& edge : graph_.edges) {
            const usize* from = places_.Find(edge.fromNode);
            const usize* to = places_.Find(edge.toNode);
            if (from == nullptr && to == nullptr) {
                continue;
            }

            nodegraph::GraphEdge moved = edge;
            if (from != nullptr) {
                moved.fromNode = converted_[*from].after;
                moved.fromPin = MovedOutput(pins_[*from], edge.fromPin);
            }

            if (to != nullptr) {
                moved.toNode = converted_[*to].after;
                moved.toPin = MovedInput(pins_[*to], edge.toPin);
            }

            // 갈 핀이 없으면 끊는다.
            if (moved.fromPin.IsNone() || moved.toPin.IsNone()) {
                continue;
            }

            if (auto added = commands_.InsertEdge(graph_.id, moved); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

private:
    // 새 노드의 종류다. Texture Sample은 텍스처의 모양이 정한다.
    Result<StringView> TargetType(const ConversionRow& row, NodePropertyReader& reader) noexcept {
        if (!(row.from == TextureSampleType) ||
            row.conversion != MaterialNodeConversion::Parameter) {
            return Result<StringView>::Success(StringView(row.to));
        }

        const Result<AssetId> texture = MaterialNodeAssets::ReadReference(reader, row.texture);
        if (!texture) {
            return Result<StringView>::Failure(texture.Error());
        }

        const auto kind = assets_.TextureKind(texture.Value());
        if (!kind) {
            return Result<StringView>::Failure(kind.Error());
        }

        for (const TextureParameterType& entry : TextureParameterTypes) {
            if (kind.Value() && *kind.Value() == entry.kind) {
                return Result<StringView>::Success(StringView(entry.type));
            }
        }

        return Result<StringView>::Success(StringView(row.to));
    }

    Result<void> WriteProperties(const ConversionRow& row, NodePropertyReader& source,
                                 MaterialNodeDraft& draft) noexcept {
        Allocator& allocator = context_.allocator;
        const TypeSchema& schema = draft.definition->propertiesSchema();
        NodePropertyWriter writer(allocator, schema);
        if (row.target.form != NodeValueForm::None) {
            NodeValue value;
            Result<void> moved = ReadNodeValue(source, row.source, value);
            if (moved) {
                moved = WriteNodeValue(allocator, writer, row.target, value);
            }

            if (!moved) {
                return moved;
            }
        }

        // 이름 없던 노드는 새 이름을 받는다. 파라미터끼리 바꾸면 아래에서 이름을 옮긴다.
        const MaterialNodeDefinition* before = context_.catalog.Find(SourceType(row));
        const auto isParameter = [](const MaterialNodeDefinition* definition) noexcept {
            return definition != nullptr &&
                   material::HasNodeFlag(definition->flags, material::MaterialNodeFlags::Parameter);
        };
        if (isParameter(draft.definition) && !isParameter(before)) {
            if (auto named = WriteParameterName(draft.definition->type, writer); !named) {
                return named;
            }
        }

        // 나머지는 옛 노드의 같은 필드, 없으면 새 노드의 처음 값이다.
        const StringView own[] = {ConversionParameterId};
        if (auto copied = writer.CopyMatchingFields(source, own); !copied) {
            return copied;
        }

        auto fresh =
            NodePropertyReader::Open(allocator, draft.node.properties.bytes.View(), schema);
        if (!fresh) {
            return Result<void>::Failure(fresh.Error());
        }

        if (auto copied = writer.CopyMatchingFields(fresh.Value(), {}); !copied) {
            return copied;
        }

        auto record = writer.Finish();
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        // fresh가 옛 바이트를 빌리므로 다 읽은 뒤에 바꾼다.
        draft.node.properties.bytes = Move(record.Value());
        return row.texture.IsEmpty()
                   ? Result<void>::Success()
                   : assets_.MatchSampler(*draft.definition, draft.node.properties.bytes);
    }

    Name SourceType(const ConversionRow& row) const noexcept {
        const auto found = context_.view.Registry().Names().TryFind(row.from);
        return found ? found.Value() : Name();
    }

    Result<void> WriteParameterName(StringView type, NodePropertyWriter& writer) noexcept {
        Allocator& allocator = context_.allocator;
        ConvertedNames* taken = nullptr;
        for (ConvertedNames& entry : names_) {
            if (entry.type == type) {
                taken = &entry;
            }
        }

        if (taken == nullptr) {
            auto added = names_.TryEmplaceBack(allocator);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            taken = added.Value();
            taken->type = type;
        }

        StringBuilder<> name(allocator);
        if (auto made = material::MakeMaterialParameterName(context_.view, context_.catalog, type,
                                                            StringView(), taken->names.View(),
                                                            allocator, name);
            !made) {
            return made;
        }

        String kept(allocator);
        if (auto copied = kept.TryAppend(name.View()); !copied) {
            return copied;
        }

        if (auto pushed = taken->names.TryPushBack(Move(kept)); !pushed) {
            return pushed;
        }

        return writer.WriteText(ConversionParameterName, name.View());
    }

    // 연결 없는 핀에 적은 값을 이름과 타입이 같은 핀으로 옮긴다.
    Result<void> CopyInputValues(const nodegraph::GraphNode& node, const ConvertedPins& pins,
                                 nodegraph::GraphNode& out) noexcept {
        for (const nodegraph::PinValueEntry& entry : node.inputDefaults) {
            const nodegraph::PinDescriptor* from = pins.before.Find(entry.pin);
            const nodegraph::PinDescriptor* to = pins.after.Find(entry.pin);
            if (from == nullptr || to == nullptr ||
                to->direction != nodegraph::PinDirection::Input || !(to->type == from->type) ||
                to->valuePolicy == nodegraph::PinValuePolicy::Hidden) {
                continue;
            }

            nodegraph::PinValueEntry copied(context_.allocator);
            copied.pin = entry.pin;
            if (auto bytes = nodegraph::CloneBytes(entry.value.bytes, copied.value.bytes); !bytes) {
                return bytes;
            }

            if (auto pushed = out.inputDefaults.TryPushBack(Move(copied)); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // direction 쪽 핀 가운데 key의 차례다(없으면 IndexNone).
    static usize PinPlace(const nodegraph::PinList& pins, Name key,
                          nodegraph::PinDirection direction) noexcept {
        usize place = 0;
        for (const nodegraph::PinDescriptor& pin : pins.View()) {
            if (pin.direction != direction) {
                continue;
            }

            if (pin.key == key) {
                return place;
            }

            ++place;
        }

        return IndexNone;
    }

    // 이름이 같은 핀, 없으면 차례가 같은 핀이다. 그 핀이 옛 핀의 이름으로 이미 쓰이면 없다.
    static Name MovedInput(const ConvertedPins& pins, Name key) noexcept {
        constexpr nodegraph::PinDirection Input = nodegraph::PinDirection::Input;
        if (PinPlace(pins.after, key, Input) != IndexNone) {
            return key;
        }

        const usize place = PinPlace(pins.before, key, Input);
        usize index = 0;
        for (const nodegraph::PinDescriptor& pin : pins.after.View()) {
            if (pin.direction != Input) {
                continue;
            }

            if (index == place) {
                return PinPlace(pins.before, pin.key, Input) == IndexNone ? pin.key : Name();
            }

            ++index;
        }

        return Name();
    }

    // 이름이 같은 핀, 타입이 같은 첫 핀, 첫 핀의 차례로 찾는다.
    static Name MovedOutput(const ConvertedPins& pins, Name key) noexcept {
        constexpr nodegraph::PinDirection Output = nodegraph::PinDirection::Output;
        if (PinPlace(pins.after, key, Output) != IndexNone) {
            return key;
        }

        const nodegraph::PinDescriptor* source = nullptr;
        for (const nodegraph::PinDescriptor& pin : pins.before.View()) {
            if (pin.direction == Output && pin.key == key) {
                source = &pin;
            }
        }

        if (source == nullptr) {
            return Name();
        }

        const nodegraph::PinDescriptor* first = nullptr;
        for (const nodegraph::PinDescriptor& pin : pins.after.View()) {
            if (pin.direction != Output) {
                continue;
            }

            if (pin.type == source->type) {
                return pin.key;
            }

            first = first != nullptr ? first : &pin;
        }

        return first != nullptr ? first->key : Name();
    }

    const MaterialGraphEditContext& context_;
    const nodegraph::Graph& graph_;
    MaterialNodeAssets& assets_;
    Array<MaterialConvertedNode>& converted_;
    nodegraph::GraphCommandList& commands_;
    Array<ConvertedNames> names_;
    // converted_와 같은 차례다. 표시 이름은 옛 바이트를 빌리므로 읽지 않는다.
    Array<ConvertedPins> pins_;
    // 옛 노드의 converted_ 차례다.
    HashMap<Guid, usize> places_;
};

} // namespace

bool CanConvertMaterialNode(StringView type, MaterialNodeConversion conversion) noexcept {
    return FindConversionRow(type, conversion) != nullptr;
}

Result<void> BuildMaterialNodeConversion(const MaterialGraphEditContext& context,
                                         Span<const Guid> nodes, MaterialNodeConversion conversion,
                                         MaterialNodeAssets& assets,
                                         Array<MaterialConvertedNode>& converted,
                                         nodegraph::GraphCommandList& commands) noexcept {
    converted.Clear();
    const nodegraph::Graph* graph = context.view.FindGraph(context.graph);
    if (graph == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    MaterialNodeConverter converter(context, *graph, assets, converted, commands);
    for (const Guid& id : nodes) {
        const nodegraph::GraphNode* node = context.view.FindNode(*graph, id);
        const MaterialNodeDefinition* definition =
            node != nullptr ? context.catalog.Find(node->type) : nullptr;
        const ConversionRow* row =
            definition != nullptr ? FindConversionRow(definition->type, conversion) : nullptr;
        if (row == nullptr) {
            continue;
        }

        if (auto made = converter.Convert(*node, *definition, *row); !made) {
            return made;
        }
    }

    return converter.Finish();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
