#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceRowLabel.h"

#include "../Parameters/MaterialParameterList.h"
#include "MaterialInstanceAssets.h"
#include "MaterialInstanceRow.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialCook/MaterialParameterDefaultGroup.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/Parameters/ParameterChannelNames.generated.h>
#include <MaterialSchema/Nodes/Parameters/ParameterChannelNames.h>
#include <MaterialSchema/Nodes/Parameters/ParametersNodeEnums.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

constexpr StringView SliderControlField = "controlType";
constexpr StringView SliderMinField = "sliderMin";
constexpr StringView SliderMaxField = "sliderMax";
constexpr StringView ChannelNamesField = "channelNames";
constexpr StringView ChannelNameFields[MaterialInstanceChannelCount] = {"r", "g", "b", "a"};
constexpr StringView CallSeparator = " > ";
constexpr usize RowNameBytes = 96;

bool SameText(StringView left, StringView right) noexcept {
    return nodegraph::CompareNameText(left, right) == 0;
}

bool IsLayerRow(const material::ParameterScope& scope) noexcept {
    return scope.kind == material::ParameterScopeKind::Layer ||
           scope.kind == material::ParameterScopeKind::LayerBlend;
}

// 두 줄이 같은 자리에 보이는가다. 레이어의 줄은 레이어와 블렌드마다 따로 보이고 나머지는 함께다.
bool ArePlacedTogether(const material::ParameterScope& left,
                       const material::ParameterScope& right) noexcept {
    if (!IsLayerRow(left) || !IsLayerRow(right)) {
        return IsLayerRow(left) == IsLayerRow(right);
    }

    return left.kind == right.kind && left.layer == right.layer;
}

// 두 줄이 같은 묶음에서 같은 이름으로 보이는가다.
bool LooksTheSame(const MaterialInstanceRow& left, const MaterialInstanceRow& right) noexcept {
    return left.kind == MaterialInstanceRowKind::Parameter && left.kind == right.kind &&
           ArePlacedTogether(left.parameter.key.scope, right.parameter.key.scope) &&
           left.cell != MaterialInstanceCell::None && right.cell != MaterialInstanceCell::None &&
           SameText(left.parameter.name.View(), right.parameter.name.View()) &&
           SameText(left.parameter.group.View(), right.parameter.group.View()) &&
           (!left.parameter.group.IsEmpty() ||
            DefaultGroupOf(left.parameter.type) == DefaultGroupOf(right.parameter.type));
}

StringView CallerOf(const MaterialInstanceRow& row) noexcept {
    return row.parameter.calls.IsEmpty() ? StringView() : row.parameter.calls.Last().View();
}

Result<void> NameRow(Span<const MaterialInstanceRow> rows, usize index, String& out) noexcept {
    const MaterialInstanceRow& row = rows[index];
    const StringView caller = CallerOf(row);
    usize sameNames = 0;
    usize sameCallers = 0;
    usize number = 1;
    for (usize other = 0; other < rows.Size(); ++other) {
        if (other == index || !LooksTheSame(row, rows[other])) {
            continue;
        }

        ++sameNames;
        if (SameText(caller, CallerOf(rows[other]))) {
            ++sameCallers;
            number += other < index ? 1 : 0;
        }
    }

    const StringView name = row.parameter.name.View();
    if (sameNames == 0) {
        return out.TryAssign(name);
    }

    StringBuilder<RowNameBytes> text(out.GetAllocator());
    Result<void> built = Result<void>::Success();
    if (sameCallers == 0) {
        // 부른 함수가 없는 줄은 하나뿐이라 이름만으로 갈린다.
        built =
            caller.IsEmpty() ? text.TryAppend(name) : text.TryAppendFormat("{} ({})", name, caller);
    } else {
        built = caller.IsEmpty() ? text.TryAppendFormat("{} ({})", name, number)
                                 : text.TryAppendFormat("{} ({} {})", name, caller, number);
    }

    if (!built) {
        return built;
    }

    return out.TryAssign(text.View());
}

