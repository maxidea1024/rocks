#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookTestScene.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/DerivedAssetRecipe.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageTags.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialModule.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledStaticVariable.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeMaterialStaticBoolParameter.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeRendererMaterialAccess.h>
#include <Plume/PlumeRendererMaterialParameters.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeRibbonRendererProperties.generated.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <PlumeCook/PlumeRefreshRendererStaticValues.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeSchema/PlumeCookOutTags.h>
#include <PlumeSchema/PlumeStaticSwitchRecipe.h>
#include <TargetProfiles/TargetProfile.h>

// PU6d3 static bool 머티리얼 시험이다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.5·10.19.6절): 레시피 코덱(나중 binding이 이김·이름 byte
// 순·대소문자 접기·금지 글자·빈 목록), 저장 태그 선언(남는 Sprite만, User binding·빠지는 렌더러·빈
// 목록은 없음, 금지 이름은 저장 거부), 쿠킹 교체(두 모드, 낡은 변수 값 Error, 선언되지 않은 레시피
// MissingDependency, 설정 거짓의 static 거짓 렌더러 Error, User binding·옛 에셋은 그대로), 저장 칸
// 다시 고치기의 resolvedStaticValue.
namespace rocks::plume_static_switch_cook_test {

using namespace rocks::plume_system_cook_test;

namespace {

constexpr uint64 SwitchMaterialLow = 0x7740;

// 레시피 코덱 시험의 값 하나를 더한다.
void SwitchValue(Array<PlumeStaticSwitchValue>& values, StringView name, bool value) noexcept {
    PlumeStaticSwitchValue item(values.GetAllocator());
    Need(item.name.TryAssign(name).IsOk(), "name was not assigned");
    item.value = value;
    Need(values.TryPushBack(Move(item)).IsOk(), "value was not added");
}

// version에 Ribbon 렌더러를 더하고 material을 건다.
ObjectHandle SwitchRibbon(SystemCookScene& scene, StringView name, ObjectHandle material) noexcept {
    const ObjectHandle made =
        scene.NewInner<PlumeRibbonRendererProperties>(scene.emitterVersion, name);
    scene.AddRef(scene.emitterVersion, &PlumeEmitterVersion::renderers, made);
    Need(scene.Objects()
             .SetReference(scene.Access(), made,
                           scene.At<PlumeRibbonRendererProperties>(made).material, material)
             .IsOk(),
         "material was not set");
    return made;
}

// version에 Sprite 렌더러를 더하고 material을 건다(null이면 걸지 않는다).
ObjectHandle SwitchSprite(SystemCookScene& scene, StringView name, ObjectHandle material) noexcept {
    const ObjectHandle made =
        scene.NewInner<PlumeSpriteRendererProperties>(scene.emitterVersion, name);
    scene.AddRef(scene.emitterVersion, &PlumeEmitterVersion::renderers, made);
    if (!material.IsNull()) {
        Need(scene.Objects()
                 .SetReference(scene.Access(), made,
                               scene.At<PlumeSpriteRendererProperties>(made).material, material)
                 .IsOk(),
             "material was not set");
    }

    return made;
}

// sprite에 static bool binding을 더한다(variable이 비지 않으면 변수 모드).
void SwitchBinding(SystemCookScene& scene, ObjectHandle sprite, StringView parameter,
                   Optional<bool> constant, StringView variable = StringView(),
                   Optional<bool> resolved = Optional<bool>()) noexcept {
    PlumeMaterialStaticBoolParameter binding;
    if (!parameter.IsEmpty()) {
        binding.materialParameterName = scene.env.Intern(parameter);
    }

    if (!variable.IsEmpty()) {
        binding.staticVariableName = scene.env.Intern(variable);
    }

    binding.staticValue = constant;
    binding.resolvedStaticValue = resolved;
    // Sprite·Ribbon·Mesh 모두 머티리얼 매개변수 목록이 있다.
    PlumeRendererMaterialParameters* parameters =
        PlumeRendererMaterialParametersOf(scene.At<PlumeRendererProperties>(sprite));
    Need(parameters != nullptr && parameters->staticBoolParameters.TryPushBack(binding).IsOk(),
         "binding was not added");
}

// 시스템 태그를 모은다(실패는 그 오류).
Result<void> SwitchTags(SystemCookScene& scene, Array<DerivedAssetRecipe>& recipes) noexcept {
    AssetTypeHookTable hooks(scene.env.allocator, scene.env.types);
    Array<AssetTypeHookRegistration> tokens(scene.env.allocator);
    Need(RegisterPlumeAssetHooks(hooks, tokens).IsOk(), "hooks were not registered");
    AssetTagSink sink(scene.env.allocator);
    if (auto collected = hooks.CollectTags(scene.Objects(), scene.Access(), scene.system,
                                           TypeIdOf<PlumeSystem>(), scene.systemId, sink);
        !collected) {
        return collected;
    }

    recipes.Clear();
    for (const PackageTag& tag : sink.Tags()) {
        DerivedAssetRecipe recipe(scene.env.allocator);
        auto read = ReadDerivedAssetTag(tag.key.View(), tag.value.View(), recipe);
        Need(static_cast<bool>(read), "derived tag was not read");
        if (read.Value()) {
            Need(recipes.TryPushBack(Move(recipe)).IsOk(), "recipe was not kept");
        }
    }

    return Result<void>::Success();
}

void SwitchMarker(SystemCookScene& scene, StringView value = PlumeCookOutVersionValue) noexcept {
    PackageTag tag(scene.env.allocator);
    Need(tag.key.TryAssign(PlumeCookOutVersionTagKey).IsOk() && tag.value.TryAssign(value).IsOk() &&
             scene.entry.tags.TryPushBack(Move(tag)).IsOk(),
         "marker was not added");
}

// 쿠킹 패키지 bytes의 asset Hard 의존 수다.
usize SwitchHardCount(Allocator& allocator, Span<const uint8> bytes, AssetId asset) noexcept {
    PackageReadOptions read;
    read.expectedKind = PackageKind::Cooked;
    auto contents = ReadPackage(allocator, bytes, read);
    Need(static_cast<bool>(contents), "cooked package was not read");
    usize count = 0;
    for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
        count += entry.asset == asset && entry.kind == PackageDependencyKind::Hard ? 1 : 0;
    }

