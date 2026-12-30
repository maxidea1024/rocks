#include <Base/Compiler.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeRendererBoundsInput.h>
#include <Plume/PlumeRendererBoundsNames.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeSpriteLayout.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeValidationRuleSet.generated.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>

// PU6a Sprite 렌더러 자산·binding·layout 시험이다(Docs/Design/Plume/10-Renderers/
// 10.12-Pu6SpriteRenderer.ko.md 10.12.8절): UE 기본값(binding 열아홉), enum 값 순서, 편집·쿠킹
// 패키지 왕복(EditorOnly cutout은 쿠킹에 없음), binding 이름 정하기·풀기·이전 이름, layout
// 열·half·허용 타입 경고·보이기 tag·이전 슬롯·material parameter mask.
namespace plume_sprite_renderer_tests_file {

using namespace rocks;
using plume_hand_test::BatchLogs;
using plume_hand_test::TestAllocator;

namespace {

constexpr uint64 EditorPackageId = 0x9130;
constexpr uint64 CookedPackageId = 0x9131;
constexpr StringView FireEmitter = "Fire";
constexpr int32 ChangedSortOrder = 7;
constexpr float ChangedMacroUv = 25.0f;
constexpr float ChangedScalar = 0.75f;
constexpr float ChangedThreshold = 0.25f;
constexpr uint32 ChangedVisibility = 3;
constexpr uint32 DynamicParam0Mask = 0xFu;
constexpr uint32 DynamicParam2Mask = 0xF00u;
constexpr const char* TypeWarning =
    "Plume sprite renderer {Renderer} binding {Binding} has a type the slot does not read; the "
    "renderer uses the default value";
constexpr const char* TagWarning =
    "Plume sprite renderer {Renderer} visibility tag binding {Binding} is not an int attribute; "
    "the renderer draws every particle";

struct Scene {
    Scene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk();
    }

    Name Of(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    // 새 패키지와 대표 자산(PlumeValidationRuleSet — 렌더러를 담을 바깥)을 만든다.
    ObjectHandle NewHolder(uint64 id, PackageKind kind) noexcept {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id), kind);
        if (!made) {
            return ObjectHandle{};
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        return asset_test::Make<Asset>(registry, TypeIdOf<PlumeValidationRuleSet>(), package, "");
    }

    ObjectHandle NewSprite(ObjectHandle holder) noexcept {
        return asset_test::Make<Object>(*env.source, TypeIdOf<PlumeSpriteRendererProperties>(),
                                        holder, "Sprite");
    }

    PlumeSpriteRendererProperties* Sprite(ObjectHandle handle) noexcept {
        return asset_test::Pointer<PlumeSpriteRendererProperties>(*env.source, handle);
    }

    // 지금 패키지를 kind로 쓰고 target에 읽어 "Sprite" 객체를 돌려준다(실패면 null).
    const PlumeSpriteRendererProperties* RoundTrip(PackageKind kind) noexcept {
        const PackageWriteOptions options =
            kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
        Array<uint8> files[1] = {asset_test::Write(env.allocator, *env.source, package, options)};
        if (files[0].IsEmpty()) {
            return nullptr;
        }

        ObjectHandle handles[1];
        if (!asset_test::LoadAll(env, *env.target, files, kind, nullptr,
                                 Span<RootRef<Object>>(&loadedRoot, 1), handles)) {
            return nullptr;
        }

        auto found = env.target->FindObject(env.target->OwnerAccess(), handles[0], "Sprite");
        return found
                   ? asset_test::Pointer<PlumeSpriteRendererProperties>(*env.target, found.Value())
                   : nullptr;
    }

