#include "TerrainNodeLowerings.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/AssetId.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialOutputProperties.generated.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

// 지형 출력 노드의 속성 검사다(Docs/Design/Terrain 14.6.3절). 출력 노드에는 lowering 함수가 없다.
namespace rocks::terrain_material {

namespace {

using material::MaterialDiagnosticCode;
using material::MaterialLoweringContext;

// 입력 수가 상한을 넘었으면 진단하고 거짓이다. 핀을 계산하지 못했으면 이미 진단했고 0개다.
Result<bool> CheckInputCount(MaterialLoweringContext& context, usize maximum) noexcept {
    auto pins = context.DynamicPins();
    if (!pins) {
        return Result<bool>::Failure(pins.Error());
    }

    if (pins.Value().Size() <= maximum) {
        return Result<bool>::Success(true);
    }

    SystemAllocator scratch;
    StringBuilder<> message(scratch);
    message << "Terrain output has " << pins.Value().Size() << " inputs, the maximum is "
            << maximum;
    if (auto status = message.Status(); !status) {
        return Result<bool>::Failure(status.Error());
    }

    auto reported =
        context.Error(MaterialDiagnosticCode::BudgetExceeded, StringView(), message.View());
    return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
}

} // namespace

Result<void> CheckGrassOutput(MaterialLoweringContext& context) noexcept {
    auto counted = CheckInputCount(context, MaxTerrainGrassOutputInputs);
    if (!counted || !counted.Value()) {
        return counted ? Result<void>::Success() : Result<void>::Failure(counted.Error());
    }

    // TODO(TN11): grass를 만드는 pass가 이 출력을 읽으면 지운다.
    return context.Warning(MaterialDiagnosticCode::PrerequisiteMissing, StringView(),
                           "Terrain grass is not generated yet, so nothing reads these weights");
}

Result<void> CheckPhysicalMaterialOutput(MaterialLoweringContext& context) noexcept {
    auto counted = CheckInputCount(context, MaxTerrainPhysicalMaterialOutputInputs);
    if (!counted || !counted.Value()) {
        return counted ? Result<void>::Success() : Result<void>::Failure(counted.Error());
    }

    auto properties = context.Properties();
    auto pins = context.DynamicPins();
    if (!properties || !pins) {
        return Result<void>::Failure(!properties ? properties.Error() : pins.Error());
    }

    if (properties.Value() == nullptr) {
        return Result<void>::Success();
    }

    auto list = properties.Value()->OpenStructArray(
        "inputs", GeneratedType<TerrainPhysicalMaterialInput>::Schema());
    if (!list) {
        return ReportPropertyError(context, list.Error());
    }

    for (usize index = 0; index < pins.Value().Size() && index < list.Value().Count(); ++index) {
        auto item = list.Value().Element(index);
        if (!item) {
            return ReportPropertyError(context, item.Error());
        }

        auto reference = item.Value().OpenStruct(
            "physicalMaterial", GeneratedType<material::MaterialAssetReference>::Schema());
        if (!reference) {
            return ReportPropertyError(context, reference.Error());
        }

        auto asset = reference.Value().ReadGuid("assetId", Guid{});
        if (!asset) {
            return ReportPropertyError(context, asset.Error());
        }

        if (asset.Value() == Guid{}) {
            return context.Error(MaterialDiagnosticCode::InvalidProperty, pins.Value()[index].key,
                                 "Physical material not set.");
        }
    }

    // TODO(TN15): 물리 재질을 굽는 pass가 이 출력을 읽으면 지운다.
    return context.Warning(
        MaterialDiagnosticCode::PrerequisiteMissing, StringView(),
        "Terrain physical materials are not baked yet, so nothing reads these weights");
}

} // namespace rocks::terrain_material