    return count;
}

SystemCookShape SwitchShape(bool show) noexcept {
    SystemCookShape shape;
    shape.callScript = false;
    shape.writeShow = true;
    shape.showValue = show;
    return shape;
}

// 머티리얼·파생 instance 패키지를 가진 쿠킹 장면이다.
struct SwitchCookScene {
    explicit SwitchCookScene(bool show = true) noexcept {
        ready = scene.ready && RegisterMaterialTypes(scene.env.modules).IsOk();
        if (!ready) {
            return;
        }

        scene.Build(SwitchShape(show));
        material = scene.NewRepresentative(materialId, TypeIdOf<Material>(), materialPackage);
        ready = !material.IsNull();
    }

    // value 레시피의 파생 instance 패키지를 만들고 그 id를 돌려준다(opener에 건다).
    AssetId Derived(StringView value) noexcept {
        auto id = DerivedAssetId({PlumeStaticSwitchGeneratorName, materialId, value});
        Need(static_cast<bool>(id), "derived id failed");
        instance =
            scene.NewRepresentative(id.Value(), TypeIdOf<MaterialInstance>(), derivedPackage);
        opener.Add(id.Value(), derivedPackage.Handle());
        return id.Value();
    }

    Result<void> Cook(SystemCookOut& out, Span<const AssetId> derived) noexcept {
        CookContext context = scene.Context(out, &opener, ObjectHandle{}, AssetId{});
        context.derivedAssets = derived;
        return scene.processor.Cook(context);
    }

    SystemCookScene scene;
    const AssetId materialId = SystemCookId(SwitchMaterialLow);
    RootRef<Package> materialPackage;
    RootRef<Package> derivedPackage;
    ObjectHandle material;
    ObjectHandle instance;
    SystemCookOpener opener;
    bool ready = false;
};

} // namespace