    asset_test::AssetEnv env;
    RootRef<Package> packageRoot;
    RootRef<Object> loadedRoot;
    ObjectHandle package{};
    bool ready = false;
};

bool BindingIs(const PlumeAttributeBinding& binding, StringView root, StringView type,
               PlumeBindingSource source = PlumeBindingSource::ImplicitFromSource) noexcept {
    return binding.rootName.View() == root && binding.type.View() == type &&
           binding.source == source;
}

// name을 mode·Fire로 정한 binding이다(시작 source는 start).
PlumeAttributeBinding SetName(StringView name, PlumeRendererSourceMode mode,
                              PlumeBindingSource start = PlumeBindingSource::ImplicitFromSource) {
    PlumeAttributeBinding binding(TestAllocator(), "Old", "vec3");
    binding.source = start;
    CHECK(PlumeSetBindingName(binding, name, mode, FireEmitter));
    return binding;
}

// binding을 mode·Fire로 푼 완전한 이름이다(묶이지 않았으면 빈 글).
String Resolve(const PlumeAttributeBinding& binding, PlumeRendererSourceMode mode,
               bool* particle = nullptr, bool* bound = nullptr) {
    PlumeResolvedBinding resolved(TestAllocator());
    CHECK(PlumeResolveBinding(binding, mode, FireEmitter, resolved));
    if (particle != nullptr) {
        *particle = resolved.particle;
    }

    if (bound != nullptr) {
        *bound = resolved.bound;
    }

    return Move(resolved.parameterName);
}

// root·source binding의 이전 binding을 mode로 만들어 푼 이름이다(이전 binding은 out에).
String Previous(StringView root, PlumeBindingSource source, PlumeRendererSourceMode mode,
                PlumeAttributeBinding& out) {
    PlumeAttributeBinding original(TestAllocator(), root, "vec3");
    original.source = source;
    CHECK(PlumeMakePreviousBinding(original, mode, FireEmitter, out));
    return Resolve(out, mode);
}

PlumeRendererBindingContext FireContext(bool precise = true) noexcept {
    PlumeRendererBindingContext context;
    context.sourceEmitterName = FireEmitter;
    context.renderDefaults.preciseMotionVectors = precise;
    return context;
}

} // namespace

// UE UNiagaraSpriteRendererProperties·UNiagaraRendererProperties 기본값과 binding 열아홉이다(추상
// 기반은 Plume_AssetClassesAndUeDefaults가 본다).
TEST(Plume_SpriteRendererUeDefaults) {
    Scene scene;
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.NewHolder(EditorPackageId, PackageKind::Editor);
    REQUIRE(!holder.IsNull());
    const PlumeSpriteRendererProperties* sprite = scene.Sprite(scene.NewSprite(holder));
    REQUIRE(sprite != nullptr);
    CHECK(sprite->enabled && sprite->sortOrderHint == 0);
    CHECK(sprite->motionVectorSetting == PlumeRendererMotionVectorSetting::AutoDetect);
    CHECK(sprite->allowInCullProxies);
    CHECK(BindingIs(sprite->enabledBinding, "", "bool"));
    CHECK(sprite->material.Handle().IsNull());
    CHECK(sprite->materialUserParamBinding.name.IsNone());
    CHECK(sprite->materialParameters.attributeBindings.IsEmpty() &&
          sprite->materialParameters.scalarParameters.IsEmpty() &&
          sprite->materialParameters.vectorParameters.IsEmpty() &&
          sprite->materialParameters.textureParameters.IsEmpty() &&
          sprite->materialParameters.staticBoolParameters.IsEmpty());
    CHECK(sprite->sourceMode == PlumeRendererSourceMode::Particles);
    CHECK(sprite->alignment == PlumeSpriteAlignment::Automatic);
    CHECK(sprite->facing == PlumeSpriteFacing::Automatic);
    CHECK(sprite->macroUvRadius == 0.0f);
    CHECK(sprite->pivotInUvSpace == Vec2d(0.5, 0.5));
    CHECK(!sprite->removeHmdRollInVr && sprite->castShadows);
    CHECK(sprite->gpuTranslucentLatency == PlumeGpuTranslucentLatency::ProjectDefault);
    CHECK(sprite->pixelCoverageMode == PlumePixelCoverageMode::Automatic);
    CHECK(sprite->pixelCoverageBlend == 1.0f);
    CHECK(sprite->minFacingCameraBlendDistance == 0.0f &&
          sprite->maxFacingCameraBlendDistance == 0.0f);
    CHECK(sprite->sortMode == PlumeSortMode::None && sprite->sortOnlyWhenTranslucent);
    CHECK(sprite->sortPrecision == PlumeSortPrecision::Default);
    CHECK(sprite->subImageSize == Vec2d(1.0, 1.0) && sprite->subImageBlend);
    CHECK(!sprite->enableCameraDistanceCulling);
    CHECK(sprite->minCameraDistance == 0.0f && sprite->maxCameraDistance == 1000.0f);
    CHECK(sprite->rendererVisibility == 0);
    CHECK(sprite->cutoutVertices.IsEmpty());
#if ROCKS_WITH_EDITOR_DATA
    CHECK(sprite->includeInHitProxy && !sprite->debugDrawEnabled);
    CHECK(!sprite->useMaterialCutoutTexture && !sprite->cutoutIgnoreSubUv);
    CHECK(sprite->cutoutTexture.Handle().IsNull());
    CHECK(sprite->boundingMode == PlumeCutoutVertexCount::Eight);
    CHECK(sprite->opacitySourceMode == PlumeCutoutOpacitySource::Alpha);
    CHECK(sprite->alphaThreshold == 0.1f);
#endif

    struct Expected {
        const PlumeAttributeBinding* binding;
        StringView root;
        StringView type;
    };

    const Expected bindings[] = {
        {&sprite->positionBinding, "Position", "position"},
        {&sprite->colorBinding, "Color", "color"},
        {&sprite->velocityBinding, "Velocity", "vec3"},
        {&sprite->spriteRotationBinding, "SpriteRotation", "float"},
        {&sprite->spriteSizeBinding, "SpriteSize", "vec2"},
        {&sprite->spriteFacingBinding, "SpriteFacing", "vec3"},
        {&sprite->spriteAlignmentBinding, "SpriteAlignment", "vec3"},
        {&sprite->subImageIndexBinding, "SubImageIndex", "float"},
        {&sprite->dynamicMaterialBinding, "DynamicMaterialParameter", "vec4"},
        {&sprite->dynamicMaterial1Binding, "DynamicMaterialParameter1", "vec4"},
        {&sprite->dynamicMaterial2Binding, "DynamicMaterialParameter2", "vec4"},
        {&sprite->dynamicMaterial3Binding, "DynamicMaterialParameter3", "vec4"},
        {&sprite->cameraOffsetBinding, "CameraOffset", "float"},
        {&sprite->uvScaleBinding, "UVScale", "vec2"},
        {&sprite->pivotOffsetBinding, "PivotOffset", "vec2"},
        {&sprite->materialRandomBinding, "MaterialRandom", "float"},
        {&sprite->customSortingBinding, "Age", "float"},
        {&sprite->normalizedAgeBinding, "NormalizedAge", "float"},
        {&sprite->rendererVisibilityTagBinding, "VisibilityTag", "int"}};
    for (const Expected& expected : bindings) {
        CHECK(BindingIs(*expected.binding, expected.root, expected.type));
    }

    // 경계 서술: 소스 모드 Particles는 Sprite, Emitter는 없음.
    PlumeBoundsCalculator calculator;
    calculator.kind = PlumeBoundsCalculatorKind::Mesh;
    PlumeRendererBoundsInput input;
    input.context = FireContext(true);
    PlumeRendererBoundsNames boundsNames(scene.env.allocator);
    auto made = sprite->MakeBoundsCalculator(input, calculator, boundsNames);
    REQUIRE(made);
    CHECK(made.Value());
    CHECK(calculator.kind == PlumeBoundsCalculatorKind::Sprite);
    CHECK(sprite->AsSprite() == sprite);
}

