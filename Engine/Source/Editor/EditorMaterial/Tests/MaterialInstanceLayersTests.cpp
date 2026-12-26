#include "MaterialLayerTestBench.h"

#include <Base/Compiler.h>

// 인스턴스의 레이어 스택 쓰기 시험이다(Docs/Design/MaterialEditor 15.8절): 편집 하나의 undo 하나,
// 부모와 같아진 스택, 함수를 바꾼 자리의 override, 부모로 되돌리기, 깨진 스택과 없는 스택.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

using editor::MaterialLayerSlot;
using material::ParameterScopeKind;

constexpr usize InstanceMossLayer = 1;

LayerInstanceBench::LayerChange Show(bool isVisible) noexcept {
    return LayerInstanceBench::LayerChange::CreateLambda(
        [isVisible](MaterialLayerStackView& stack) noexcept {
            return Result<bool>::Success(
                editor::SetMaterialLayerVisible(stack, InstanceMossLayer, isVisible));
        });
}

LayerInstanceBench::LayerChange SetMossFunction(uint64 function) noexcept {
    return LayerInstanceBench::LayerChange::CreateLambda(
        [function](MaterialLayerStackView& stack) noexcept {
            return Result<bool>::Success(editor::SetMaterialLayerFunction(
                stack, InstanceMossLayer, MaterialLayerSlot::Layer, FixedId(function).value));
        });
}

} // namespace

// 덮지 않은 인스턴스는 부모의 스택을 보인다. 레이어를 더하면 undo 하나이고, undo와 redo가 스택을
// 함께 되돌린다.
TEST(MaterialInstanceLayers_OneUndoPerEdit) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    CHECK(bench.instances->Layers().hasStack && !bench.instances->Layers().isOverridden);
    REQUIRE(bench.Stack().layers.Size() == 2);
    CHECK(bench.Stack().layers[InstanceMossLayer].displayName.View() == "Moss");
    CHECK(bench.Stack().layers[InstanceMossLayer].linkState ==
          MaterialLayerLinkState::LinkedToParent);

    uint32 rebuilt = 0;
    bench.instances->SetOnRowsChanged(
        MaterialInstanceEditing::ChangeHandler::CreateLambda([&rebuilt]() noexcept { ++rebuilt; }));
    const auto add =
        LayerInstanceBench::LayerChange::CreateLambda([](MaterialLayerStackView& stack) noexcept {
            auto added = editor::AddMaterialLayer(stack, NewLayerId);
            return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
        });
    auto edited = bench.instances->EditLayers("Add Layer", add);
    REQUIRE(edited && edited.Value());
    CHECK(rebuilt == 1);
    CHECK(bench.UndoCount() == 1 && bench.editing->History().NextUndoTitle() == "Add Layer");
    CHECK(bench.OverridesStack() && bench.Stack().layers.Size() == 3);
    CHECK(bench.Stack().layers[2].linkState == MaterialLayerLinkState::NotFromParent);

    REQUIRE(bench.Undo());
    CHECK(!bench.OverridesStack() && bench.Stack().layers.Size() == 2);
    CHECK(!bench.instances->Layers().isOverridden);
    REQUIRE(bench.Redo());
    REQUIRE(bench.OverridesStack() && bench.Stack().layers.Size() == 3);
    CHECK(bench.Stack().layers[2].value.layerId == NewLayerId);
    CHECK(bench.Stack().layers[InstanceMossLayer].value.layer == FixedId(NextFunctionId).value);

    // 바꾼 것이 없으면 기록도 없다.
    edited = bench.instances->EditLayers("Show Layer", Show(true));
    CHECK(edited && !edited.Value());
    CHECK(bench.UndoCount() == 1);
}

// 부모와 같아진 스택은 덮지 않는다. 덮어 두면 셰이더를 따로 만든다.
TEST(MaterialInstanceLayers_DropsAStackLikeItsParent) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    REQUIRE(bench.instances->EditLayers("Hide", Show(false)));
    CHECK(bench.OverridesStack() && !bench.Stack().layers[InstanceMossLayer].value.visible);
    REQUIRE(bench.instances->EditLayers("Show", Show(true)));
    CHECK(!bench.OverridesStack() && bench.Stack().layers[InstanceMossLayer].value.visible);
    REQUIRE(bench.Undo());
    CHECK(bench.OverridesStack() && !bench.Stack().layers[InstanceMossLayer].value.visible);
}