Result<void> ReadCalls(const MaterialInstanceRow& row, String& out) noexcept {
    for (const String& call : row.parameter.calls) {
        if (!out.IsEmpty()) {
            if (auto added = out.TryAppend(CallSeparator); !added) {
                return added;
            }
        }

        if (auto added = out.TryAppend(call.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 노드의 속성에서 슬라이더의 범위와 채널의 이름을 읽는다.
Result<void> ReadNodeProperties(const material::MaterialNodeCatalog& catalog,
                                const MaterialInstanceRow& row,
                                MaterialInstanceRowLabel& out) noexcept {
    const material::MaterialNodeDefinition* definition = catalog.Find(row.parameter.nodeType);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    const TypeSchema& schema = definition->propertiesSchema();
    auto reader =
        nodegraph::NodePropertyReader::Open(scratch, row.parameter.properties.View(), schema);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (row.cell == MaterialInstanceCell::Scalar && HasMaterialNodeField(schema, SliderMinField)) {
        const auto control = reader.Value().ReadInteger(SliderControlField, 0);
        const auto low = reader.Value().ReadFloat(SliderMinField, 0.0f);
        const auto high = reader.Value().ReadFloat(SliderMaxField, 0.0f);
        if (!control || !low || !high) {
            return Result<void>::Failure(!control ? control.Error()
                                         : !low   ? low.Error()
                                                  : high.Error());
        }

        const bool isNumeric =
            control.Value() == static_cast<int64>(material::ScalarParameterControlType::Numeric);
        if (isNumeric && low.Value() < high.Value()) {
            out.slider = InspectorSliderRange{.low = static_cast<double>(low.Value()),
                                              .high = static_cast<double>(high.Value())};
        }
    }

    if (!HasMaterialNodeField(schema, ChannelNamesField)) {
        return Result<void>::Success();
    }

    auto names = reader.Value().OpenStruct(
        ChannelNamesField, GeneratedType<material::ParameterChannelNames>::Schema());
    if (!names) {
        return Result<void>::Failure(names.Error());
    }

    for (usize channel = 0; channel < MaterialInstanceChannelCount; ++channel) {
        const auto name = names.Value().ReadText(ChannelNameFields[channel]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto copied = out.channels[channel].TryAssign(name.Value()); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

// asset(T)의 배치에서 node의 말풍선을 읽는다. T가 아니거나 노드가 없으면 거짓이다.
template <class T>
Result<bool> ReadBubble(EditorPackageSet& packages, ObjectHandle asset, const Guid& node,
                        String& out) noexcept {
    auto lease = packages.Registry().Resolve<T>(packages.Access(), asset);
    if (!lease) {
        return Result<bool>::Success(false);
    }

    auto source = lease.Value().Get();
    if (!source) {
        return Result<bool>::Success(false);
    }

    for (const nodegraph::GraphLayout& graph : source.Value()->layout.graphs) {
        for (const nodegraph::NodeLayout& item : graph.nodes) {
            if (item.node == node) {
                auto copied = out.TryAssign(item.bubble.View());
                return copied ? Result<bool>::Success(true) : Result<bool>::Failure(copied.Error());
            }
        }
    }

    return Result<bool>::Success(false);
}

Result<void> ReadDescription(EditorPackageSet& packages, const MaterialInstanceRow& row,
                             String& out) noexcept {
    const auto asset = OpenMaterialAsset(packages, row.parameter.key.ownerAssetId);
    if (!asset || asset.Value().IsNull()) {
        return Result<void>::Success();
    }

    auto read = ReadBubble<Material>(packages, asset.Value(), row.parameter.node, out);
    if (read && !read.Value()) {
        read = ReadBubble<MaterialFunction>(packages, asset.Value(), row.parameter.node, out);
    }

    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

} // namespace

Result<void> DescribeMaterialInstanceRows(EditorPackageSet& packages,
                                          const material::MaterialNodeCatalog& catalog,
                                          Span<const MaterialInstanceRow> rows,
                                          Array<MaterialInstanceRowLabel>& out) noexcept {
    out.Clear();
    for (usize index = 0; index < rows.Size(); ++index) {
        MaterialInstanceRowLabel label(out.GetAllocator());
        const MaterialInstanceRow& row = rows[index];
        Result<void> read = Result<void>::Success();
        if (row.kind == MaterialInstanceRowKind::Parameter &&
            row.cell != MaterialInstanceCell::None) {
            read = NameRow(rows, index, label.name);
            if (read) {
                read = ReadCalls(row, label.calls);
            }

            if (read) {
                read = ReadDescription(packages, row, label.description);
            }

            // 속성이 깨진 노드도 값은 고칠 수 있다.
            if (read) {
                read = ReadNodeProperties(catalog, row, label);
                if (!read && read.Error() != ErrorCode::OutOfMemory) {
                    read = Result<void>::Success();
                }
            }
        }

        if (read) {
            read = out.TryPushBack(Move(label));
        }

        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