// 리플렉션 enum 값이 UE 순서와 같다(저장 값이 그 번호다).
TEST(Plume_SpriteRendererEnumOrder) {
    CHECK(static_cast<uint8>(PlumeRendererMotionVectorSetting::Disable) == 3);
    CHECK(static_cast<uint8>(PlumeRendererSourceMode::Emitter) == 1);
    CHECK(static_cast<uint8>(PlumeBindingSource::ExplicitUser) == 4);
    CHECK(static_cast<uint8>(PlumeSpriteAlignment::CustomAlignment) == 2);
    CHECK(static_cast<uint8>(PlumeSpriteAlignment::Automatic) == 3);
    CHECK(static_cast<uint8>(PlumeSpriteFacing::FaceCameraDistanceBlend) == 4);
    CHECK(static_cast<uint8>(PlumeSpriteFacing::Automatic) == 5);
    CHECK(static_cast<uint8>(PlumePixelCoverageMode::EnabledA) == 5);
    CHECK(static_cast<uint8>(PlumeSortMode::CustomDescending) == 4);
    CHECK(static_cast<uint8>(PlumeSortPrecision::High) == 2);
    CHECK(static_cast<uint8>(PlumeGpuTranslucentLatency::Latent) == 2);
    CHECK(static_cast<uint8>(PlumeCutoutVertexCount::Eight) == 1);
    CHECK(static_cast<uint8>(PlumeCutoutOpacitySource::BlueChannel) == 4);
}

