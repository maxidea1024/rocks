#include "../Private/Layers/MaterialLayerPicks.h"
#include "MaterialInstanceAssetBench.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

// 레이어 자리에 고를 수 있는 함수를 가리는 시험이다(Docs/Design/MaterialEditor 15.8절).
namespace material_layer_picks_tests_file {

using namespace rocks;
using namespace material_instance_asset_test;
using editor::MaterialLayerSlot;
using material::MaterialFunctionUsage;

namespace {

constexpr StringView GeneralPath = "/Game/Layers/MF_General";
constexpr StringView LayerPath = "/Game/Layers/ML_Rust";
constexpr StringView BlendPath = "/Game/Layers/MLB_Mask";
constexpr StringView LayerInstancePath = "/Game/Layers/ML_Rust_Inst";
constexpr StringView InnerInstancePath = "/Game/Layers/ML_Rust_Inst_Inst";

struct PickRig {
    PickRig() noexcept {
        if (!bench.ok) {
            return;
        }

        general = bench.MakeAsset<MaterialFunction>(GeneralPath);
        layer = MakeFunction(LayerPath, MaterialFunctionUsage::Layer);
        blend = MakeFunction(BlendPath, MaterialFunctionUsage::LayerBlend);
        layerInstance = bench.MakeInstance(LayerInstancePath, layer);
        innerInstance = bench.MakeInstance(InnerInstancePath, layerInstance);
        ok = !general.IsNull() && !layer.IsNull() && !blend.IsNull() && !layerInstance.IsNull() &&
             !innerInstance.IsNull();
    }

    AssetId MakeFunction(StringView path, MaterialFunctionUsage usage) noexcept {
        const AssetId made = bench.MakeAsset<MaterialFunction>(path);
        return !made.IsNull() && SetUsage(made, usage) ? made : AssetId{};
    }

    bool SetUsage(AssetId asset, MaterialFunctionUsage usage) noexcept {
        return bench.With<MaterialFunction>(asset, [&](MaterialFunction& value) noexcept {
            value.usage = usage;
            return true;
        });
    }

    bool Picks(MaterialLayerSlot slot, AssetId candidate, AssetId related = {}) noexcept {
        return editor::CanPickMaterialLayerFunction(
            bench.Packages(), bench.Session().Service().Index(), slot, related, candidate);
    }

    Result<editor::MaterialFunctionRoot> RootOf(AssetId asset) noexcept {
        return editor::FindMaterialFunctionRoot(bench.Packages(), bench.Session().Service().Index(),
                                                asset);
    }

    InstanceAssetBench bench;
    AssetId general{};
    AssetId layer{};
    AssetId blend{};
    AssetId layerInstance{};
    AssetId innerInstance{};
    bool ok = false;
};

} // namespace

// 레이어 자리는 레이어와 일반 함수, 혼합 자리는 혼합만 받는다. 인스턴스는 뿌리의 쓰임을 따른다.
TEST(MaterialLayerPicks_FollowUsage) {
    PickRig rig;
    REQUIRE(rig.ok);
    CHECK(rig.Picks(MaterialLayerSlot::Layer, rig.general));
    CHECK(rig.Picks(MaterialLayerSlot::Layer, rig.layer));
    CHECK(rig.Picks(MaterialLayerSlot::Layer, rig.layerInstance));
    CHECK(rig.Picks(MaterialLayerSlot::Layer, rig.innerInstance));
    CHECK(!rig.Picks(MaterialLayerSlot::Layer, rig.blend));

    CHECK(rig.Picks(MaterialLayerSlot::Blend, rig.blend));
    CHECK(!rig.Picks(MaterialLayerSlot::Blend, rig.layer));
    CHECK(!rig.Picks(MaterialLayerSlot::Blend, rig.general));
    CHECK(!rig.Picks(MaterialLayerSlot::Blend, rig.innerInstance));

    // 저장하지 않은 쓰임도 바로 따른다.
    REQUIRE(rig.SetUsage(rig.layer, MaterialFunctionUsage::LayerBlend));
    CHECK(rig.Picks(MaterialLayerSlot::Blend, rig.innerInstance));

    // 함수가 아니거나 색인에 없는 에셋은 받지 않는다.
    CHECK(!rig.Picks(MaterialLayerSlot::Layer, rig.bench.rock));
    CHECK(rig.RootOf(rig.bench.rock).Error() == ErrorCode::TypeMismatch);
    CHECK(rig.RootOf(FixedId(0x9f9f)).Error() == ErrorCode::NotFound);
}

// 거르기를 켜면 뿌리가 같은 것만 남는다.
TEST(MaterialLayerPicks_NarrowToTheSameRoot) {
    PickRig rig;
    REQUIRE(rig.ok);
    const auto root = rig.RootOf(rig.innerInstance);
    REQUIRE(root.IsOk());
    REQUIRE(root.Value().function == rig.layer);
    CHECK(root.Value().usage == MaterialFunctionUsage::Layer);
    CHECK(rig.Picks(MaterialLayerSlot::Layer, rig.layer, rig.layer));
    CHECK(rig.Picks(MaterialLayerSlot::Layer, rig.layerInstance, rig.layer));
    CHECK(!rig.Picks(MaterialLayerSlot::Layer, rig.general, rig.layer));
}

} // namespace material_layer_picks_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
