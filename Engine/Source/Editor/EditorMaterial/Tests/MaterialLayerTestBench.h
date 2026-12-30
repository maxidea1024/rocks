#pragma once

#include "../Private/Layers/MaterialLayerEdits.h"
#include "MaterialFunctionInstanceTestBench.h"
#include "MaterialLayerNodeFixture.h"

#include <Base/Compiler.h>

// 레이어가 있는 머티리얼 인스턴스의 시험대다: 바탕 머티리얼에 배경(BaseFunction)과 Moss
// (NextFunction, 혼합 Mix)의 두 레이어가 있다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

inline constexpr uint64 MixFunctionId = 4714;
inline constexpr Guid MixParameter{0x4d49, 7};
inline constexpr Guid MossLayerId{0x4d4b, 1};
inline constexpr Guid NewLayerId{0x4d4b, 2};
inline constexpr float BaseMix = 0.0625f;

struct LayerInstanceBench : FunctionInstanceBench {
    using LayerChange = Delegate<Result<bool>(MaterialLayerStackView&)>;

    LayerInstanceBench() noexcept {
        ok = ok && MakeAsset<MaterialFunction>("MLB_Mix", MixFunctionId) &&
             FillFunction(MixFunctionId, "Mix", MixParameter, BaseMix) && MakeLayers() &&
             SetUsage(MixFunctionId, material::MaterialFunctionUsage::LayerBlend) && AddLayerNode();
    }

    bool SetUsage(uint64 id, material::MaterialFunctionUsage usage) noexcept {
        return WithBorrow<MaterialFunction>(set->Registry(), RepresentativeOf(*set, id),
                                            [&](MaterialFunction& value) noexcept {
                                                value.usage = usage;
                                                return true;
                                            });
    }

    bool AddLayerNode() noexcept {
        const material_layer_test::NodeLayer layers[] = {
            {editor::MaterialBackgroundLayerId, "Background", FixedId(BaseFunctionId), {}},
            {MossLayerId, "Moss", FixedId(NextFunctionId), FixedId(MixFunctionId)}};
        return material_layer_test::AddLayerNode(env, *set, RepresentativeOf(*set, BaseMaterialId),
                                                 layers);
    }

    // 레이어의 자리에 든 파라미터의 줄 번호다.
    usize LayerRowOf(material::ParameterScopeKind kind, Guid layer, StringView name) noexcept {
        const Span<const MaterialInstanceRow> rows = instances->Rows();
        for (usize index = 0; index < rows.Size(); ++index) {
            const MaterialInstanceParameter& parameter = rows[index].parameter;
            if (rows[index].kind == MaterialInstanceRowKind::Parameter &&
                parameter.key.scope.kind == kind && parameter.key.scope.layer == layer &&
                parameter.name.View() == name) {
                return index;
            }
        }

        return IndexNone;
    }

    const MaterialLayerStackView& Stack() noexcept {
        return instances->Layers().own;
    }

    bool OverridesStack() noexcept {
        bool overrides = false;
        CHECK(With(ChildInstanceId, [&](MaterialInstance& value) noexcept {
            overrides = value.overridesLayerStack;
            return overrides || value.layers.Size() == 0;
        }));
        return overrides;
    }
};

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