// 편집 패키지 왕복은 모든 필드를, 쿠킹 왕복은 EditorOnly cutout 필드를 뺀 나머지를 지킨다.
TEST(Plume_SpriteRendererPackageRoundTrip) {
    for (const PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        Scene scene;
        REQUIRE(scene.ready);
        const bool cooked = kind == PackageKind::Cooked;
        const ObjectHandle holder =
            scene.NewHolder(cooked ? CookedPackageId : EditorPackageId, kind);
        REQUIRE(!holder.IsNull());
        PlumeSpriteRendererProperties* sprite = scene.Sprite(scene.NewSprite(holder));
        REQUIRE(sprite != nullptr);
        sprite->enabled = false;
        sprite->sortOrderHint = ChangedSortOrder;
        sprite->motionVectorSetting = PlumeRendererMotionVectorSetting::Precise;
        REQUIRE(PlumeSetBindingName(sprite->enabledBinding, "User.ShowSparks",
                                    PlumeRendererSourceMode::Particles, FireEmitter));
        sprite->sourceMode = PlumeRendererSourceMode::Emitter;
        sprite->alignment = PlumeSpriteAlignment::VelocityAligned;
        sprite->facing = PlumeSpriteFacing::CustomFacingVector;
        sprite->macroUvRadius = ChangedMacroUv;
        sprite->pivotInUvSpace = Vec2d(0.25, 0.75);
        sprite->sortMode = PlumeSortMode::ViewDistance;
        sprite->subImageSize = Vec2d(4.0, 2.0);
        sprite->rendererVisibility = ChangedVisibility;
        sprite->materialUserParamBinding.name = scene.Of("User.Material");
        REQUIRE(PlumeSetBindingName(sprite->colorBinding, "Particles.Tint",
                                    PlumeRendererSourceMode::Emitter, FireEmitter));
        PlumeMaterialScalarParameter scalar;
        scalar.materialParameterName = scene.Of("Glow");
        scalar.value = ChangedScalar;
        REQUIRE(sprite->materialParameters.scalarParameters.TryPushBack(scalar));
        PlumeMaterialStaticBoolParameter flag;
        flag.materialParameterName = scene.Of("UseSoft");
        flag.staticVariableName = scene.Of("Emitter.Soft");
        flag.staticValue = true;
        REQUIRE(sprite->materialParameters.staticBoolParameters.TryPushBack(flag));
        PlumeMaterialAttributeBinding attribute(scene.env.allocator);
        attribute.materialParameterName = scene.Of("Heat");
        REQUIRE(attribute.variableName.TryAssign("Particles.Heat"));
        REQUIRE(attribute.variableType.TryAssign("float"));
        REQUIRE(sprite->materialParameters.attributeBindings.TryPushBack(Move(attribute)));
        REQUIRE(sprite->cutoutVertices.TryPushBack(Vec2(0.25f, 0.5f)));
#if ROCKS_WITH_EDITOR_DATA
        sprite->includeInHitProxy = false;
        sprite->useMaterialCutoutTexture = true;
        sprite->boundingMode = PlumeCutoutVertexCount::Four;
        sprite->opacitySourceMode = PlumeCutoutOpacitySource::RedChannel;
        sprite->alphaThreshold = ChangedThreshold;
#endif

        const PlumeSpriteRendererProperties* copy = scene.RoundTrip(kind);
        REQUIRE(copy != nullptr);
        CHECK(!copy->enabled && copy->sortOrderHint == ChangedSortOrder);
        CHECK(copy->motionVectorSetting == PlumeRendererMotionVectorSetting::Precise);
        CHECK(BindingIs(copy->enabledBinding, "User.ShowSparks", "bool",
                        PlumeBindingSource::ExplicitUser));
        CHECK(copy->sourceMode == PlumeRendererSourceMode::Emitter);
        CHECK(copy->alignment == PlumeSpriteAlignment::VelocityAligned);
        CHECK(copy->facing == PlumeSpriteFacing::CustomFacingVector);
        CHECK(copy->macroUvRadius == ChangedMacroUv);
        CHECK(copy->pivotInUvSpace == Vec2d(0.25, 0.75));
        CHECK(copy->sortMode == PlumeSortMode::ViewDistance);
        CHECK(copy->subImageSize == Vec2d(4.0, 2.0));
        CHECK(copy->rendererVisibility == ChangedVisibility);
        CHECK(copy->materialUserParamBinding.name == scene.Of("User.Material"));
        CHECK(
            BindingIs(copy->colorBinding, "Tint", "color", PlumeBindingSource::ExplicitParticles));
        REQUIRE(copy->materialParameters.scalarParameters.Size() == 1);
        CHECK(copy->materialParameters.scalarParameters[0].materialParameterName ==
              scene.Of("Glow"));
        CHECK(copy->materialParameters.scalarParameters[0].value == ChangedScalar);
        REQUIRE(copy->materialParameters.staticBoolParameters.Size() == 1);
        const PlumeMaterialStaticBoolParameter& copiedFlag =
            copy->materialParameters.staticBoolParameters[0];
        CHECK(copiedFlag.staticVariableName == scene.Of("Emitter.Soft"));
        CHECK(copiedFlag.staticValue.HasValue() && copiedFlag.staticValue.Value());
        REQUIRE(copy->materialParameters.attributeBindings.Size() == 1);
        CHECK(copy->materialParameters.attributeBindings[0].variableName.View() ==
              "Particles.Heat");
        REQUIRE(copy->cutoutVertices.Size() == 1);
        CHECK(copy->cutoutVertices[0] == Vec2(0.25f, 0.5f));
#if ROCKS_WITH_EDITOR_DATA
        // 쿠킹 패키지에는 EditorOnly 필드가 없다(읽으면 기본값).
        CHECK(copy->includeInHitProxy == cooked);
        CHECK(copy->useMaterialCutoutTexture == !cooked);
        CHECK(copy->boundingMode ==
              (cooked ? PlumeCutoutVertexCount::Eight : PlumeCutoutVertexCount::Four));
        CHECK(copy->opacitySourceMode ==
              (cooked ? PlumeCutoutOpacitySource::Alpha : PlumeCutoutOpacitySource::RedChannel));
        CHECK(copy->alphaThreshold == (cooked ? 0.1f : ChangedThreshold));
#endif
    }
}

