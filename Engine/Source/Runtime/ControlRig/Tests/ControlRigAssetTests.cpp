#include "RigTestHierarchy.h"

#include <AssetRuntime/Tests/AssetTestSupport.h>

#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigModule.h>
#include <Object/ObjectRegistry.h>
#include <Object/ValueSame.h>

// rig 에셋의 저장과 쿠킹의 시험이다(Docs/Design/ControlRig 8.1절).
using namespace rocks;
using namespace rocks::rig_test;

namespace {

constexpr uint64 RigNumber = 0x435452;

// 필드마다 기본값이 아닌 값을 넣는다.
void FillAsset(RigScene& scene, ControlRig& rig) noexcept {
    Allocator& allocator = scene.allocator;
    ControlRigElement hand(allocator);
    hand.kind = RigElementKind::Control;
    hand.name = scene.Text("hand");
    hand.transform = Turned(10.0, 20.0, 30.0, 4.0);
    ControlRigParent parent;
    parent.kind = RigElementKind::Pivot;
    parent.name = scene.Text("grip");
    parent.weight = Vec3d(0.5, 0.25, 0.125);
    CHECK(hand.parents.TryPushBack(parent));
    CHECK(hand.tags.TryPushBack(scene.Text("Arm")));
    ControlRigMetadata metadata(allocator);
    metadata.name = scene.Text("target");
    metadata.type = RigValueType::Element;
    metadata.isArray = true;
    CHECK(metadata.value.numbers.TryPushBack(1.0));
    CHECK(metadata.value.names.TryPushBack(scene.Text("grip")));
    CHECK(hand.metadata.TryPushBack(Move(metadata)));
#if ROCKS_WITH_EDITOR_DATA
    hand.isFromSkeleton = true;
#endif
    CHECK(rig.elements.TryPushBack(Move(hand)));

    ControlRigControl control(allocator);
    control.name = scene.Text("hand");
    control.type = RigControlType::Float;
    control.role = RigControlRole::Display;
    control.primaryAxis = RigControlAxis::Y;
    control.rotationOrder = RigRotationOrder::YZX;
    ControlRigLimit limit;
    limit.minimum = -1.0;
    limit.maximum = 2.0;
    limit.hasMinimum = true;
    limit.hasMaximum = true;
    CHECK(control.limits.TryPushBack(limit));
    CHECK(control.value.TryPushBack(1.5));
    control.isShapeVisible = false;
    control.shapeColor = Color::Green();
    control.shapeName = scene.Text("Circle");
    control.shapeTransform = At(1.0, 2.0, 3.0);
    CHECK(rig.controls.TryPushBack(Move(control)));
    CHECK(rig.program.TryPushBack(7));

#if ROCKS_WITH_EDITOR_DATA
    ControlRigVariable variable(allocator);
    variable.name = scene.Text("space");
    variable.type = RigValueType::Enum;
    variable.enumType = scene.Text("rocks::RigSpace");
    variable.isArray = true;
    variable.isPublic = true;
    CHECK(variable.defaultValue.numbers.TryPushBack(1.0));
    CHECK(rig.variables.TryPushBack(Move(variable)));
#endif
}

} // namespace

TEST(ControlRigAsset_KeepsValuesThroughSaving) {
    constexpr PackageKind Kinds[] = {PackageKind::Editor, PackageKind::Cooked};
    for (const PackageKind kind : Kinds) {
        RigScene scene;
        asset_test::AssetEnv env(&scene.names);
        REQUIRE(env.Ready() && RegisterControlRigTypes(env.modules));
        ObjectRegistry& registry = *env.source;
        ConstructionContext transaction(registry, registry.OwnerAccess());
        auto made = NewPackage(transaction, asset_test::FixedId(RigNumber), kind);
        REQUIRE(made);
        auto asset =
            NewRepresentativeAsset(transaction, made.Value(), GeneratedType<ControlRig>::Id());
        REQUIRE(asset);
        auto root = transaction.Commit();
        REQUIRE(root);
        ControlRig* const source = asset_test::Pointer<ControlRig>(registry, asset.Value());
        REQUIRE(source != nullptr);
        FillAsset(scene, *source);
        const bool isEditor = kind == PackageKind::Editor;
        const PackageWriteOptions options =
            isEditor ? asset_test::EditorOptions() : asset_test::CookedOptions();
        Array<uint8> files[1] = {
            asset_test::Write(env.allocator, registry, root.Value().Handle(), options)};
        REQUIRE(!files[0].IsEmpty());
        ObjectRegistry& target = *env.target;
        RootRef<Object> roots[1];
        ObjectHandle handles[1];
        REQUIRE(asset_test::LoadAll(env, target, files, kind, nullptr, roots, handles));
        auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
        REQUIRE(found);
        ControlRig* const loaded = asset_test::Pointer<ControlRig>(target, found.Value());
        REQUIRE(loaded != nullptr);
        CHECK(loaded->program.Size() == 1 && loaded->program[0] == 7);
        CHECK(
            detail::ValueSame<Array<ControlRigControl>>::Same(loaded->controls, source->controls));
        REQUIRE(loaded->elements.Size() == 1);
#if ROCKS_WITH_EDITOR_DATA
        // 가져온 본의 표시, 변수, 문서는 편집기만 쓴다.
        CHECK(loaded->elements[0].isFromSkeleton == isEditor);
        CHECK(loaded->variables.Size() == (isEditor ? 1u : 0u));
        CHECK(!isEditor || detail::ValueSame<Array<ControlRigVariable>>::Same(loaded->variables,
                                                                              source->variables));
        source->elements[0].isFromSkeleton = isEditor;
#endif
        CHECK(
            detail::ValueSame<Array<ControlRigElement>>::Same(loaded->elements, source->elements));
    }
}