// 함수를 바꾼 자리의 override만 사라지고, 같은 undo가 돌려놓는다.
TEST(MaterialInstanceLayers_ClearsTheChangedSlot) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    const struct {
        ParameterScopeKind kind;
        Guid layer;
        StringView name;
        Guid parameter;
    } slots[] = {
        {ParameterScopeKind::Layer, MossLayerId, "gloss", NextGlossParameter},
        {ParameterScopeKind::LayerBlend, MossLayerId, "Mix", MixParameter},
        {ParameterScopeKind::Layer, editor::MaterialBackgroundLayerId, "Gloss", GlossParameter}};
    for (const auto& slot : slots) {
        const usize row = bench.LayerRowOf(slot.kind, slot.layer, slot.name);
        REQUIRE(row != IndexNone && bench.Override(row, true) && bench.SetScalar(row, EditedGloss));
        CHECK(bench.Stored(slot.parameter) == Optional<float>(EditedGloss));
    }

    const usize undos = bench.UndoCount();
    REQUIRE(bench.instances->EditLayers("Set Layer Asset", SetMossFunction(BaseFunctionId)));
    CHECK(bench.UndoCount() == undos + 1);
    CHECK(bench.Stack().layers[InstanceMossLayer].linkState ==
          MaterialLayerLinkState::UnlinkedFromParent);
    CHECK(!bench.Stored(NextGlossParameter).HasValue());
    CHECK(bench.Stored(MixParameter) == Optional<float>(EditedGloss));
    CHECK(bench.Stored(GlossParameter) == Optional<float>(EditedGloss));
    CHECK(bench.LayerRowOf(ParameterScopeKind::Layer, MossLayerId, "Gloss") != IndexNone);
    REQUIRE(bench.Undo());
    CHECK(bench.Stored(NextGlossParameter) == Optional<float>(EditedGloss));
    REQUIRE(bench.Redo());

    // 다시 이으면 부모의 함수로 돌아온다.
    const MaterialLayerStackView& parent = bench.instances->Layers().parent;
    const auto relink = LayerInstanceBench::LayerChange::CreateLambda(
        [&parent](MaterialLayerStackView& stack) noexcept {
            return editor::RelinkMaterialLayers(stack, parent);
        });
    auto relinked = bench.instances->EditLayers("Relink", relink);
    REQUIRE(relinked && relinked.Value());
    CHECK(!bench.OverridesStack());
    CHECK(bench.Stack().layers[InstanceMossLayer].value.layer == FixedId(NextFunctionId).value);
}

// 되돌리면 스택과 레이어의 override가 모두 사라지고 전역 파라미터는 남는다.
TEST(MaterialInstanceLayers_ResetsToTheParent) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    REQUIRE(bench.instances->ResetLayers());
    CHECK(bench.UndoCount() == 0);
    const usize mix = bench.LayerRowOf(ParameterScopeKind::LayerBlend, MossLayerId, "Mix");
    const usize shade = bench.RowOf("Shade");
    REQUIRE(mix != IndexNone && shade != IndexNone);
    REQUIRE(bench.Override(mix, true) && bench.Override(shade, true));
    REQUIRE(bench.instances->EditLayers("Hide", Show(false)));
    const usize undos = bench.UndoCount();
    REQUIRE(bench.instances->ResetLayers());
    CHECK(bench.UndoCount() == undos + 1);
    CHECK(!bench.OverridesStack() && !bench.Stored(MixParameter).HasValue());
    CHECK(bench.Stored(ShadeParameter).HasValue());
    REQUIRE(bench.Undo());
    CHECK(bench.OverridesStack() && bench.Stored(MixParameter).HasValue());
}

// 깨진 스택은 고칠 수 없지만 부모로 되돌릴 수 있다.
TEST(MaterialInstanceLayers_ResetsABrokenStack) {
    LayerInstanceBench bench;
    REQUIRE(bench.ok);
    ObjectRegistry& registry = bench.set->Registry();
    const ObjectHandle child = RepresentativeOf(*bench.set, ChildInstanceId);
    REQUIRE(bench.With(ChildInstanceId, [&](MaterialInstance& value) noexcept {
        auto at = registry.AddElement(bench.set->Access(), child, value.layers);
        if (!at) {
            return false;
        }

        value.layers[at.Value()].linkState = MaterialLayerLinkState::Uninitialized;
        value.overridesLayerStack = true;
        return true;
    }));
    // 스택이 깨지면 줄도 만들지 못한다.
    (void)bench.Start();
    REQUIRE(bench.instances);
    CHECK(bench.instances->Layers().error == ErrorCode::CorruptData);
    CHECK(bench.instances->Layers().isOverridden);
    CHECK(bench.instances->EditLayers("Hide", Show(false)).Error() == ErrorCode::CorruptData);
    REQUIRE(bench.instances->ResetLayers());
    CHECK(bench.instances->Layers().error == ErrorCode::None);
    CHECK(bench.Stack().layers.Size() == 2 && !bench.OverridesStack());
    CHECK(bench.instances->ListError() == ErrorCode::None);
}

// 레이어 노드가 없거나 함수 인스턴스면 스택이 없다.
TEST(MaterialInstanceLayers_WithoutAStack) {
    FunctionInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    CHECK(!bench.instances->Layers().hasStack);
    CHECK(bench.instances->EditLayers("Hide", Show(false)).Error() == ErrorCode::NotFound);
    CHECK(bench.UndoCount() == 0);

    bench.instances.Reset();
    REQUIRE(bench.Start(ChildFunctionInstanceId));
    CHECK(!bench.instances->Layers().hasStack);
    CHECK(bench.instances->Layers().error == ErrorCode::None);
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