// PlumeSetBindingName 갈래(UE SetValue 순서) — 이름공간·이미터 이름 대소문자는 가리지 않는다.
TEST(Plume_BindingSetName) {
    using Mode = PlumeRendererSourceMode;
    using Source = PlumeBindingSource;
    // 소스 모드와 같은 이름공간(StackContext 포함)은 떼고 암시다.
    CHECK(BindingIs(SetName("Particles.Color", Mode::Particles), "Color", "vec3"));
    CHECK(BindingIs(SetName("StackContext.Color", Mode::Particles), "Color", "vec3"));
    CHECK(BindingIs(SetName("particles.Color", Mode::Particles), "Color", "vec3"));
    CHECK(BindingIs(SetName("Emitter.Color", Mode::Emitter), "Color", "vec3"));
    CHECK(BindingIs(SetName("StackContext.Color", Mode::Emitter), "Color", "vec3"));
    // 이미터 고유 이름은 Emitter 모드에서 암시, Particles 모드에서 ExplicitEmitter다.
    CHECK(BindingIs(SetName("Fire.Color", Mode::Emitter), "Color", "vec3"));
    CHECK(BindingIs(SetName("FIRE.Color", Mode::Particles), "Color", "vec3",
                    Source::ExplicitEmitter));
    // 다른 모드의 이름공간은 Explicit이다.
    CHECK(BindingIs(SetName("Particles.Color", Mode::Emitter), "Color", "vec3",
                    Source::ExplicitParticles));
    CHECK(BindingIs(SetName("Emitter.Color", Mode::Particles), "Color", "vec3",
                    Source::ExplicitEmitter));
    // System·User는 이름 그대로 Explicit이다.
    CHECK(BindingIs(SetName("System.Tint", Mode::Particles), "System.Tint", "vec3",
                    Source::ExplicitSystem));
    CHECK(
        BindingIs(SetName("user.Tint", Mode::Emitter), "user.Tint", "vec3", Source::ExplicitUser));
    // 이름공간이 없으면 이름만 바꾸고 source는 그대로다.
    CHECK(BindingIs(SetName("Color", Mode::Particles, Source::ExplicitUser), "Color", "vec3",
                    Source::ExplicitUser));
    CHECK(BindingIs(SetName("Module.Color", Mode::Emitter), "Module.Color", "vec3"));
}

