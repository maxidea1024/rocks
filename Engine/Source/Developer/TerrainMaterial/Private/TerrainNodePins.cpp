#include "TerrainNodeLowerings.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/MaterialPinType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <TerrainMaterial/Nodes/TerrainBlendLayer.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassOutputProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerBlendProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialOutputProperties.generated.h>

// 지형 노드의 동적 핀이다(Docs/Design/Terrain 14.6.3절). 키는 배열 원소의 id로 만들어서 이름을
// 바꾸거나 순서를 옮겨도 연결이 남는다.
namespace rocks::terrain_material {

namespace {

using material::MaterialPinType;
using nodegraph::DynamicPinsInput;
using nodegraph::NodePropertyList;
using nodegraph::NodePropertyReader;
using nodegraph::PinList;

constexpr StringView LayerPinPrefix = "L_";
constexpr StringView HeightPinPrefix = "H_";
constexpr StringView GrassPinPrefix = "G_";
constexpr StringView NewGrassName = "Grass";

// 연결만 받는 입력 핀을 더한다. id가 0이거나 겹치면 InvalidArgument다.
Result<void> AddTerrainPin(const DynamicPinsInput& input, PinList& out, StringView prefix, Guid id,
                           MaterialPinType type, Span<const StringView> nameParts) noexcept {
    if (id == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto key = material::MaterialGuidPinKey(input.names, prefix, id);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    nodegraph::PinDescriptor pin =
        nodegraph::InputPin(key.Value(), material::ToPinTypeId(type), StringView());
    pin.valuePolicy = nodegraph::PinValuePolicy::Hidden;
    return out.AddWithName(pin, nameParts);
}

// 속성의 struct 배열 field의 원소마다 add(원소 reader, 번호)를 부른다.
template <class AddFn>
Result<void> ForEachTerrainElement(const DynamicPinsInput& input, const TypeSchema& properties,
                                   StringView field, const TypeSchema& element,
                                   AddFn&& add) noexcept {
    SystemAllocator scratch;
    auto reader = NodePropertyReader::Open(scratch, input.node.properties.bytes.View(), properties);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto list = reader.Value().OpenStructArray(field, element);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto item = list.Value().Element(index);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        if (auto added = add(item.Value(), index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> LayerBlendPins(const DynamicPinsInput& input, PinList& out) noexcept {
    return ForEachTerrainElement(
        input, GeneratedType<TerrainLayerBlendProperties>::Schema(), "layers",
        GeneratedType<TerrainBlendLayer>::Schema(),
        [&](NodePropertyReader& layer, usize) noexcept -> Result<void> {
            auto id = layer.ReadGuid("id", Guid{});
            auto name = layer.ReadText("layerName");
            auto blend = layer.ReadInteger("blendType", 0);
            if (!id || !name || !blend) {
                return Result<void>::Failure(!id     ? id.Error()
                                             : !name ? name.Error()
                                                     : blend.Error());
            }

            const StringView layerParts[] = {"Layer ", name.Value()};
            auto added = AddTerrainPin(input, out, LayerPinPrefix, id.Value(), MaterialPinType::Any,
                                       layerParts);
            if (!added || static_cast<TerrainLayerBlendType>(blend.Value()) !=
                              TerrainLayerBlendType::HeightBlend) {
                return added;
            }

            const StringView heightParts[] = {"Height ", name.Value()};
            return AddTerrainPin(input, out, HeightPinPrefix, id.Value(), MaterialPinType::Float1,
                                 heightParts);
        });
}

Result<void> GrassOutputPins(const DynamicPinsInput& input, PinList& out) noexcept {
    return ForEachTerrainElement(input, GeneratedType<TerrainGrassOutputProperties>::Schema(),
                                 "grassTypes", GeneratedType<TerrainGrassInput>::Schema(),
                                 [&](NodePropertyReader& grass, usize) noexcept -> Result<void> {
                                     auto id = grass.ReadGuid("id", Guid{});
                                     auto name = grass.ReadText("name");
                                     if (!id || !name) {
                                         return Result<void>::Failure(!id ? id.Error()
                                                                          : name.Error());
                                     }

                                     const StringView parts[] = {name.Value()};
                                     return AddTerrainPin(input, out, GrassPinPrefix, id.Value(),
                                                          MaterialPinType::Float1, parts);
                                 });
}

Result<void> PhysicalMaterialOutputPins(const DynamicPinsInput& input, PinList& out) noexcept {
    return ForEachTerrainElement(
        input, GeneratedType<TerrainPhysicalMaterialOutputProperties>::Schema(), "inputs",
        GeneratedType<TerrainPhysicalMaterialInput>::Schema(),
        [&](NodePropertyReader& item, usize index) noexcept -> Result<void> {
            auto id = item.ReadGuid("id", Guid{});
            if (!id) {
                return Result<void>::Failure(id.Error());
            }

            // 물리 재질의 이름은 에셋을 읽어야 안다. 핀 계산은 에셋을 읽지 않으므로 번호로 쓴다.
            // 편집기는 에셋의 이름을 보인다(MaterialPinElementField::assetField).
            SystemAllocator scratch;
            StringBuilder<> number(scratch);
            number << static_cast<uint32>(index + 1);
            if (auto status = number.Status(); !status) {
                return status;
            }

            const StringView parts[] = {"Input ", number.View()};
            return AddTerrainPin(input, out, TerrainPhysicalMaterialPinPrefix, id.Value(),
                                 MaterialPinType::Float1, parts);
        });
}

Result<void> NewGrassOutputProperties(nodegraph::NodePropertyWriter& writer,
                                      nodegraph::GraphIdSource& ids,
                                      Allocator& allocator) noexcept {
    auto id = ids.Next();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    const TypeSchema& schema = GeneratedType<TerrainGrassInput>::Schema();
    nodegraph::NodePropertyWriter grass(allocator, schema);
    if (auto written = grass.WriteGuid("id", id.Value()); !written) {
        return written;
    }

    if (auto written = grass.WriteText("name", NewGrassName); !written) {
        return written;
    }

    auto bytes = grass.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    return writer.WriteRecordArray("grassTypes", schema,
                                   Span<const Array<uint8>>(&bytes.Value(), 1));
}

} // namespace rocks::terrain_material
