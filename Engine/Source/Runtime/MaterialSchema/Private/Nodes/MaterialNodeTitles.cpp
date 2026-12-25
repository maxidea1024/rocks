#include "MaterialNodeTitles.h"

#include "MaterialParameterValues.h"

#include <Core/Math/Color.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialTraitEnums.generated.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <MaterialSchema/Nodes/Constants/ConstantsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Constants/ConstantsNodeEnums.h>
#include <MaterialSchema/Nodes/Coordinates/CoordinatesNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Coordinates/CoordinatesNodeEnums.h>
#include <MaterialSchema/Nodes/Decals/DecalsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Decals/DecalsNodeEnums.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.h>
#include <MaterialSchema/Nodes/Noise/NoiseNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Noise/NoiseNodeEnums.h>
#include <MaterialSchema/Nodes/Outputs/OutputsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Outputs/OutputsNodeEnums.h>
#include <MaterialSchema/Nodes/Parameters/ParametersNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Parameters/ParametersNodeEnums.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteDeclarationProperties.generated.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteDeclarationProperties.h>
#include <MaterialSchema/Nodes/Vectors/VectorsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Vectors/VectorsNodeEnums.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/EditorDisplayText.h>

namespace rocks::material::detail {

namespace {

// 만든 글을 out에 옮긴다(중간의 할당 실패를 함께 알린다).
Result<void> FinishTitle(const StringBuilder<>& text, String& out) noexcept {
    return text.Status() ? out.TryAssign(text.View()) : text.Status();
}

// 고른 열거자의 표시 이름이다. 모르는 값이면 out을 비운다.
Result<void> ReadEnumName(const MaterialNodeTitleQuery& query, StringView field,
                          const EnumSchema& schema, int64 fallback, String& out) noexcept {
    auto value = query.properties.ReadInteger(field, fallback);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    for (usize index = 0; index < schema.values.Size(); ++index) {
        if (schema.values[index].value == value.Value()) {
            return EnumeratorDisplayNameSource(schema, index, out);
        }
    }

    out.Clear();
    return Result<void>::Success();
}

// 이름을 작은따옴표로 싼 파라미터 이름으로, details가 비지 않으면 설명 줄을 details로 한다. 이름이
// 비면 종류의 메뉴 이름이 이름이라, 설명 줄이 그 이름이면 비운다.
Result<void> NameParameter(const MaterialNodeTitleQuery& query, StringView details,
                           nodegraph::GraphNodeTitle& out) noexcept {
    auto name = query.properties.ReadText("parameterName");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (!name.Value().IsEmpty()) {
        StringBuilder<> text(query.allocator);
        text << "'" << name.Value() << "'";
        if (auto written = FinishTitle(text, out.name); !written) {
            return written;
        }
    } else if (details == query.menuName) {
        return Result<void>::Success();
    }

    return details.IsEmpty() ? Result<void>::Success() : out.details.TryAssign(details);
}

Result<void> ReadTitleColor(const MaterialNodeTitleQuery& query, StringView field,
                            LinearColor& out) noexcept {
    auto found = query.properties.Find(field);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (!found.Value()) {
        return Result<void>::Success();
    }

    auto color = query.properties.OpenStruct(field, GeneratedType<LinearColor>::Schema());
    if (!color) {
        return Result<void>::Failure(color.Error());
    }

    struct Channel {
        StringView field;
        float& value;
    };

    const Channel channels[] = {{"r", out.r}, {"g", out.g}, {"b", out.b}, {"a", out.a}};
    for (const Channel& channel : channels) {
        auto value = color.Value().ReadFloat(channel.field, 0.0f);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        channel.value = value.Value();
    }

    return Result<void>::Success();
}

// MaterialAssetReference 필드의 에셋 id다(없으면 0).
Result<Guid> ReadTitleAsset(const MaterialNodeTitleQuery& query, StringView field) noexcept {
    auto found = query.properties.Find(field);
    if (!found) {
        return Result<Guid>::Failure(found.Error());
    }

    if (!found.Value()) {
        return Result<Guid>::Success(Guid{});
    }

    auto reference =
        query.properties.OpenStruct(field, GeneratedType<MaterialAssetReference>::Schema());
    return reference ? reference.Value().ReadGuid("assetId", Guid{})
                     : Result<Guid>::Failure(reference.Error());
}

Result<void> WriteBoolTitle(const MaterialNodeTitleQuery& query, StringView field, StringView label,
                            String& out) noexcept {
    auto value = query.properties.ReadBool(field, false);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    StringBuilder<> text(query.allocator);
    text << label << (value.Value() ? " (True)" : " (False)");
    return FinishTitle(text, out);
}

// 켠 채널만 적는다: "Mask (R G)".
Result<void> WriteMaskTitle(const MaterialNodeTitleQuery& query,
                            const StringView (&fields)[MaterialParameterComponents],
                            String& out) noexcept {
    static constexpr StringView Channels[MaterialParameterComponents] = {"R", "G", "B", "A"};
    StringBuilder<> text(query.allocator);
    text << "Mask (";
    bool first = true;
    for (usize index = 0; index < MaterialParameterComponents; ++index) {
        auto enabled = query.properties.ReadBool(fields[index], false);
        if (!enabled) {
            return Result<void>::Failure(enabled.Error());
        }

        if (enabled.Value()) {
            text << (first ? "" : " ") << Channels[index];
            first = false;
        }
    }

    text << ")";
    return FinishTitle(text, out);
}

// custom primitive data를 쓰면 out에 그 칸 번호를 적고 참이다. 범위 밖 칸은 N/A다(UE와 같다).
Result<bool> ReadPrimitiveDataTitle(const MaterialNodeTitleQuery& query, usize count,
                                    String& out) noexcept {
    auto used = query.properties.ReadBool("useCustomPrimitiveData", false);
    auto first = query.properties.ReadInteger("primitiveDataIndex", 0);
    if (!used || !first) {
        return Result<bool>::Failure(used ? first.Error() : used.Error());
    }

    if (!used.Value()) {
        return Result<bool>::Success(false);
    }

    StringBuilder<> text(query.allocator);
    text << "Custom Primitive Data\nIndex ";
    for (usize offset = 0; offset < count; ++offset) {
        const int64 index = first.Value() + static_cast<int64>(offset);
        text << (offset == 0 ? "" : ", ");
        if (index < MaxCustomPrimitiveDataFloats) {
            text << index;
        } else {
            text << "N/A";
        }
    }

    auto written = FinishTitle(text, out);
    return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
}

// "라벨[3]", count가 1보다 크면 "라벨[3, 4, 5]"다.
Result<void> WriteIndexTitle(const MaterialNodeTitleQuery& query, StringView field,
                             StringView label, usize count, String& out) noexcept {
    auto first = query.properties.ReadInteger(field, 0);
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    StringBuilder<> text(query.allocator);
    text << label << "[";
    for (usize offset = 0; offset < count; ++offset) {
        text << (offset == 0 ? "" : ", ") << first.Value() + static_cast<int64>(offset);
    }

    text << "]";
    return FinishTitle(text, out);
}

// 메뉴 이름 뒤에 suffix를 붙인다.
Result<void> WriteSuffixTitle(const MaterialNodeTitleQuery& query, StringView suffix,
                              String& out) noexcept {
    StringBuilder<> text(query.allocator);
    text << query.menuName << suffix;
    return FinishTitle(text, out);
}

Result<void> WriteFlagTitle(const MaterialNodeTitleQuery& query, StringView field,
                            StringView suffix, String& out) noexcept {
    auto enabled = query.properties.ReadBool(field, false);
    if (!enabled) {
        return Result<void>::Failure(enabled.Error());
    }

    return enabled.Value() ? WriteSuffixTitle(query, suffix, out) : Result<void>::Success();
}

// name이 비면 out을 비운다(메뉴 이름을 쓴다).
Result<void> WritePrefixTitle(const MaterialNodeTitleQuery& query, StringView prefix,
                              StringView name, String& out) noexcept {
    if (name.IsEmpty()) {
        return Result<void>::Success();
    }

    StringBuilder<> text(query.allocator);
    text << prefix << name;
    return FinishTitle(text, out);
}

Result<void> CopyTextTitle(const MaterialNodeTitleQuery& query, StringView field,
                           String& out) noexcept {
    auto name = query.properties.ReadText(field);
    return name ? out.TryAssign(name.Value()) : Result<void>::Failure(name.Error());
}

// "Tangent Space to World Space"다.
Result<void> WriteTransformTitle(const MaterialNodeTitleQuery& query, const EnumSchema& sources,
                                 int64 source, const EnumSchema& destinations, int64 destination,
                                 String& out) noexcept {
    String from(query.allocator);
    if (auto read = ReadEnumName(query, "transformSourceType", sources, source, from); !read) {
        return read;
    }

    String to(query.allocator);
    if (auto read = ReadEnumName(query, "transformType", destinations, destination, to); !read) {
        return read;
    }

    StringBuilder<> text(query.allocator);
    text << from.View() << " to " << to.View();
    return FinishTitle(text, out);
}

Result<void> WriteNeuralTitle(const MaterialNodeTitleQuery& query, StringView texture,
                              StringView buffer, String& out) noexcept {
    auto type = query.properties.ReadInteger("neuralIndexType",
                                             static_cast<int64>(NeuralIndexType::TextureIndex));
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    return out.TryAssign(
        type.Value() == static_cast<int64>(NeuralIndexType::TextureIndex) ? texture : buffer);
}

// UE UMaterialExpressionFunctionInput::GetCaption의 TypeNames다.
StringView FunctionInputTypeName(FunctionInputType type) noexcept {
    switch (type) {
    case FunctionInputType::Scalar:
        return "Scalar";
    case FunctionInputType::Vector2:
        return "Vector2";
    case FunctionInputType::Vector3:
        return "Vector3";
    case FunctionInputType::Vector4:
        return "Vector4";
    case FunctionInputType::Texture2D:
        return "Texture2D";
    case FunctionInputType::TextureCube:
        return "TextureCube";
    case FunctionInputType::Texture2DArray:
        return "Texture2DArray";
    case FunctionInputType::Texture3D:
        return "VolumeTexture";
    case FunctionInputType::StaticBool:
        return "StaticBool";
    case FunctionInputType::MaterialAttributes:
        return "MaterialAttributes";
    case FunctionInputType::TextureExternal:
        return "External";
    case FunctionInputType::Bool:
        return "Bool";
    case FunctionInputType::Surface:
        return "Surface";
    }

    return "Unknown";
}

// 문서의 이름 있는 재경유 선언 노드다(노드 id는 문서 전체에서 하나다). 없으면 null이다.
const nodegraph::GraphNode* FindDeclaration(const nodegraph::GraphReadView& view,
                                            Guid declaration) noexcept {
    if (declaration == Guid{}) {
        return nullptr;
    }

    for (const nodegraph::Graph& graph : view.Document().graphs) {
        const nodegraph::GraphNode* node = view.FindNode(graph, declaration);
        if (node == nullptr) {
            continue;
        }

        auto type = view.Registry().Names().Acquire(node->type);
        return type && type.Value().View() == MaterialRerouteDeclarationNodeTypeName ? node
                                                                                     : nullptr;
    }

    return nullptr;
}

} // namespace

Result<void> ParameterTitle(const MaterialNodeTitleQuery& query,
                            nodegraph::GraphNodeTitle& out) noexcept {
    return NameParameter(query, query.menuName, out);
}

Result<void> ConstantTitle(const MaterialNodeTitleQuery& query,
                           nodegraph::GraphNodeTitle& out) noexcept {
    auto value = query.properties.ReadFloat("r", 0.0f);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    StringBuilder<> text(query.allocator);
    static_cast<void>(text.TryAppendFormat("{:.4g}", value.Value()));
    return FinishTitle(text, out.name);
}

Result<void> Constant2Title(const MaterialNodeTitleQuery& query,
                            nodegraph::GraphNodeTitle& out) noexcept {
    auto r = query.properties.ReadFloat("r", 0.0f);
    auto g = query.properties.ReadFloat("g", 0.0f);
    if (!r || !g) {
        return Result<void>::Failure(r ? g.Error() : r.Error());
    }

    StringBuilder<> text(query.allocator);
    static_cast<void>(text.TryAppendFormat("{:.3g},{:.3g}", r.Value(), g.Value()));
    return FinishTitle(text, out.name);
}

Result<void> Constant3Title(const MaterialNodeTitleQuery& query,
                            nodegraph::GraphNodeTitle& out) noexcept {
    LinearColor color{0.0f, 0.0f, 0.0f, 0.0f};
    if (auto read = ReadTitleColor(query, "constant", color); !read) {
        return read;
    }

    StringBuilder<> text(query.allocator);
    static_cast<void>(text.TryAppendFormat("{:.3g},{:.3g},{:.3g}", color.r, color.g, color.b));
    return FinishTitle(text, out.name);
}

Result<void> Constant4Title(const MaterialNodeTitleQuery& query,
                            nodegraph::GraphNodeTitle& out) noexcept {
    LinearColor color{0.0f, 0.0f, 0.0f, 0.0f};
    if (auto read = ReadTitleColor(query, "constant", color); !read) {
        return read;
    }

    StringBuilder<> text(query.allocator);
    static_cast<void>(
        text.TryAppendFormat("{:.2g},{:.2g},{:.2g},{:.2g}", color.r, color.g, color.b, color.a));
    return FinishTitle(text, out.name);
}

Result<void> ConstantDoubleTitle(const MaterialNodeTitleQuery& query,
                                 nodegraph::GraphNodeTitle& out) noexcept {
    auto value = query.properties.ReadDouble("value", 0.0);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    StringBuilder<> text(query.allocator);
    static_cast<void>(text.TryAppendFormat("{:.4g}", value.Value()));
    return FinishTitle(text, out.name);
}

Result<void> StaticBoolTitle(const MaterialNodeTitleQuery& query,
                             nodegraph::GraphNodeTitle& out) noexcept {
    return WriteBoolTitle(query, "value", "Static Bool", out.name);
}

Result<void> TimeTitle(const MaterialNodeTitleQuery& query,
                       nodegraph::GraphNodeTitle& out) noexcept {
    auto overridden = query.properties.ReadBool("override_Period", false);
    auto period = query.properties.ReadFloat("period", 0.0f);
    if (!overridden || !period) {
        return Result<void>::Failure(overridden ? period.Error() : overridden.Error());
    }

    if (!overridden.Value()) {
        return Result<void>::Success();
    }

    if (period.Value() == 0.0f) {
        return out.name.TryAssign("Time (Stopped)");
    }

    StringBuilder<> text(query.allocator);
    static_cast<void>(text.TryAppendFormat("Time (Period of {:.2f})", period.Value()));
    return FinishTitle(text, out.name);
}

Result<void> ViewPropertyTitle(const MaterialNodeTitleQuery& query,
                               nodegraph::GraphNodeTitle& out) noexcept {
    return ReadEnumName(query, "property", GeneratedType<ExposedViewProperty>::Schema(),
                        static_cast<int64>(ExposedViewProperty::FieldOfView), out.name);
}

Result<void> ScalarParameterTitle(const MaterialNodeTitleQuery& query,
                                  nodegraph::GraphNodeTitle& out) noexcept {
    auto primitive = ReadPrimitiveDataTitle(query, 1, out.details);
    if (!primitive) {
        return Result<void>::Failure(primitive.Error());
    }

    if (!primitive.Value()) {
        auto value = query.properties.ReadFloat("defaultValue", 0.0f);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        StringBuilder<> text(query.allocator);
        static_cast<void>(text.TryAppendFormat("Param ({:.4g})", value.Value()));
        if (auto written = FinishTitle(text, out.details); !written) {
            return written;
        }
    }

    return NameParameter(query, {}, out);
}

Result<void> VectorParameterTitle(const MaterialNodeTitleQuery& query,
                                  nodegraph::GraphNodeTitle& out) noexcept {
    auto primitive = ReadPrimitiveDataTitle(query, MaterialParameterComponents, out.details);
    if (!primitive) {
        return Result<void>::Failure(primitive.Error());
    }

    if (!primitive.Value()) {
        LinearColor color{0.0f, 0.0f, 0.0f, 0.0f};
        if (auto read = ReadTitleColor(query, "defaultValue", color); !read) {
            return read;
        }

        StringBuilder<> text(query.allocator);
        static_cast<void>(text.TryAppendFormat("Param ({:.3g},{:.3g},{:.3g},{:.3g})", color.r,
                                               color.g, color.b, color.a));
        if (auto written = FinishTitle(text, out.details); !written) {
            return written;
        }
    }

    return NameParameter(query, {}, out);
}

Result<void> DoubleVectorParameterTitle(const MaterialNodeTitleQuery& query,
                                        nodegraph::GraphNodeTitle& out) noexcept {
    MaterialParameterMetadata metadata;
    if (auto read = DoubleVectorParameterValue(query.properties, metadata); !read) {
        return Result<void>::Failure(read.Error());
    }

    const double (&value)[MaterialParameterComponents] = metadata.defaults;
    StringBuilder<> text(query.allocator);
    static_cast<void>(text.TryAppendFormat("Param ({:.3g},{:.3g},{:.3g},{:.3g})", value[0],
                                           value[1], value[2], value[3]));
    return text.Status() ? NameParameter(query, text.View(), out) : text.Status();
}

Result<void> ChannelMaskParameterTitle(const MaterialNodeTitleQuery& query,
                                       nodegraph::GraphNodeTitle& out) noexcept {
    if (auto read =
            ReadEnumName(query, "maskChannel", GeneratedType<ChannelMaskParameterColor>::Schema(),
                         static_cast<int64>(ChannelMaskParameterColor::Red), out.details);
        !read) {
        return read;
    }

    return NameParameter(query, {}, out);
}

Result<void> StaticBoolParameterTitle(const MaterialNodeTitleQuery& query,
                                      nodegraph::GraphNodeTitle& out) noexcept {
    if (auto written = WriteBoolTitle(query, "defaultValue", "Static Bool Param", out.details);
        !written) {
        return written;
    }

    return NameParameter(query, {}, out);
}

Result<void> StaticSwitchParameterTitle(const MaterialNodeTitleQuery& query,
                                        nodegraph::GraphNodeTitle& out) noexcept {
    if (auto written = WriteBoolTitle(query, "defaultValue", "Switch Param", out.details);
        !written) {
        return written;
    }

    return NameParameter(query, {}, out);
}

Result<void> StaticComponentMaskParameterTitle(const MaterialNodeTitleQuery& query,
                                               nodegraph::GraphNodeTitle& out) noexcept {
    static constexpr StringView Fields[] = {"defaultR", "defaultG", "defaultB", "defaultA"};
    if (auto written = WriteMaskTitle(query, Fields, out.details); !written) {
        return written;
    }

    return NameParameter(query, {}, out);
}

Result<void> ParameterCollectionTitle(const MaterialNodeTitleQuery& query,
                                      nodegraph::GraphNodeTitle& out) noexcept {
    auto collection = ReadTitleAsset(query, "collection");
    if (!collection) {
        return Result<void>::Failure(collection.Error());
    }

    return collection.Value() == Guid{} ? Result<void>::Success()
                                        : NameParameter(query, query.menuName, out);
}

Result<void> TextureCoordinateTitle(const MaterialNodeTitleQuery& query,
                                    nodegraph::GraphNodeTitle& out) noexcept {
    return WriteIndexTitle(query, "coordinateIndex", "TexCoord", 1, out.name);
}

Result<void> WorldPositionTitle(const MaterialNodeTitleQuery& query,
                                nodegraph::GraphNodeTitle& out) noexcept {
    auto offsets = query.properties.ReadInteger(
        "worldPositionShaderOffset", static_cast<int64>(WorldPositionIncludedOffsets::Default));
    if (!offsets) {
        return Result<void>::Failure(offsets.Error());
    }

    switch (static_cast<WorldPositionIncludedOffsets>(offsets.Value())) {
    case WorldPositionIncludedOffsets::Default:
        return out.name.TryAssign("Absolute World Position");
    case WorldPositionIncludedOffsets::ExcludeAllShaderOffsets:
        return out.name.TryAssign("Absolute World Position (Excluding Material Offsets)");
    case WorldPositionIncludedOffsets::CameraRelative:
        return out.name.TryAssign("Camera Relative World Position");
    case WorldPositionIncludedOffsets::CameraRelativeNoOffsets:
        return out.name.TryAssign("Camera Relative World Position (Excluding Material Offsets)");
    }

    return Result<void>::Success();
}

Result<void> LocalPositionTitle(const MaterialNodeTitleQuery& query,
                                nodegraph::GraphNodeTitle& out) noexcept {
    auto origin = query.properties.ReadInteger("localOrigin",
                                               static_cast<int64>(LocalPositionOrigin::Instance));
    auto offsets = query.properties.ReadInteger(
        "includedOffsets", static_cast<int64>(PositionIncludedOffsets::IncludeOffsets));
    if (!origin || !offsets) {
        return Result<void>::Failure(origin ? offsets.Error() : origin.Error());
    }

    const bool included =
        offsets.Value() == static_cast<int64>(PositionIncludedOffsets::IncludeOffsets);
    switch (static_cast<LocalPositionOrigin>(origin.Value())) {
    case LocalPositionOrigin::Instance:
        return out.name.TryAssign(included ? "Local Position"
                                           : "Local Position (Excluding Material Offsets)");
    case LocalPositionOrigin::InstancePreSkinning:
        return out.name.TryAssign("Pre-Skinned Local Position");
    case LocalPositionOrigin::Primitive:
        return out.name.TryAssign(included
                                      ? "Component Local Position"
                                      : "Component Local Position (Excluding Material Offsets)");
    }

    return Result<void>::Success();
}

Result<void> OriginPositionTitle(const MaterialNodeTitleQuery& query,
                                 nodegraph::GraphNodeTitle& out) noexcept {
    auto origin =
        query.properties.ReadInteger("originType", static_cast<int64>(PositionOrigin::Absolute));
    if (!origin) {
        return Result<void>::Failure(origin.Error());
    }

    return WriteSuffixTitle(query,
                            origin.Value() == static_cast<int64>(PositionOrigin::Absolute)
                                ? " (Absolute)"
                                : " (Camera Relative)",
                            out.name);
}

Result<void> BoundsTitle(const MaterialNodeTitleQuery& query,
                         nodegraph::GraphNodeTitle& out) noexcept {
    String type(query.allocator);
    if (auto read = ReadEnumName(query, "type", GeneratedType<BoundsType>::Schema(),
                                 static_cast<int64>(BoundsType::InstanceLocal), type);
        !read) {
        return read;
    }

    StringBuilder<> text(query.allocator);
    text << query.menuName << " (" << type.View() << ")";
    return FinishTitle(text, out.name);
}

Result<void> TransformVectorTitle(const MaterialNodeTitleQuery& query,
                                  nodegraph::GraphNodeTitle& out) noexcept {
    return WriteTransformTitle(query, GeneratedType<VectorTransformSource>::Schema(),
                               static_cast<int64>(VectorTransformSource::Tangent),
                               GeneratedType<VectorTransformDestination>::Schema(),
                               static_cast<int64>(VectorTransformDestination::World), out.details);
}

Result<void> TransformPositionTitle(const MaterialNodeTitleQuery& query,
                                    nodegraph::GraphNodeTitle& out) noexcept {
    const EnumSchema& spaces = GeneratedType<PositionTransformSpace>::Schema();
    constexpr int64 Local = static_cast<int64>(PositionTransformSpace::Local);
    return WriteTransformTitle(query, spaces, Local, spaces, Local, out.details);
}

Result<void> ComponentMaskTitle(const MaterialNodeTitleQuery& query,
                                nodegraph::GraphNodeTitle& out) noexcept {
    static constexpr StringView Fields[] = {"r", "g", "b", "a"};
    return WriteMaskTitle(query, Fields, out.name);
}

Result<void> OperatorTitle(const MaterialNodeTitleQuery& query,
                           nodegraph::GraphNodeTitle& out) noexcept {
    return ReadEnumName(query, "operatorKind", GeneratedType<OperatorKind>::Schema(),
                        static_cast<int64>(OperatorKind::Add), out.name);
}

Result<void> NoiseTitle(const MaterialNodeTitleQuery& query,
                        nodegraph::GraphNodeTitle& out) noexcept {
    return ReadEnumName(query, "noiseFunction", GeneratedType<NoiseFunction>::Schema(),
                        static_cast<int64>(NoiseFunction::SimplexTex), out.details);
}

Result<void> VectorNoiseTitle(const MaterialNodeTitleQuery& query,
                              nodegraph::GraphNodeTitle& out) noexcept {
    return ReadEnumName(query, "noiseFunction", GeneratedType<VectorNoiseFunction>::Schema(),
                        static_cast<int64>(VectorNoiseFunction::CellnoiseALU), out.details);
}

Result<void> ShadingModelTitle(const MaterialNodeTitleQuery& query,
                               nodegraph::GraphNodeTitle& out) noexcept {
    return ReadEnumName(query, "shadingModel", GeneratedType<ShadingModelPreset>::Schema(),
                        static_cast<int64>(ShadingModelPreset::DefaultLit), out.details);
}

Result<void> SceneTextureTitle(const MaterialNodeTitleQuery& query,
                               nodegraph::GraphNodeTitle& out) noexcept {
    String texture(query.allocator);
    if (auto read = ReadEnumName(query, "sceneTextureId", GeneratedType<SceneTextureId>::Schema(),
                                 static_cast<int64>(SceneTextureId::SceneColor), texture);
        !read) {
        return read;
    }

    return WritePrefixTitle(query, "SceneTexture:", texture.View(), out.name);
}

Result<void> UserSceneTextureTitle(const MaterialNodeTitleQuery& query,
                                   nodegraph::GraphNodeTitle& out) noexcept {
    auto texture = query.properties.ReadText("userSceneTexture");
    return texture ? WritePrefixTitle(query, "UserSceneTexture:", texture.Value(), out.name)
                   : Result<void>::Failure(texture.Error());
}

Result<void> TexturePropertyTitle(const MaterialNodeTitleQuery& query,
                                  nodegraph::GraphNodeTitle& out) noexcept {
    return ReadEnumName(query, "property", GeneratedType<ExposedTextureProperty>::Schema(),
                        static_cast<int64>(ExposedTextureProperty::TextureSize), out.name);
}

Result<void> DecalBufferTextureTitle(const MaterialNodeTitleQuery& query,
                                     nodegraph::GraphNodeTitle& out) noexcept {
    return ReadEnumName(query, "dBufferTextureId", GeneratedType<DecalBufferTextureId>::Schema(),
                        static_cast<int64>(DecalBufferTextureId::A), out.name);
}

Result<void> PathTracingBufferTextureTitle(const MaterialNodeTitleQuery& query,
                                           nodegraph::GraphNodeTitle& out) noexcept {
    return ReadEnumName(query, "pathTracingBufferTextureId",
                        GeneratedType<PathTracingBufferTextureId>::Schema(),
                        static_cast<int64>(PathTracingBufferTextureId::Radiance), out.name);
}

Result<void> NeuralNetworkInputTitle(const MaterialNodeTitleQuery& query,
                                     nodegraph::GraphNodeTitle& out) noexcept {
    return WriteNeuralTitle(query, "Neural Input (Texture)", "Neural Input (Buffer)", out.name);
}

Result<void> NeuralNetworkOutputTitle(const MaterialNodeTitleQuery& query,
                                      nodegraph::GraphNodeTitle& out) noexcept {
    return WriteNeuralTitle(query, "Neural Output (Texture)", "Neural Output (Buffer)", out.name);
}

Result<void> SurfaceBlendTitle(const MaterialNodeTitleQuery& query,
                               nodegraph::GraphNodeTitle& out) noexcept {
    return WriteFlagTitle(query, "useParameterBlending", " (Parameter Blend)", out.name);
}

Result<void> SurfaceVolumetricFogCloudTitle(const MaterialNodeTitleQuery& query,
                                            nodegraph::GraphNodeTitle& out) noexcept {
    return WriteFlagTitle(query, "emissiveOnly", " (Emissive Only)", out.name);
}

Result<void> PerInstanceCustomDataTitle(const MaterialNodeTitleQuery& query,
                                        nodegraph::GraphNodeTitle& out) noexcept {
    return WriteIndexTitle(query, "dataIndex", "PerInstanceCustomData", 1, out.name);
}

Result<void> PerInstanceCustomData3Title(const MaterialNodeTitleQuery& query,
                                         nodegraph::GraphNodeTitle& out) noexcept {
    return WriteIndexTitle(query, "dataIndex", "PerInstanceCustomData", 3, out.name);
}

Result<void> SkyAtmosphereLightTitle(const MaterialNodeTitleQuery& query,
                                     nodegraph::GraphNodeTitle& out) noexcept {
    return WriteIndexTitle(query, "lightIndex", query.menuName, 1, out.name);
}

Result<void> DescriptionTitle(const MaterialNodeTitleQuery& query,
                              nodegraph::GraphNodeTitle& out) noexcept {
    return CopyTextTitle(query, "description", out.name);
}

Result<void> ConvertTitle(const MaterialNodeTitleQuery& query,
                          nodegraph::GraphNodeTitle& out) noexcept {
    return CopyTextTitle(query, "nodeName", out.name);
}

Result<void> FunctionInputTitle(const MaterialNodeTitleQuery& query,
                                nodegraph::GraphNodeTitle& out) noexcept {
    auto name = query.properties.ReadText("inputName");
    auto type =
        query.properties.ReadInteger("inputType", static_cast<int64>(FunctionInputType::Vector3));
    if (!name || !type) {
        return Result<void>::Failure(name ? type.Error() : name.Error());
    }

    StringBuilder<> text(query.allocator);
    text << "Input " << name.Value() << " ("
         << FunctionInputTypeName(static_cast<FunctionInputType>(type.Value())) << ")";
    return FinishTitle(text, out.name);
}

Result<void> FunctionOutputTitle(const MaterialNodeTitleQuery& query,
                                 nodegraph::GraphNodeTitle& out) noexcept {
    auto name = query.properties.ReadText("outputName");
    return name ? WritePrefixTitle(query, "Output ", name.Value(), out.name)
                : Result<void>::Failure(name.Error());
}

Result<void> FunctionCallTitle(const MaterialNodeTitleQuery& query,
                               nodegraph::GraphNodeTitle& out) noexcept {
    auto function = ReadTitleAsset(query, "materialFunction");
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    return function.Value() == Guid{} ? out.name.TryAssign("Unspecified Function")
                                      : Result<void>::Success();
}

Result<void> NamedRerouteDeclarationTitle(const MaterialNodeTitleQuery& query,
                                          nodegraph::GraphNodeTitle& out) noexcept {
    return CopyTextTitle(query, "name", out.name);
}

Result<void> NamedRerouteUsageTitle(const MaterialNodeTitleQuery& query,
                                    nodegraph::GraphNodeTitle& out) noexcept {
    auto declaration = query.properties.ReadGuid(MaterialRerouteDeclarationField, Guid{});
    if (!declaration) {
        return Result<void>::Failure(declaration.Error());
    }

    const nodegraph::GraphNode* node = FindDeclaration(query.view, declaration.Value());
    if (node == nullptr) {
        return out.name.TryAssign("Invalid named reroute");
    }

    auto properties = nodegraph::NodePropertyReader::Open(
        query.allocator, node->properties.bytes.View(),
        GeneratedType<NamedRerouteDeclarationProperties>::Schema());
    if (!properties) {
        return Result<void>::Failure(properties.Error());
    }

    auto name = properties.Value().ReadText("name");
    return name ? out.name.TryAssign(name.Value()) : Result<void>::Failure(name.Error());
}

} // namespace rocks::material::detail