// PlumeResolveBinding: 빈 이름은 묶이지 않고, 옛 이미터 이름 접두를 떼고, source·모드로 이름공간을
// 붙인다.
TEST(Plume_BindingResolve) {
    using Mode = PlumeRendererSourceMode;
    using Source = PlumeBindingSource;
    bool particle = false;
    bool bound = true;
    PlumeAttributeBinding empty(TestAllocator(), "", "float");
    CHECK(Resolve(empty, Mode::Particles, &particle, &bound).IsEmpty());
    CHECK(!bound);

    PlumeAttributeBinding color(TestAllocator(), "Color", "color");
    CHECK(Resolve(color, Mode::Particles, &particle, &bound).View() == "Particles.Color");
    CHECK(particle && bound);
    CHECK(Resolve(color, Mode::Emitter, &particle).View() == "Fire.Color");
    CHECK(!particle);

    PlumeAttributeBinding old(TestAllocator(), "fire.Color", "color");
    CHECK(Resolve(old, Mode::Particles).View() == "Particles.Color");
    CHECK(Resolve(old, Mode::Emitter).View() == "Fire.Color");

    PlumeAttributeBinding explicitParticles(TestAllocator(), "Color", "color");
    explicitParticles.source = Source::ExplicitParticles;
    CHECK(Resolve(explicitParticles, Mode::Emitter, &particle).View() == "Particles.Color");
    CHECK(particle);

    PlumeAttributeBinding explicitEmitter(TestAllocator(), "Color", "color");
    explicitEmitter.source = Source::ExplicitEmitter;
    CHECK(Resolve(explicitEmitter, Mode::Particles, &particle).View() == "Fire.Color");
    CHECK(!particle);

    PlumeAttributeBinding system(TestAllocator(), "System.Tint", "color");
    system.source = Source::ExplicitSystem;
    CHECK(Resolve(system, Mode::Particles, &particle).View() == "System.Tint");
    CHECK(!particle);

    PlumeAttributeBinding user(TestAllocator(), "User.Tint", "color");
    user.source = Source::ExplicitUser;
    CHECK(Resolve(user, Mode::Emitter, &particle).View() == "User.Tint");
    CHECK(!particle);
}

// 이전 이름: 입자·이미터는 이름공간 뒤(root 맨 앞), System·User는 첫 마디 뒤, 이미 Previous면
// 그대로, Explicit 소스는 지킨다.
TEST(Plume_BindingPreviousName) {
    using Mode = PlumeRendererSourceMode;
    using Source = PlumeBindingSource;
    PlumeAttributeBinding out(TestAllocator());
    CHECK(Previous("Position", Source::ImplicitFromSource, Mode::Particles, out).View() ==
          "Particles.Previous.Position");
    CHECK(BindingIs(out, "Previous.Position", "vec3"));
    CHECK(Previous("Module.Foo", Source::ImplicitFromSource, Mode::Particles, out).View() ==
          "Particles.Previous.Module.Foo");
    CHECK(Previous("Fire.Position", Source::ImplicitFromSource, Mode::Particles, out).View() ==
          "Particles.Previous.Position");
    CHECK(Previous("Position", Source::ExplicitParticles, Mode::Emitter, out).View() ==
          "Particles.Previous.Position");
    CHECK(out.source == Source::ExplicitParticles);
    CHECK(Previous("Position", Source::ImplicitFromSource, Mode::Emitter, out).View() ==
          "Fire.Previous.Position");
    CHECK(Previous("Position", Source::ExplicitEmitter, Mode::Particles, out).View() ==
          "Fire.Previous.Position");
    CHECK(out.source == Source::ExplicitEmitter);
    CHECK(Previous("System.Foo", Source::ExplicitSystem, Mode::Particles, out).View() ==
          "System.Previous.Foo");
    CHECK(out.source == Source::ExplicitSystem);
    CHECK(Previous("User.Bar.Baz", Source::ExplicitUser, Mode::Particles, out).View() ==
          "User.Previous.Bar.Baz");
    CHECK(out.source == Source::ExplicitUser);
    // 이미 Previous 마디가 있으면 넣지 않는다(대소문자 무시).
    CHECK(Previous("Previous.Position", Source::ImplicitFromSource, Mode::Particles, out).View() ==
          "Particles.Previous.Position");
    CHECK(Previous("previous.Position", Source::ExplicitParticles, Mode::Emitter, out).View() ==
          "Particles.previous.Position");
    // 묶이지 않은 원 binding은 이전 binding도 묶이지 않는다.
    bool bound = true;
    PlumeAttributeBinding empty(TestAllocator(), "", "vec3");
    REQUIRE(PlumeMakePreviousBinding(empty, Mode::Particles, FireEmitter, out));
    (void)Resolve(out, Mode::Particles, nullptr, &bound);
    CHECK(!bound && out.type.View() == "vec3");
}

