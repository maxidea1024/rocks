#include "TerrainNodeLowerings.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/AssetId.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassOutputProperties.generated.h>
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

// 출력 노드의 배열 list에서 원소의 에셋 참조 reference가 빈 원소마다 핀 키로 empty를 부른다.
// empty가 거짓이면 멈춘다. 속성을 읽지 못하면 진단하고 거짓이다.
template <class OnEmpty>
Result<bool> ForEachEmptyReference(MaterialLoweringContext& context, StringView list,
                                   const TypeSchema& element, StringView reference,
                                   OnEmpty&& empty) noexcept {
    const auto unreadable = [&context](ErrorCode error) noexcept {
        auto reported = ReportPropertyError(context, error);
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    };

    auto properties = context.Properties();
    auto pins = context.DynamicPins();
    if (!properties || !pins) {
        return Result<bool>::Failure(!properties ? properties.Error() : pins.Error());
    }

    if (properties.Value() == nullptr) {
        return Result<bool>::Success(true);
    }

    auto items = properties.Value()->OpenStructArray(list, element);
    if (!items) {
        return unreadable(items.Error());
    }

    for (usize index = 0; index < pins.Value().Size() && index < items.Value().Count(); ++index) {
        auto item = items.Value().Element(index);
        if (!item) {
            return unreadable(item.Error());
        }

        auto value = item.Value().OpenStruct(
            reference, GeneratedType<material::MaterialAssetReference>::Schema());
        if (!value) {
            return unreadable(value.Error());
        }

        auto asset = value.Value().ReadGuid("assetId", Guid{});
        if (!asset) {
            return unreadable(asset.Error());
        }

        if (asset.Value() == Guid{}) {
            auto handled = empty(pins.Value()[index].key);
            if (!handled || !handled.Value()) {
                return handled;
            }
        }
    }

    return Result<bool>::Success(true);
}

// 이름이 앞선 입력과 겹치는 grass 입력마다 알린다. 지형은 이름으로 grass를 찾으므로 뒤의 입력은
// 쓰이지 않는다(6.8.2절). 빈 이름은 겹치지 않는다. 속성은 ForEachEmptyReference가 이미 읽어 보았다.
Result<void> WarnRepeatedGrassNames(MaterialLoweringContext& context) noexcept {
    auto properties = context.Properties();
    auto pins = context.DynamicPins();
    if (!properties || !pins) {
        return Result<void>::Failure(!properties ? properties.Error() : pins.Error());
    }

    if (properties.Value() == nullptr) {
        return Result<void>::Success();
    }

    auto items = properties.Value()->OpenStructArray("grassTypes",
                                                     GeneratedType<TerrainGrassInput>::Schema());
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    SystemAllocator scratch;
    Array<NameKey> seen(scratch);
    for (usize index = 0; index < pins.Value().Size() && index < items.Value().Count(); ++index) {
        auto item = items.Value().Element(index);
        auto name =
            item ? item.Value().ReadText("name") : Result<StringView>::Failure(item.Error());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        const auto key = TryMakeNameKey(name.Value());
        if (!key || key.Value().IsNone()) {
            continue;
        }

        bool isRepeated = false;
        for (const NameKey& earlier : seen) {
            isRepeated = isRepeated || earlier == key.Value();
        }

        auto handled =
            isRepeated
                ? context.Warning(MaterialDiagnosticCode::InvalidProperty, pins.Value()[index].key,
                                  "Another input has the same grass name, so terrain ignores "
                                  "this input.")
                : seen.TryPushBack(key.Value());
        if (!handled) {
            return handled;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CheckGrassOutput(MaterialLoweringContext& context) noexcept {
    auto counted = CheckInputCount(context, MaxTerrainGrassOutputInputs);
    if (!counted || !counted.Value()) {
        return counted ? Result<void>::Success() : Result<void>::Failure(counted.Error());
    }

    // 빈 종류는 지형의 grassTypeOverrides가 채울 수 있으므로 오류가 아니다(6.8.1절).
    auto checked = ForEachEmptyReference(
        context, "grassTypes", GeneratedType<TerrainGrassInput>::Schema(), "grassType",
        [&context](Name pin) noexcept {
            auto warned = context.Warning(MaterialDiagnosticCode::InvalidProperty, pin,
                                          "Grass type not set.");
            return warned ? Result<bool>::Success(true) : Result<bool>::Failure(warned.Error());
        });
    if (!checked || !checked.Value()) {
        return checked ? Result<void>::Success() : Result<void>::Failure(checked.Error());
    }

    if (auto warned = WarnRepeatedGrassNames(context); !warned) {
        return warned;
    }

    // TODO(TN11d): grass map이 이 출력을 읽으면 지운다.
    return context.Warning(MaterialDiagnosticCode::PrerequisiteMissing, StringView(),
                           "Terrain grass is not generated yet, so nothing reads these weights");
}

Result<void> CheckPhysicalMaterialOutput(MaterialLoweringContext& context) noexcept {
    auto counted = CheckInputCount(context, MaxTerrainPhysicalMaterialOutputInputs);
    if (!counted || !counted.Value()) {
        return counted ? Result<void>::Success() : Result<void>::Failure(counted.Error());
    }

    auto checked = ForEachEmptyReference(
        context, "inputs", GeneratedType<TerrainPhysicalMaterialInput>::Schema(),
        "physicalMaterial", [&context](Name pin) noexcept {
            auto failed = context.Error(MaterialDiagnosticCode::InvalidProperty, pin,
                                        "Physical material not set.");
            return failed ? Result<bool>::Success(false) : Result<bool>::Failure(failed.Error());
        });
    if (!checked || !checked.Value()) {
        return checked ? Result<void>::Success() : Result<void>::Failure(checked.Error());
    }

    // TODO(TN15): 물리 재질을 굽는 pass가 이 출력을 읽으면 지운다.
    return context.Warning(
        MaterialDiagnosticCode::PrerequisiteMissing, StringView(),
        "Terrain physical materials are not baked yet, so nothing reads these weights");
}

} // namespace rocks::terrain_material
