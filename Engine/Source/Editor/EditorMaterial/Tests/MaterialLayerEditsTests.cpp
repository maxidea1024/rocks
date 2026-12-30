#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Layers/MaterialLayerEdits.h"

#include <Core/Memory/SystemAllocator.h>
#include <MaterialCook/MaterialLayerResolve.h>
#include <TestSupport/Test.h>

// 레이어 스택 고치기의 시험이다(Docs/Design/MaterialEditor 15.8절 ME9f1).
using namespace rocks;
using namespace rocks::editor;

namespace material_layer_edits_tests_file {

namespace {

constexpr Guid FirstId{0x31, 1};
constexpr Guid SecondId{0x31, 2};
constexpr Guid ThirdId{0x31, 3};
constexpr Guid RustId{0x32, 1};
constexpr Guid SnowId{0x32, 2};
constexpr Guid MixId{0x32, 3};

// 배경과 레이어 셋이다(Rust, Snow, 빈 것).
bool FillStack(MaterialLayerStackView& stack) noexcept {
    return AddMaterialLayer(stack, FirstId) && AddMaterialLayer(stack, SecondId) &&
           AddMaterialLayer(stack, ThirdId) &&
           SetMaterialLayerFunction(stack, 1, MaterialLayerSlot::Layer, RustId) &&
           SetMaterialLayerFunction(stack, 1, MaterialLayerSlot::Blend, MixId) &&
           SetMaterialLayerFunction(stack, 2, MaterialLayerSlot::Layer, SnowId);
}

// parent를 그대로 물려받은 스택이다.
bool Inherit(const MaterialLayerStackView& parent, MaterialLayerStackView& out) noexcept {
    if (!CopyMaterialLayerStack(parent, out)) {
        return false;
    }

    for (MaterialLayerView& layer : out.layers) {
        layer.linkState = MaterialLayerLinkState::LinkedToParent;
    }

    return true;
}

bool HasOrder(const MaterialLayerStackView& stack, Span<const Guid> ids) noexcept {
    if (stack.layers.Size() != ids.Size()) {
        return false;
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        if (!(stack.layers[index].value.layerId == ids[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(MaterialLayerEdits_AddNamesLayers) {
    SystemAllocator allocator;
    MaterialLayerStackView stack(allocator);
    REQUIRE(AddMaterialLayer(stack, FirstId));
    REQUIRE(stack.layers.Size() == 2);
    CHECK(stack.layers[0].value.layerId == MaterialBackgroundLayerId);
    CHECK(stack.layers[0].displayName.View() == "Background");
    CHECK(stack.layers[1].displayName.View() == "Layer 1");
    CHECK(stack.layers[1].linkState == MaterialLayerLinkState::NotFromParent);
    CHECK(stack.layers[1].value.visible);

    // 지운 뒤에 더해도 남은 이름과 겹치지 않는다.
    REQUIRE(AddMaterialLayer(stack, SecondId));
    auto removed = RemoveMaterialLayer(stack, 1);
    REQUIRE(removed && removed.Value());
    CHECK(stack.deletedParentLayerIds.IsEmpty());
    REQUIRE(AddMaterialLayer(stack, ThirdId));
    CHECK(stack.layers[1].displayName.View() == "Layer 2");
    CHECK(stack.layers[2].displayName.View() == "Layer 3");
}

TEST(MaterialLayerEdits_BackgroundStays) {
    SystemAllocator allocator;
    MaterialLayerStackView stack(allocator);
    REQUIRE(FillStack(stack));
    CHECK(!RemoveMaterialLayer(stack, 0).Value());
    CHECK(!MoveMaterialLayer(stack, 0, 2).Value());
    CHECK(!MoveMaterialLayer(stack, 2, 0).Value());
    CHECK(!RenameMaterialLayer(stack, 0, "Base").Value());
    CHECK(!SetMaterialLayerVisible(stack, 0, false));
    CHECK(!IsolateMaterialLayer(stack, 0));
    CHECK(!SetMaterialLayerFunction(stack, 0, MaterialLayerSlot::Blend, MixId));
    CHECK(SetMaterialLayerFunction(stack, 0, MaterialLayerSlot::Layer, RustId));
    // 없는 번호도 같다.
    CHECK(!RemoveMaterialLayer(stack, 9).Value());
    CHECK(!SetMaterialLayerFunction(stack, 9, MaterialLayerSlot::Layer, RustId));
    CHECK(MaterialLayerFunctionAt(stack, 9, MaterialLayerSlot::Layer) == Guid{});
}

TEST(MaterialLayerEdits_MoveInsertsAtGap) {
    SystemAllocator allocator;
    MaterialLayerStackView stack(allocator);
    REQUIRE(FillStack(stack));
    // 제자리의 두 틈은 바뀌지 않는다.
    CHECK(!MoveMaterialLayer(stack, 2, 2).Value());
    CHECK(!MoveMaterialLayer(stack, 2, 3).Value());
    CHECK(!MoveMaterialLayer(stack, 1, 5).Value());

    CHECK(MoveMaterialLayer(stack, 1, 4).Value());
    const Guid top[] = {MaterialBackgroundLayerId, SecondId, ThirdId, FirstId};
    CHECK(HasOrder(stack, top));
    CHECK(stack.layers[3].value.layer == RustId);
    CHECK(stack.layers[3].displayName.View() == "Layer 1");

    CHECK(MoveMaterialLayer(stack, 3, 1).Value());
    const Guid bottom[] = {MaterialBackgroundLayerId, FirstId, SecondId, ThirdId};
    CHECK(HasOrder(stack, bottom));
}

TEST(MaterialLayerEdits_IsolateToggles) {
    SystemAllocator allocator;
    MaterialLayerStackView stack(allocator);
    REQUIRE(FillStack(stack));
    // 숨긴 레이어도 하나만 보인다.
    REQUIRE(SetMaterialLayerVisible(stack, 2, false));
    CHECK(IsolateMaterialLayer(stack, 2));
    CHECK(stack.layers[0].value.visible);
    CHECK(!stack.layers[1].value.visible);
    CHECK(stack.layers[2].value.visible);
    CHECK(!stack.layers[3].value.visible);

    CHECK(IsolateMaterialLayer(stack, 2));
    for (const MaterialLayerView& layer : stack.layers) {
        CHECK(layer.value.visible);
    }
}

TEST(MaterialLayerEdits_NameAndFunctionUnlink) {
    SystemAllocator allocator;
    MaterialLayerStackView parent(allocator);
    MaterialLayerStackView stack(allocator);
    REQUIRE(FillStack(parent) && Inherit(parent, stack));
    CHECK(MatchesParentLayers(stack, parent));
    CHECK(!HasUnlinkedMaterialLayers(stack));

    // 보임과 거르기는 끊지 않는다.
    CHECK(SetMaterialLayerVisible(stack, 1, false));
    CHECK(SetMaterialLayerRestricted(stack, 1, MaterialLayerSlot::Blend, true));
    CHECK(stack.layers[1].linkState == MaterialLayerLinkState::LinkedToParent);
    CHECK(!MatchesParentLayers(stack, parent));

    CHECK(!RenameMaterialLayer(stack, 1, "  ").Value());
    CHECK(!RenameMaterialLayer(stack, 1, "Layer 1").Value());
    CHECK(stack.layers[1].linkState == MaterialLayerLinkState::LinkedToParent);
    CHECK(RenameMaterialLayer(stack, 1, " Rust ").Value());
    CHECK(stack.layers[1].displayName.View() == "Rust");
    CHECK(stack.layers[1].linkState == MaterialLayerLinkState::UnlinkedFromParent);

    CHECK(SetMaterialLayerFunction(stack, 2, MaterialLayerSlot::Layer, RustId));
    CHECK(stack.layers[2].linkState == MaterialLayerLinkState::UnlinkedFromParent);
    CHECK(UnlinkMaterialLayer(stack, 3));
    CHECK(!UnlinkMaterialLayer(stack, 3));
    CHECK(HasUnlinkedMaterialLayers(stack));
}

TEST(MaterialLayerEdits_RelinkRestoresParent) {
    SystemAllocator allocator;
    MaterialLayerStackView parent(allocator);
    MaterialLayerStackView stack(allocator);
    REQUIRE(FillStack(parent) && Inherit(parent, stack));
    CHECK(!RelinkMaterialLayers(stack, parent).Value());

    CHECK(RemoveMaterialLayer(stack, 1).Value());
    REQUIRE(stack.deletedParentLayerIds.Size() == 1);
    CHECK(stack.deletedParentLayerIds[0] == FirstId);
    CHECK(SetMaterialLayerFunction(stack, 1, MaterialLayerSlot::Layer, RustId));
    REQUIRE(AddMaterialLayer(stack, Guid{0x31, 9}));

    MaterialLayerStackView before(allocator);
    REQUIRE(CopyMaterialLayerStack(stack, before));
    CHECK(RelinkMaterialLayers(stack, parent).Value());
    const Guid order[] = {MaterialBackgroundLayerId, FirstId, SecondId, ThirdId, Guid{0x31, 9}};
    CHECK(HasOrder(stack, order));
    CHECK(stack.layers[2].value.layer == SnowId);
    CHECK(!HasUnlinkedMaterialLayers(stack));

    // 함수가 바뀐 자리만 비운다.
    Array<MaterialLayerScope> scopes(allocator);
    REQUIRE(CollectChangedLayerScopes(before, stack, scopes));
    REQUIRE(scopes.Size() == 1);
    CHECK(scopes[0].kind == material::ParameterScopeKind::Layer);
    CHECK(scopes[0].layerId == SecondId);
}

TEST(MaterialLayerEdits_RemovedLayerLosesBothScopes) {
    SystemAllocator allocator;
    MaterialLayerStackView before(allocator);
    MaterialLayerStackView after(allocator);
    REQUIRE(FillStack(before) && CopyMaterialLayerStack(before, after));
    Array<MaterialLayerScope> scopes(allocator);
    CHECK(MoveMaterialLayer(after, 1, 4).Value());
    REQUIRE(CollectChangedLayerScopes(before, after, scopes));
    CHECK(scopes.IsEmpty());

    CHECK(RemoveMaterialLayer(after, 3).Value());
    REQUIRE(CollectChangedLayerScopes(before, after, scopes));
    REQUIRE(scopes.Size() == 2);
    CHECK(scopes[0].layerId == FirstId && scopes[1].layerId == FirstId);
    CHECK(scopes[1].kind == material::ParameterScopeKind::LayerBlend);
}

} // namespace material_layer_edits_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