// 코덱: 나중 binding이 이기고(대소문자 접기 — 나중 글을 남김) 이름 byte 순이다. 금지 글자·빈
// 목록·순서·중복·값은 거부한다.
TEST(PlumeStaticSwitch_RecipeCodec) {
    SystemAllocator allocator;
    Array<PlumeStaticSwitchValue> values(allocator);
    SwitchValue(values, "Flag", true);
    SwitchValue(values, "Lit", false);
    SwitchValue(values, "flag", false);
    REQUIRE(PlumeCanonicalizeStaticSwitches(values));
    REQUIRE(values.Size() == 2);
    CHECK(values[0].name.View() == "Lit");
    CHECK(values[1].name.View() == "flag");
    CHECK(!values[1].value);

    String text(allocator);
    REQUIRE(
        EncodePlumeStaticSwitchRecipe(material::PlumeSpriteVertexInputName, values.View(), text));
    CHECK(text.View() == "PlumeSprite|Lit=0;flag=0");
    StringView input;
    Array<PlumeStaticSwitchValue> decoded(allocator);
    REQUIRE(DecodePlumeStaticSwitchRecipe(text.View(), input, decoded));
    CHECK(input == "PlumeSprite");
    REQUIRE(decoded.Size() == 2);
    CHECK(decoded[0].name.View() == "Lit" && !decoded[0].value);
    CHECK(decoded[1].name.View() == "flag" && !decoded[1].value);

    for (const StringView bad :
         {StringView(""), StringView("PlumeSprite"), StringView("PlumeSprite|"), StringView("|A=1"),
          StringView("PlumeSprite|B=1;A=1"), StringView("PlumeSprite|A=2"),
          StringView("PlumeSprite|A=1;a=0"), StringView("PlumeSprite|A=1;"),
          StringView("PlumeSprite|=1"), StringView("PlumeSprite|A=1;A=1"),
          StringView("Plume\x01|A=1"), StringView("PlumeSprite|\xff=1")}) {
        CHECK(DecodePlumeStaticSwitchRecipe(bad, input, decoded).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(decoded.IsEmpty());
    }

    for (const StringView name :
         {StringView(""), StringView("A;B"), StringView("A=B"), StringView("A|B"),
          StringView("A\nB"), StringView("A\x7f"), StringView("\xff")}) {
        CHECK(!PlumeStaticSwitchNameValid(name));
        // String은 잘못된 UTF-8을 담지 못하므로 그런 이름은 값 목록에 넣을 수 없다(위 디코드가
        // 거부).
        if (!name.IsValidUtf8()) {
            continue;
        }

        Array<PlumeStaticSwitchValue> one(allocator);
        SwitchValue(one, name, true);
        CHECK(PlumeCanonicalizeStaticSwitches(one).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(PlumeStaticSwitchNameValid("Use 한글"));
    Array<PlumeStaticSwitchValue> empty(allocator);
    CHECK(EncodePlumeStaticSwitchRecipe("PlumeSprite", empty.View(), text).Error() ==
          ErrorCode::InvalidArgument);
}

// 저장 태그 선언: 남는 Sprite의 저장 값 목록으로 레시피 하나(같은 레시피는 하나). 꺼진 렌더러·User
// binding·값 없는 목록은 선언하지 않는다. 금지 이름은 저장을 InvalidArgument로 거부한다.
TEST(PlumeStaticSwitch_TagDeclares) {
    SwitchCookScene fixture;
    REQUIRE(fixture.ready);
    SystemCookScene& scene = fixture.scene;
    const ObjectHandle kept = SwitchSprite(scene, "Kept", fixture.material);
    SwitchBinding(scene, kept, "Flag", Optional<bool>(true));
    SwitchBinding(scene, kept, "Lit", Optional<bool>(), "Emitter.Show", Optional<bool>(false));
    SwitchBinding(scene, kept, "flag", Optional<bool>(false));
    SwitchBinding(scene, kept, StringView(), Optional<bool>(true));
    SwitchBinding(scene, kept, "Unset", Optional<bool>(), "Emitter.Show");
    // 같은 레시피의 둘째 렌더러는 선언을 늘리지 않는다.
    const ObjectHandle twin = SwitchSprite(scene, "Twin", fixture.material);
    SwitchBinding(scene, twin, "flag", Optional<bool>(false));
    SwitchBinding(scene, twin, "Lit", Optional<bool>(false));
    const ObjectHandle off = SwitchSprite(scene, "Off", fixture.material);
    SwitchBinding(scene, off, "Other", Optional<bool>(true));
    scene.At<PlumeRendererProperties>(off).enabled = false;
    const ObjectHandle user = SwitchSprite(scene, "User", fixture.material);
    SwitchBinding(scene, user, "Other", Optional<bool>(true));
    scene.At<PlumeSpriteRendererProperties>(user).materialUserParamBinding.name =
        scene.env.Intern("User.Material");
    const ObjectHandle unset = SwitchSprite(scene, "Unset", fixture.material);
    SwitchBinding(scene, unset, "Other", Optional<bool>(), "Emitter.Show");

    Array<DerivedAssetRecipe> recipes(scene.env.allocator);
    REQUIRE(SwitchTags(scene, recipes));
    REQUIRE(recipes.Size() == 1);
    CHECK(recipes[0].generator.View() == PlumeStaticSwitchGeneratorName);
    CHECK(recipes[0].source == fixture.materialId);
    CHECK(recipes[0].value.View() == "PlumeSprite|Lit=0;flag=0");

    // 저장 칸이 거짓인 렌더러는 설정이 참인 쪽 기준으로 빠지므로 선언하지 않는다(PUD449).
    PlumeRendererProperties& hidden = scene.At<PlumeRendererProperties>(twin);
    REQUIRE(hidden.enabledBinding.rootName.TryAssign("Show"));
    hidden.resolvedStaticEnabled = Optional<bool>(false);
    PlumeRendererProperties& keptValue = scene.At<PlumeRendererProperties>(kept);
    REQUIRE(keptValue.enabledBinding.rootName.TryAssign("Show"));
    keptValue.resolvedStaticEnabled = Optional<bool>(false);
    REQUIRE(SwitchTags(scene, recipes));
    CHECK(recipes.IsEmpty());

    // 금지 글자 이름은 저장 거부다.
    keptValue.resolvedStaticEnabled = Optional<bool>(true);
    SwitchBinding(scene, kept, "A;B", Optional<bool>(true));
    CHECK(SwitchTags(scene, recipes).Error() == ErrorCode::InvalidArgument);
}

// 두 모드의 값으로 만든 레시피의 파생 instance로 material을 바꾼다(쿠킹 패키지는 파생 instance를
// Hard로, 원래 머티리얼은 참조하지 않는다). 편집 객체는 원래 머티리얼로 되돌아온다.
TEST(PlumeStaticSwitch_CookSwapsMaterial) {
    SwitchCookScene fixture;
    REQUIRE(fixture.ready);
    SystemCookScene& scene = fixture.scene;
    const ObjectHandle sprite = SwitchSprite(scene, "Sprite", fixture.material);
    SwitchBinding(scene, sprite, "Flag", Optional<bool>(true));
    SwitchBinding(scene, sprite, "Lit", Optional<bool>(), "Emitter.Show", Optional<bool>(true));
    SwitchMarker(scene);
    const AssetId derived = fixture.Derived("PlumeSprite|Flag=1;Lit=1");

    SystemCookOut out(scene.env.allocator);
    const AssetId declared[] = {derived};
    REQUIRE(fixture.Cook(out, declared));
    CHECK(SwitchHardCount(scene.env.allocator, out.sink.Bytes(), derived) == 1);
    CHECK(SwitchHardCount(scene.env.allocator, out.sink.Bytes(), fixture.materialId) == 0);
    CHECK(scene.At<PlumeSpriteRendererProperties>(sprite).material.Handle() == fixture.material);
    // 쿠킹 동안 비운 static bool binding이 편집 값으로 돌아왔다.
    CHECK(scene.At<PlumeSpriteRendererProperties>(sprite)
              .materialParameters.staticBoolParameters.Size() == 2);
}

// 변수 모드 저장 칸이 컴파일 값과 다르거나 한쪽만 비면 Error(detail = slot << 32 | 렌더러 번호 —
// 앞의 빠지는 렌더러를 센 편집 목록 번호)다. 둘 다 비면(풀리지 않는 변수) 건너뛰고, 목록이 비면
// 바꾸지 않는다.
TEST(PlumeStaticSwitch_VariableMode) {
    for (const Optional<bool>& saved : {Optional<bool>(false), Optional<bool>()}) {
        SwitchCookScene fixture;
        REQUIRE(fixture.ready);
        SystemCookScene& scene = fixture.scene;
        const ObjectHandle first = SwitchSprite(scene, "First", ObjectHandle{});
        scene.At<PlumeRendererProperties>(first).enabled = false;
        const ObjectHandle sprite = SwitchSprite(scene, "Sprite", fixture.material);
        SwitchBinding(scene, sprite, "Lit", Optional<bool>(), "Emitter.Show", saved);
        SwitchMarker(scene);

        SystemCookOut out(scene.env.allocator);
        auto cooked = fixture.Cook(out, {});
        REQUIRE(!cooked);
        CHECK(out.failure.code == AssetDiagnosticCode::PlumeRendererStaticValueStale);
        CHECK(out.failure.detail == 1);
    }

    SwitchCookScene fixture;
    REQUIRE(fixture.ready);
    SystemCookScene& scene = fixture.scene;
    const ObjectHandle sprite = SwitchSprite(scene, "Sprite", fixture.material);
    SwitchBinding(scene, sprite, "Lit", Optional<bool>(), "Emitter.Missing");
    SwitchMarker(scene);
    SystemCookOut out(scene.env.allocator);
    REQUIRE(fixture.Cook(out, {}));
    CHECK(SwitchHardCount(scene.env.allocator, out.sink.Bytes(), fixture.materialId) == 1);
}

// 저장 태그가 선언하지 않은 레시피는 MissingDependency(related = 파생 id)다. 설정이 거짓이라 남은
// static 거짓 렌더러도 같다(PUD449).
TEST(PlumeStaticSwitch_UndeclaredRecipe) {
    for (const bool staticFalse : {false, true}) {
        SwitchCookScene fixture(!staticFalse);
        REQUIRE(fixture.ready);
        SystemCookScene& scene = fixture.scene;
        const ObjectHandle sprite = SwitchSprite(scene, "Sprite", fixture.material);
        SwitchBinding(scene, sprite, "Flag", Optional<bool>(true));
        if (staticFalse) {
            PlumeRendererProperties& value = scene.At<PlumeRendererProperties>(sprite);
            REQUIRE(PlumeSetBindingName(value.enabledBinding, SystemCookShowName,
                                        PlumeRendererSourceMode::Particles, SystemEmitterA));
            value.resolvedStaticEnabled = Optional<bool>(false);
            scene.profile.plumeCookOutStaticDisabledRenderers = false;
        }

        SwitchMarker(scene);
        auto id = DerivedAssetId(
            {PlumeStaticSwitchGeneratorName, fixture.materialId, "PlumeSprite|Flag=1"});
        REQUIRE(id);
        SystemCookOut out(scene.env.allocator);
        auto cooked = fixture.Cook(out, {});
        REQUIRE(!cooked);
        CHECK(out.failure.code == AssetDiagnosticCode::MissingDependency);
        CHECK(out.failure.related == id.Value());
        CHECK(scene.At<PlumeSpriteRendererProperties>(sprite).material.Handle() ==
              fixture.material);
    }
}

// User binding 렌더러와 표지 없는 옛 에셋은 material을 바꾸지 않는다(Warning 로그).
TEST(PlumeStaticSwitch_KeepsMaterial) {
    for (const bool user : {true, false}) {
        SwitchCookScene fixture;
        REQUIRE(fixture.ready);
        SystemCookScene& scene = fixture.scene;
        const ObjectHandle sprite = SwitchSprite(scene, "Sprite", fixture.material);
        SwitchBinding(scene, sprite, "Flag", Optional<bool>(true));
        if (user) {
            scene.At<PlumeSpriteRendererProperties>(sprite).materialUserParamBinding.name =
                scene.env.Intern("User.Material");
            SwitchMarker(scene);
        }

        SystemCookOut out(scene.env.allocator);
        REQUIRE(fixture.Cook(out, {}));
        CHECK(SwitchHardCount(scene.env.allocator, out.sink.Bytes(), fixture.materialId) == 1);
    }
}

// 렌더러를 바꾸지 않는 쿠킹에서는 낡은 변수 값·쓸 수 없는 이름이 Warning이다: 표지 없는 옛 에셋
// (저장 칸이 아직 없는 변수 모드 binding), 머티리얼이 빈 렌더러. 둘 다 원래대로 쿠킹된다.
TEST(PlumeStaticSwitch_StaleWithoutSwap) {
    for (const bool marker : {false, true}) {
        for (const bool badName : {false, true}) {
            SwitchCookScene fixture;
            REQUIRE(fixture.ready);
            SystemCookScene& scene = fixture.scene;
            const ObjectHandle sprite =
                SwitchSprite(scene, "Sprite", marker ? ObjectHandle{} : fixture.material);
            SwitchBinding(scene, sprite, "Lit", Optional<bool>(), "Emitter.Show");
            if (badName) {
                SwitchBinding(scene, sprite, "A;B", Optional<bool>(true));
            }

            if (marker) {
                SwitchMarker(scene);
            }

            SystemCookOut out(scene.env.allocator);
            REQUIRE(fixture.Cook(out, {}));
            CHECK(SwitchHardCount(scene.env.allocator, out.sink.Bytes(), fixture.materialId) ==
                  (marker ? 0U : 1U));
        }
    }
}

// slot 둘이 한 Sprite를 함께 쓰고 변수 값이 slot마다 다르면 그 binding만 값 없음이다: 다시 고치기는
// 그 binding 저장 칸을 비우고(바뀜의 binding 번호), 상수 binding은 그대로다. 값이 같으면 그 값이다
// (손으로 만든 컴파일 기록 — 두 slot A·B).
TEST(PlumeStaticSwitch_SharedSlotConflict) {
    for (const bool differ : {true, false}) {
        SwitchCookScene fixture;
        REQUIRE(fixture.ready);
        SystemCookScene& scene = fixture.scene;
        const ObjectHandle sprite = SwitchSprite(scene, "Sprite", fixture.material);
        SwitchBinding(scene, sprite, "Flag", Optional<bool>(true));
        SwitchBinding(scene, sprite, "Lit", Optional<bool>(), "Emitter.Show", Optional<bool>(true));
        const ObjectHandle emitter =
            scene.At<PlumeSystem>(scene.system).emitters[0].emitter.Handle();
        scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& value) noexcept {
            auto added = scene.Objects().AddElement(scene.Access(), scene.system, value.emitters);
            if (!added) {
                return false;
            }

            PlumeEmitterSlot& slot = value.emitters[added.Value()];
            slot.id = StageEmitterId(1);
            slot.name = scene.env.Intern("B");
            return scene.Objects()
                .SetElementReference(scene.Access(), scene.system, value.emitters, added.Value(),
                                     slot.emitter, emitter)
                .IsOk();
        });

        PlumeCompiledSystemData compiled;
        for (const StringView name : {StringView("A.Show"), StringView("B.Show")}) {
            PlumeCompiledStaticVariable variable(scene.env.allocator);
            variable.type = PlumeTypes::Bool;
            variable.value = name == "B.Show" && differ ? 0 : 1;
            REQUIRE(variable.name.TryAppend(name));
            REQUIRE(compiled.staticVariables.TryPushBack(Move(variable)));
        }

        Array<PlumeRendererStaticValueChange> changes(scene.env.allocator);
        REQUIRE(PlumeRefreshRendererStaticValues(scene.Objects(), scene.Access(), scene.system,
                                                 compiled, true, changes));
        const auto& bindings =
            scene.At<PlumeSpriteRendererProperties>(sprite).materialParameters.staticBoolParameters;
        CHECK(bindings[0].staticValue == Optional<bool>(true));
        if (differ) {
            REQUIRE(changes.Size() == 1);
            CHECK(changes[0].handle == sprite);
            CHECK(changes[0].binding == 1);
            CHECK(!changes[0].after.HasValue());
            CHECK(!bindings[1].resolvedStaticValue.HasValue());
        } else {
            CHECK(changes.IsEmpty());
            CHECK(bindings[1].resolvedStaticValue == Optional<bool>(true));
        }
    }
}

// 저장 칸 다시 고치기: 변수 모드 binding의 resolvedStaticValue를 컴파일 값으로 채우고(바뀜의
// binding 번호), 상수 모드 binding의 남은 칸은 비운다.
TEST(PlumeStaticSwitch_RefreshValues) {
    SwitchCookScene fixture;
    REQUIRE(fixture.ready);
    SystemCookScene& scene = fixture.scene;
    const ObjectHandle sprite = SwitchSprite(scene, "Sprite", fixture.material);
    SwitchBinding(scene, sprite, "Flag", Optional<bool>(true), StringView(), Optional<bool>(true));
    SwitchBinding(scene, sprite, "Lit", Optional<bool>(), "Emitter.Show");

    SystemCookOut out(scene.env.allocator);
    CookContext context = scene.Context(out, &fixture.opener, ObjectHandle{}, AssetId{});
    Array<uint8> format(scene.env.allocator);
    REQUIRE(scene.processor.Compile(context, format));
    PlumeCompiledSystemData compiled;
    REQUIRE(ReadPlumeCompiledSystemData(format.View(), compiled));

    Array<PlumeRendererStaticValueChange> changes(scene.env.allocator);
    REQUIRE(PlumeRefreshRendererStaticValues(scene.Objects(), scene.Access(), scene.system,
                                             compiled, true, changes));
    REQUIRE(changes.Size() == 2);
    CHECK(changes[0].binding == 0);
    CHECK(!changes[0].after.HasValue());
    CHECK(changes[1].binding == 1);
    CHECK(changes[1].after == Optional<bool>(true));
    const auto& bindings =
        scene.At<PlumeSpriteRendererProperties>(sprite).materialParameters.staticBoolParameters;
    CHECK(!bindings[0].resolvedStaticValue.HasValue());
    CHECK(bindings[1].resolvedStaticValue == Optional<bool>(true));

    REQUIRE(PlumeRefreshRendererStaticValues(scene.Objects(), scene.Access(), scene.system,
                                             compiled, true, changes));
    CHECK(changes.IsEmpty());
}

// PU7e5a(10.21.6절): Ribbon은 Sprite와 같은 길이다 — 저장 태그가 PlumeRibbon 레시피를 선언하고,
// 쿠킹이 그 파생 instance로 material을 바꾼 뒤 편집 객체를 되돌린다. Mesh의 static bool은 아직
// 레시피를 내지 않는다(PU7e5b).
TEST(PlumeStaticSwitch_RibbonDeclaresAndSwaps) {
    SwitchCookScene fixture;
    REQUIRE(fixture.ready);
    SystemCookScene& scene = fixture.scene;
    const ObjectHandle ribbon = SwitchRibbon(scene, "Ribbon", fixture.material);
    SwitchBinding(scene, ribbon, "Flag", Optional<bool>(true));
    const ObjectHandle mesh =
        scene.NewInner<PlumeMeshRendererProperties>(scene.emitterVersion, "Mesh");
    scene.AddRef(scene.emitterVersion, &PlumeEmitterVersion::renderers, mesh);
    SwitchBinding(scene, mesh, "Other", Optional<bool>(true));

    Array<DerivedAssetRecipe> recipes(scene.env.allocator);
    REQUIRE(SwitchTags(scene, recipes));
    REQUIRE(recipes.Size() == 1);
    CHECK(recipes[0].source == fixture.materialId);
    CHECK(recipes[0].value.View() == "PlumeRibbon|Flag=1");

    SwitchMarker(scene);
    const AssetId derived = fixture.Derived("PlumeRibbon|Flag=1");
    SystemCookOut out(scene.env.allocator);
    const AssetId declared[] = {derived};
    REQUIRE(fixture.Cook(out, declared));
    CHECK(SwitchHardCount(scene.env.allocator, out.sink.Bytes(), derived) == 1);
    CHECK(SwitchHardCount(scene.env.allocator, out.sink.Bytes(), fixture.materialId) == 0);
    CHECK(scene.At<PlumeRibbonRendererProperties>(ribbon).material.Handle() == fixture.material);
}

// PU7e5a: 판 1 표지(Ribbon 레시피 선언 전)로 저장한 시스템의 Ribbon은 바꾸지 않고 쿠킹이 성공한다
// (Warning — 다시 저장하면 선언된다). Sprite는 판 1에서도 바뀐다. 표지 판 읽기는 "1"·"2"만 안다.
TEST(PlumeStaticSwitch_RibbonNeedsMarkerTwo) {
    CHECK(PlumeCookOutTagVersion("1") == 1);
    CHECK(PlumeCookOutTagVersion("2") == 2);
    CHECK(PlumeCookOutTagVersion("3") == 0);
    CHECK(PlumeCookOutTagVersion("") == 0);

    SwitchCookScene fixture;
    REQUIRE(fixture.ready);
    SystemCookScene& scene = fixture.scene;
    const ObjectHandle ribbon = SwitchRibbon(scene, "Ribbon", fixture.material);
    SwitchBinding(scene, ribbon, "Flag", Optional<bool>(true));
    SwitchMarker(scene, "1");
    SystemCookOut out(scene.env.allocator);
    REQUIRE(fixture.Cook(out, {}));
    CHECK(SwitchHardCount(scene.env.allocator, out.sink.Bytes(), fixture.materialId) == 1);
    CHECK(scene.At<PlumeRibbonRendererProperties>(ribbon).material.Handle() == fixture.material);

    // 같은 판 1에서 Sprite는 선언된 레시피로 바뀐다.
    SwitchCookScene spriteFixture;
    REQUIRE(spriteFixture.ready);
    SystemCookScene& spriteScene = spriteFixture.scene;
    const ObjectHandle sprite = SwitchSprite(spriteScene, "Sprite", spriteFixture.material);
    SwitchBinding(spriteScene, sprite, "Flag", Optional<bool>(true));
    SwitchMarker(spriteScene, "1");
    const AssetId derived = spriteFixture.Derived("PlumeSprite|Flag=1");
    SystemCookOut spriteOut(spriteScene.env.allocator);
    const AssetId declared[] = {derived};
    REQUIRE(spriteFixture.Cook(spriteOut, declared));
    CHECK(SwitchHardCount(spriteScene.env.allocator, spriteOut.sink.Bytes(), derived) == 1);
}

// PU7e5a: 저장 칸 다시 고치기는 Ribbon·Mesh의 변수 모드 binding도 채운다.
TEST(PlumeStaticSwitch_RefreshRibbonMesh) {
    SwitchCookScene fixture;
    REQUIRE(fixture.ready);
    SystemCookScene& scene = fixture.scene;
    const ObjectHandle ribbon = SwitchRibbon(scene, "Ribbon", fixture.material);
    SwitchBinding(scene, ribbon, "Lit", Optional<bool>(), "Emitter.Show");
    const ObjectHandle mesh =
        scene.NewInner<PlumeMeshRendererProperties>(scene.emitterVersion, "Mesh");
    scene.AddRef(scene.emitterVersion, &PlumeEmitterVersion::renderers, mesh);
    SwitchBinding(scene, mesh, "Lit", Optional<bool>(), "Emitter.Show");

    SystemCookOut out(scene.env.allocator);
    CookContext context = scene.Context(out, &fixture.opener, ObjectHandle{}, AssetId{});
    Array<uint8> format(scene.env.allocator);
    REQUIRE(scene.processor.Compile(context, format));
    PlumeCompiledSystemData compiled;
    REQUIRE(ReadPlumeCompiledSystemData(format.View(), compiled));

    Array<PlumeRendererStaticValueChange> changes(scene.env.allocator);
    REQUIRE(PlumeRefreshRendererStaticValues(scene.Objects(), scene.Access(), scene.system,
                                             compiled, true, changes));
    REQUIRE(changes.Size() == 2);
    CHECK(changes[0].handle == ribbon);
    CHECK(changes[0].after == Optional<bool>(true));
    CHECK(changes[1].handle == mesh);
    CHECK(changes[1].after == Optional<bool>(true));
    CHECK(scene.At<PlumeRibbonRendererProperties>(ribbon)
              .materialParameters.staticBoolParameters[0]
              .resolvedStaticValue == Optional<bool>(true));
    CHECK(scene.At<PlumeMeshRendererProperties>(mesh)
              .materialParameters.staticBoolParameters[0]
              .resolvedStaticValue == Optional<bool>(true));
}

} // namespace rocks::plume_static_switch_cook_test

#endif