// 묶은 이름 모으기(컴파일 요청 씨앗)와 정밀 motion vector 판정이다.
TEST(Plume_SpriteRendererCollectNames) {
    Scene scene;
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.NewHolder(EditorPackageId, PackageKind::Editor);
    PlumeSpriteRendererProperties* sprite = scene.Sprite(scene.NewSprite(holder));
    REQUIRE(sprite != nullptr);
    Array<String> names(scene.env.allocator);
    REQUIRE(sprite->CollectBoundAttributes(FireContext(false), names));
    CHECK(names.Size() == 19);
    CHECK(names[0].View() == "Particles.Position");
    CHECK(names[18].View() == "Particles.VisibilityTag");

    // 정밀이면 이전 이름 여덟이 뒤에 붙는다(Position·Velocity·SpriteRotation·SpriteSize·
    // SpriteFacing·SpriteAlignment·CameraOffset·PivotOffset).
    names.Clear();
    REQUIRE(sprite->CollectBoundAttributes(FireContext(true), names));
    REQUIRE(names.Size() == 27);
    CHECK(names[19].View() == "Particles.Previous.Position");
    CHECK(names[26].View() == "Particles.Previous.PivotOffset");
    Array<String> previous(scene.env.allocator);
    REQUIRE(sprite->CollectPreviousAttributes(FireContext(true), previous));
    REQUIRE(previous.Size() == 8);
    CHECK(previous[2].View() == "Particles.Previous.SpriteRotation");
    previous.Clear();
    REQUIRE(sprite->CollectPreviousAttributes(FireContext(false), previous));
    CHECK(previous.IsEmpty());

    // 판정 넷: Precise·Approximate·AutoDetect × 기본값.
    sprite->motionVectorSetting = PlumeRendererMotionVectorSetting::Precise;
    CHECK(sprite->NeedsPreciseMotionVectors(FireContext(false)));
    sprite->motionVectorSetting = PlumeRendererMotionVectorSetting::Approximate;
    CHECK(!sprite->NeedsPreciseMotionVectors(FireContext(true)));
    sprite->motionVectorSetting = PlumeRendererMotionVectorSetting::AutoDetect;
    CHECK(sprite->NeedsPreciseMotionVectors(FireContext(true)));
    CHECK(!sprite->NeedsPreciseMotionVectors(FireContext(false)));

    // 머티리얼 attribute binding(Emitter. 별칭은 이미터 이름)과 enabledBinding도 모은다. 빈 이름은
    // 건너뛴다.
    PlumeMaterialAttributeBinding heat(scene.env.allocator);
    REQUIRE(heat.variableName.TryAssign("Emitter.Heat"));
    REQUIRE(sprite->materialParameters.attributeBindings.TryPushBack(Move(heat)));
    REQUIRE(sprite->materialParameters.attributeBindings.TryEmplaceBack(scene.env.allocator));
    REQUIRE(PlumeSetBindingName(sprite->enabledBinding, "Particles.Show",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    names.Clear();
    REQUIRE(sprite->CollectBoundAttributes(FireContext(false), names));
    REQUIRE(names.Size() == 21);
    CHECK(names[0].View() == "Particles.Show");
    CHECK(names[20].View() == "Fire.Heat");

    // Emitter 소스 모드는 암시 binding이 이미터 이름이 되고 경계 서술이 없다.
    sprite->sourceMode = PlumeRendererSourceMode::Emitter;
    names.Clear();
    REQUIRE(sprite->CollectBoundAttributes(FireContext(false), names));
    CHECK(names[1].View() == "Fire.Position");
    PlumeBoundsCalculator calculator;
    PlumeRendererBoundsInput input;
    input.context = FireContext(false);
    PlumeRendererBoundsNames boundsNames(scene.env.allocator);
    auto made = sprite->MakeBoundsCalculator(input, calculator, boundsNames);
    REQUIRE(made);
    CHECK(!made.Value());
}

// layout: 열 번호·half 종류, 없는 열, 허용 타입 경고, 보이기 tag는 int만, 이전 슬롯, mask, 입자가
// 아닌 binding.
TEST(Plume_SpriteLayoutColumns) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    Scene scene;
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.NewHolder(EditorPackageId, PackageKind::Editor);
    PlumeSpriteRendererProperties* sprite = scene.Sprite(scene.NewSprite(holder));
    REQUIRE(sprite != nullptr);
    PlumeDataSetLayout particles;
    REQUIRE(particles.AddVariable("Particles.Age", PlumeTypes::Float));
    REQUIRE(particles.AddVariable("Particles.Position", PlumeTypes::Position));
    REQUIRE(particles.AddVariable("Particles.Color", PlumeTypes::HalfVec4));
    REQUIRE(particles.AddVariable("Particles.SpriteSize", PlumeTypes::Vec3));
    REQUIRE(particles.AddVariable("Particles.DynamicMaterialParameter2", PlumeTypes::Vec4));
    REQUIRE(particles.AddVariable("Particles.VisibilityTag", PlumeTypes::Float));
    REQUIRE(particles.AddVariable("Particles.Previous.Position", PlumeTypes::Position));
    REQUIRE(particles.AddVariable("Particles.Group", PlumeTypes::Int));
    REQUIRE(PlumeSetBindingName(sprite->spriteRotationBinding, "User.Spin",
                                PlumeRendererSourceMode::Particles, FireEmitter));

    PlumeSpriteLayout layout(scene.env.allocator);
    REQUIRE(layout.Build(*sprite, particles, FireContext(false), "Hand.Fire"));
    const PlumeRendererColumn& position = layout.Column(PlumeSpriteLayoutSlot::Position);
    CHECK(position.Found() && !position.half && position.column == 1);
    const PlumeRendererColumn& color = layout.Column(PlumeSpriteLayoutSlot::Color);
    CHECK(color.Found() && color.half && color.column == 0);
    CHECK(layout.Column(PlumeSpriteLayoutSlot::CustomSorting).column == 0);
    CHECK(!layout.Column(PlumeSpriteLayoutSlot::Velocity).Found());
    CHECK(layout.Column(PlumeSpriteLayoutSlot::Velocity).column == PlumeNoColumn);
    // SpriteSize는 vec3라 받지 않고 경고 한 번, 보이기 tag는 float이라 받지 않고 경고 한 번이다.
    CHECK(!layout.Column(PlumeSpriteLayoutSlot::Size).Found());
    CHECK(logs.Count(TypeWarning) == 1);
    CHECK(layout.VisibilityTagColumn() == PlumeNoColumn);
    CHECK(logs.Count(TagWarning) == 1);
    CHECK(layout.MaterialParamValidMask() == DynamicParam2Mask);
    // 정밀이 아니면 이전 슬롯은 비어 있다.
    CHECK(!layout.PreciseMotionVectors());
    CHECK(!layout.Column(PlumeSpriteLayoutSlot::PrevPosition).Found());
    // System·User binding은 열이 아니라 이름이다.
    REQUIRE(layout.ParameterBindings().Size() == 1);
    CHECK(layout.ParameterBindings()[0].slot ==
          static_cast<uint32>(PlumeSpriteLayoutSlot::Rotation));
    CHECK(layout.ParameterBindings()[0].name.View() == "User.Spin");

    // 정밀이면 이전 슬롯이 차고, int 보이기 tag와 다른 dynamic parameter도 찾는다(다시 부르면 앞
    // 결과를 지운다).
    REQUIRE(PlumeSetBindingName(sprite->rendererVisibilityTagBinding, "Particles.Group",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(PlumeSetBindingName(sprite->dynamicMaterialBinding, "Particles.Age",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(layout.Build(*sprite, particles, FireContext(true), "Hand.Fire"));
    CHECK(layout.PreciseMotionVectors());
    const PlumeRendererColumn& previous = layout.Column(PlumeSpriteLayoutSlot::PrevPosition);
    CHECK(previous.Found() && previous.column == 1 + 3 + 3 + 4 + 1);
    CHECK(!layout.Column(PlumeSpriteLayoutSlot::PrevVelocity).Found());
    CHECK(layout.VisibilityTagColumn() == 0);
    // Age는 float라 MaterialParam0이 받지 않는다(경고 둘째) — mask는 그대로 param 2다.
    CHECK(layout.MaterialParamValidMask() == DynamicParam2Mask);
    CHECK(logs.Count(TypeWarning) == 3);

    REQUIRE(particles.AddVariable("Particles.DynamicMaterialParameter", PlumeTypes::HalfVec4));
    REQUIRE(PlumeSetBindingName(sprite->dynamicMaterialBinding,
                                "Particles.DynamicMaterialParameter",
                                PlumeRendererSourceMode::Particles, FireEmitter));
    REQUIRE(layout.Build(*sprite, particles, FireContext(true), "Hand.Fire"));
    CHECK(layout.MaterialParamValidMask() == (DynamicParam0Mask | DynamicParam2Mask));
    CHECK(layout.Column(PlumeSpriteLayoutSlot::MaterialParam0).half);
}

} // namespace plume_sprite_renderer_tests_file
