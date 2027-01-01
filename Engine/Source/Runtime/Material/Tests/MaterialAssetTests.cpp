#include <Platform/PlatformMath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageFormat.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialAggregate.generated.h>
#include <Material/MaterialAggregate.h>
#include <Material/MaterialAggregateAttribute.generated.h>
#include <Material/MaterialAssetHooks.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialDisplacementResolution.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialFunctionLibraryTags.h>
#include <Material/MaterialGraphReferences.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialLightBakeResolve.h>
#include <Material/MaterialModule.h>
#include <Material/MaterialPhysicalMask.h>
#include <Material/MaterialPhysicalMaterial.h>
#include <Material/MaterialPostProcessResolution.h>
#include <Material/MaterialWorldOffsetResolution.h>
#include <Material/MaterialPrerequisiteCheck.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/MaterialScalarParameterNames.h>
#include <Material/MaterialSurfaceSidesResolution.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/SpecularProfile.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/MaterialUnknownNodes.h>
#include <Material/SubsurfaceProfile.h>
#include <Material/ToonProfile.generated.h>
#include <Material/ToonProfile.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/MaterialTraitsDesc.generated.h>
#include <MaterialSchema/Nodes/Color/ColorRampProperties.generated.h>
#include <MaterialSchema/Nodes/Color/ColorRampProperties.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.h>
#include <MaterialSchema/Nodes/Functions/FunctionInputProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionInputProperties.h>
#include <MaterialSchema/Nodes/Functions/FunctionOutputProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionOutputProperties.h>
#include <MaterialSchema/Nodes/Functions/MaterialSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/MaterialSampleProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/VectorParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectProperties.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleParameterProperties.generated.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleParameterProperties.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.h>
#include <MaterialSchema/ToonProfileDefaults.h>
#include <ObjectSerialization/StructRecord.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 머티리얼 에셋 클래스 시험이다(Docs/Design/MaterialSystem 4.2·4.6·4.6.1·19.9–19.11절, 단계 MS3b):
// 클래스 등록과 상속, 기본값이 UE와 같음, 필드 저장·로드·재저장 왕복(그래프·traits·사용 대상·
// override·Optional·레이어 스택·함수·함수 인스턴스·컬렉션), 텍스처·컬렉션 참조의 Hard 의존, 레이어
// 스택·함수 인스턴스의 EditorOnly 의존(쿠킹 패키지엔 항목 없음)과 Build hook의 패키지 판정, TODO
// 필드 검사의 필드별 양성·음성.
using namespace rocks;
namespace material_asset_tests_file {

namespace {

using material::MaterialPrerequisite;

template <class T>
TypeId TypeOf() noexcept {
    return GeneratedType<T>::Id();
}

bool IsA(TypeRegistry& types, TypeId actual, TypeId expected) noexcept {
    auto result = types.IsA(actual, expected);
    return result && result.Value();
}

// 패키지 하나와 그 대표 에셋을 만든다.
template <class T>
ObjectHandle MakeAsset(asset_test::AssetEnv& env, uint64 id, RootRef<Package>& package,
                       PackageKind kind = PackageKind::Editor) noexcept {
    ObjectRegistry& source = *env.source;
    auto made = NewPackage(source, source.OwnerAccess(), asset_test::FixedId(id), kind);
    if (!made) {
        return ObjectHandle{};
    }

    package = Move(made.Value());
    return asset_test::Make<T>(source, TypeOf<T>(), package.Handle(), "");
}

// 등록되지 않은 노드의 저장 Warning을 센다.
class UnknownNodeLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        warnings += event.level == LogLevel::Warning &&
                            event.category == StringView("Material.Dependencies")
                        ? 1u
                        : 0u;
        namesType = namesType || event.message.Contains("'Test.ArrayReferences'");
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 warnings = 0;
    // 메시지에 노드 종류 이름이 있었는가다.
    bool namesType = false;
};

// 한 번에 로드하는 파일의 최대 수다.
constexpr usize MaxLoadedFiles = 3;

// 저장한 파일들을 다른 Registry에 한 번에 로드한다.
struct Loaded {
    RootRef<Object> roots[MaxLoadedFiles];
    ObjectHandle packages[MaxLoadedFiles];
    ObjectHandle assets[MaxLoadedFiles];
};

bool LoadFiles(asset_test::AssetEnv& env, Span<const Array<uint8>> saved, Loaded& out) noexcept {
    if (saved.Size() > MaxLoadedFiles) {
        return false;
    }

    Array<uint8> files[MaxLoadedFiles] = {Array<uint8>(env.allocator), Array<uint8>(env.allocator),
                                          Array<uint8>(env.allocator)};
    for (usize index = 0; index < saved.Size(); ++index) {
        files[index] = asset_test::Copy(env.allocator, saved[index].View());
    }

    if (!asset_test::LoadAll(env, *env.target, Span<Array<uint8>>(files, saved.Size()),
                             PackageKind::Editor, nullptr,
                             Span<RootRef<Object>>(out.roots, saved.Size()),
                             Span<ObjectHandle>(out.packages, saved.Size()))) {
        return false;
    }

    for (usize index = 0; index < saved.Size(); ++index) {
        auto asset =
            env.target->FindObject(env.target->OwnerAccess(), out.packages[index], StringView());
        if (!asset) {
            return false;
        }

        out.assets[index] = asset.Value();
    }

    return true;
}

// 로드한 패키지를 다시 써서 처음 byte와 같은가.
bool ResaveSame(asset_test::AssetEnv& env, const Array<uint8>& first,
                ObjectHandle package) noexcept {
    auto contents =
        ReadPackage(env.allocator, first.View(), asset_test::LoadOptions(PackageKind::Editor).read);
    if (!contents) {
        return false;
    }

    const Array<uint8> resaved =
        asset_test::ResaveAsRead(env.allocator, *env.target, package, contents.Value());
    return asset_test::SameBytes(first.View(), resaved.View());
}

bool HasDependency(asset_test::AssetEnv& env, const Array<uint8>& file, AssetId asset,
                   PackageDependencyKind kind) noexcept {
    auto contents =
        ReadPackage(env.allocator, file.View(), asset_test::LoadOptions(PackageKind::Editor).read);
    if (!contents) {
        return false;
    }

    for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
        if (entry.asset == asset && entry.kind == kind) {
            return true;
        }
    }

    return false;
}

// 쿠킹 패키지가 asset으로 가는 의존 항목을 (종류와 상관없이) 하나라도 가졌는가. 읽기 실패는 참으로
// 돌려 시험이 통과하지 않게 한다.
bool CookedMentions(asset_test::AssetEnv& env, const Array<uint8>& file, AssetId asset) noexcept {
    auto contents =
        ReadPackage(env.allocator, file.View(), asset_test::LoadOptions(PackageKind::Cooked).read);
    if (!contents) {
        return true;
    }

    for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
        if (entry.asset == asset) {
            return true;
        }
    }

    return false;
}

bool CookedHasHard(asset_test::AssetEnv& env, const Array<uint8>& file, AssetId asset) noexcept {
    auto contents =
        ReadPackage(env.allocator, file.View(), asset_test::LoadOptions(PackageKind::Cooked).read);
    if (!contents) {
        return false;
    }

    for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
        if (entry.asset == asset && entry.kind == PackageDependencyKind::Hard) {
            return true;
        }
    }

    return false;
}

material::ParameterKey Key(Allocator& allocator, uint64 parameter) noexcept {
    material::ParameterKey key(allocator);
    key.ownerAssetId = asset_test::FixedId(0x700);
    key.parameterId = Guid{parameter, 1};
    return key;
}

// 선행 TODO 필드 검사: 결과가 정확히 (선행, 필드) 하나인가.
bool ExactlyOne(const Array<MaterialPrerequisiteUse>& uses, MaterialPrerequisite prerequisite,
                StringView field) noexcept {
    return uses.Size() == 1 && uses[0].prerequisite == prerequisite && uses[0].field == field;
}

} // namespace

// 등록: 클래스가 등록되고 상속 관계가 4.2·4.6.1절과 같다(함수와 함수 인스턴스는
// MaterialFunctionBase).
TEST(Material_RegistersAllAssetClasses) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    CHECK(IsA(env.types, TypeOf<MaterialInstance>(), TypeOf<MaterialBase>()));
    CHECK(IsA(env.types, TypeOf<Material>(), TypeOf<MaterialBase>()));
    CHECK(IsA(env.types, TypeOf<MaterialFunction>(), TypeOf<MaterialFunctionBase>()));
    CHECK(IsA(env.types, TypeOf<MaterialFunctionInstance>(), TypeOf<MaterialFunctionBase>()));
    CHECK(IsA(env.types, TypeOf<MaterialFunctionBase>(), GeneratedType<Asset>::Id()));
    CHECK(IsA(env.types, TypeOf<ParameterCollection>(), GeneratedType<Asset>::Id()));
    CHECK(IsA(env.types, TypeOf<MaterialAggregate>(), GeneratedType<Asset>::Id()));
    CHECK(!IsA(env.types, TypeOf<MaterialFunction>(), TypeOf<MaterialBase>()));
    CHECK(!IsA(env.types, TypeOf<ParameterCollection>(), TypeOf<MaterialBase>()));

    // 추상 기반은 만들 수 없다.
    RootRef<Package> package;
    CHECK(MakeAsset<MaterialFunctionBase>(env, 0x620, package).IsNull());
}

// 엔진 기본 머티리얼의 사본은 보통 머티리얼이다(UE duplicatetransient). 표시가 남으면 사본을 UI
// 같은 다른 도메인으로 바꾸어도 쿠킹되지 않는다.
TEST(Material_CopiesAreNotTheEngineDefault) {
    const TypeSchema& traits = GeneratedType<material::MaterialTraitsDesc>::Schema();
    bool found = false;
    for (const FieldSchema& field : traits.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "engineDefaultMaterial") {
            found = HasFlag(field.flags, FieldFlags::DuplicateTransient);
        }
    }

    CHECK(found);
}

// traits 기본값이 UE UMaterial 생성자(RE/Private/Materials/Material.cpp:1137–)·헤더 초기값과 같다.
// UE에서 생성자가 정하지 않는 값은 0·false다.
TEST(Material_DefaultTraitsMatchUnreal) {
    const material::MaterialTraitsDesc traits;
    CHECK(traits.domain == MaterialDomain::Surface);
    CHECK(traits.blendMode == BlendMode::Opaque);
    CHECK(traits.opacityMaskClipValue == 0.3333f);
    CHECK(!traits.twoSided && !traits.thinSurface && !traits.useMaterialAttributes);
    CHECK(traits.tangentSpaceNormal);
    CHECK(!traits.allowNegativeEmissive && !traits.fullyRough &&
          !traits.normalCurvatureToRoughness);
    CHECK(traits.roughnessTracking);
    CHECK(!traits.engineDefaultMaterial && !traits.maskedAssumedOpaque &&
          !traits.ditherOpacityMask);
    CHECK(!traits.ditheredLodTransition && !traits.castDynamicShadowAsMasked);
    CHECK(traits.castRayTracedShadows);
    CHECK(traits.customizedUvCount == 0);
    CHECK(traits.pixelDepthOffsetMode == material::PixelDepthOffsetMode::AlongCameraVector);
    CHECK(traits.maxWorldPositionOffset == 0.0f && !traits.alwaysEvaluateWorldPositionOffset);
    CHECK(!traits.hasPixelAnimation && !traits.outputTranslucentVelocity &&
          !traits.translucencyVelocityFromDepth);
    CHECK(traits.decalResponse == material::DecalResponse::ColorNormalRoughness);
    CHECK(!traits.responsiveAntialiasing && !traits.screenSpaceReflections &&
          !traits.contactShadows);
    CHECK(!traits.disableDepthTest && !traits.writeOnlyAlpha && !traits.sphericalParticleNormals);
    CHECK(!traits.emissiveForAreaLighting);
    CHECK(traits.lightmapDirectionality);
    CHECK(traits.refractionMethod == material::RefractionMethod::None);
    CHECK(traits.refractionCoverageMode == material::RefractionCoverageMode::CoverageAccountedFor);
    CHECK(traits.refractionDepthBias == 0.0f);
    CHECK(!traits.lightFunctionAtlasCompatible && !traits.alphaToCoverage &&
          !traits.translucentCustomDepthWrites);
    CHECK(traits.frontLayerTranslucency);
    CHECK(!traits.surfaceCacheSharing && !traits.wireframe);
    CHECK(traits.shadingRate == material::MaterialShadingRate::Rate1x1);
    CHECK(traits.allowVariableRateShading);
    CHECK(traits.translucencyVertexFog);
    CHECK(!traits.applyCloudFogging && !traits.isSky && !traits.fogPerPixel);
    CHECK(!traits.relaxVirtualTextureRestrictions);

    const material::MaterialDisplacementTraits& displacement = traits.displacement;
    CHECK(!displacement.enableTessellation && !displacement.enableFade);
    CHECK(displacement.magnitude == 4.0f && displacement.center == 0.5f);
    CHECK(displacement.fadeStartSizePixels == 4.0f && displacement.fadeEndSizePixels == 1.0f);

    const material::MaterialTranslucencyTraits& translucency = traits.translucency;
    CHECK(translucency.pass == material::TranslucencyPass::AfterDepthOfField);
    CHECK(translucency.lightingMode ==
          material::TranslucencyLightingMode::VolumetricNonDirectional);
    CHECK(!translucency.mobileSeparateTranslucency);
    CHECK(translucency.directionalLightingIntensity == 1.0f);
    CHECK(translucency.shadowDensityScale == 0.5f);
    CHECK(translucency.selfShadowDensityScale == 2.0f);
    CHECK(translucency.selfShadowSecondDensityScale == 10.0f);
    CHECK(translucency.selfShadowSecondOpacity == 0.0f);
    CHECK(translucency.backscatteringExponent == 30.0f);
    CHECK(translucency.multipleScatteringExtinction == LinearColor(1.0f, 0.833f, 0.588f, 1.0f));
    CHECK(translucency.shadowStartOffset == 100.0f);
    CHECK(!translucency.localLightShadow);
    CHECK(translucency.localLightShadowQuality == 0.0f &&
          translucency.directionalLightShadowQuality == 0.0f);

    const material::MaterialForwardTraits& forward = traits.forward;
    CHECK(!forward.preintegratedSimpleIbl && !forward.highQualityReflections &&
          !forward.blendSkyLightCubemaps && !forward.planarReflections);

    const material::MaterialPostProcessTraits& post = traits.postProcess;
    CHECK(post.location == material::BlendableLocation::SceneColorAfterTonemapping);
    CHECK(post.priority == 0 && post.blendable && !post.outputAlpha);
    CHECK(post.userSceneTexture.IsNone() && post.resolutionRelativeToInput.IsNone());
    CHECK(post.userTextureDivisorX == 0 && post.userTextureDivisorY == 0);
    CHECK(!post.disablePreExposureScale && !post.stencilTest);
    CHECK(post.stencilCompare == material::StencilCompare::Less && post.stencilRef == 0);
}

// 나머지 값 타입 기본값이 UE와 같다(조명 굽기 FLightmassMaterialInterfaceSettings, 레이어 줄).
TEST(Material_DefaultValueTypesMatchUnreal) {
    const MaterialLightBakeSettings bake;
    CHECK(!bake.castShadowAsMasked);
    CHECK(bake.emissiveBoost == 1.0f && bake.diffuseBoost == 1.0f &&
          bake.exportResolutionScale == 1.0f);

    SystemAllocator allocator;
    const MaterialLayerEntry entry(allocator);
    CHECK(entry.visible && !entry.restrictToLayerRelatives && !entry.restrictToBlendRelatives);
    CHECK(entry.linkState == MaterialLayerLinkState::NotFromParent);
    CHECK(entry.layer.Handle().IsNull() && entry.blend.Handle().IsNull());

    const MaterialLightBakeOverrides overrides{};
    CHECK(!overrides.castShadowAsMasked.HasValue() && !overrides.emissiveBoost.HasValue());
}

// 사용 대상 도우미: 중복 없이 선언 순서로 더하고 None은 거부한다.
TEST(Material_VertexInputUsageHelpers) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    NamePool& names = *env.source->Names();
    const Name staticMesh = names.TryIntern(material::StaticMeshVertexInputName).Value();
    const Name skinned = names.TryIntern("SkinnedMesh").Value();
    material::VertexInputUsage usage(env.allocator);
    CHECK(material::AddVertexInput(usage, skinned));
    CHECK(material::AddVertexInput(usage, staticMesh));
    CHECK(material::AddVertexInput(usage, skinned));
    REQUIRE(usage.vertexInputs.Size() == 2);
    CHECK(usage.vertexInputs[0] == skinned && usage.vertexInputs[1] == staticMesh);
    CHECK(material::ContainsVertexInput(usage, staticMesh));
    CHECK(!material::ContainsVertexInput(usage, Name()));
    CHECK(material::AddVertexInput(usage, Name()).Error() == ErrorCode::InvalidArgument);
}

// Material 필드 왕복: 그래프(EditorOnly)·traits·사용 대상·물리 재질 테이블이 저장·로드 뒤에도 같고,
// 다시 쓴 byte가 처음과 같다(그래프 저장/재열기 왕복 — 15.2절 MS1a 기준의 이월분).
TEST(Material_FieldsRoundTrip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    RootRef<Package> package;
    const ObjectHandle handle = MakeAsset<Material>(env, 0x610, package);
    REQUIRE(!handle.IsNull());

    NamePool& names = *source.Names();
    const Name staticMesh = names.TryIntern(material::StaticMeshVertexInputName).Value();
    const Name outputType = names.TryIntern("Material.Output").Value();
    const Name domain = names.TryIntern("Material").Value();
    const auto editMaterial = [&](Material& material) noexcept {
        material.traits.blendMode = BlendMode::Masked;
        material.traits.opacityMaskClipValue = 0.5f;
        material.traits.twoSided = true;
        material.traits.translucency.pass = material::TranslucencyPass::AfterMotionBlur;
        material.traits.postProcess.priority = 7;
        if (!material::AddVertexInput(material.usage, staticMesh)) {
            return false;
        }

#if ROCKS_WITH_EDITOR_DATA
        material.graph.domain = domain;
        nodegraph::Graph main(source.ObjectAllocator());
        main.id = Guid{0x10, 1};
        nodegraph::GraphNode output(source.ObjectAllocator());
        output.id = Guid{0x20, 2};
        output.type = outputType;
        output.typeSchemaVersion = 1;
        if (!main.nodes.TryPushBack(Move(output))) {
            return false;
        }

        material.graph.mainGraph = main.id;
        if (!material.graph.graphs.TryPushBack(Move(main))) {
            return false;
        }

        material.preview.cameraPitch = 30;
#endif
        return true;
    };
    REQUIRE(asset_test::WithBorrow<Material>(source, handle, editMaterial));

    const Array<uint8> files[1] = {
        asset_test::Write(env.allocator, source, package.Handle(), asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty());
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    Material* copy = asset_test::Pointer<Material>(*env.target, loaded.assets[0]);
    REQUIRE(copy != nullptr);
    CHECK(copy->traits.blendMode == BlendMode::Masked);
    CHECK(copy->traits.opacityMaskClipValue == 0.5f);
    CHECK(copy->traits.twoSided);
    CHECK(copy->traits.translucency.pass == material::TranslucencyPass::AfterMotionBlur);
    CHECK(copy->traits.postProcess.priority == 7);
    REQUIRE(copy->usage.vertexInputs.Size() == 1);
    CHECK(copy->usage.vertexInputs[0] == env.target->Names()->TryIntern("StaticMesh").Value());
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(copy->graph.graphs.Size() == 1);
    REQUIRE(copy->graph.graphs[0].nodes.Size() == 1);
    CHECK(copy->graph.graphs[0].nodes[0].id == (Guid{0x20, 2}));
    CHECK(copy->preview.cameraPitch == 30);
#endif
    CHECK(ResaveSame(env, files[0], loaded.packages[0]));
}

// MaterialInstance 필드 왕복: 파라미터 override(키 포함)·static enum·글꼴 page·기본 속성 override
// (Optional enum·float·int, 사용 대상 added/removed)·조명 굽기 override·Optional null 덮기가 남고,
// 재저장 byte가 같다.
TEST(Material_InstanceOverridesRoundTrip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    RootRef<Package> package;
    const ObjectHandle handle = MakeAsset<MaterialInstance>(env, 0x611, package);
    REQUIRE(!handle.IsNull());
    const Name skinned = source.Names()->TryIntern("SkinnedMesh").Value();
    const Name staticMesh = source.Names()->TryIntern("StaticMesh").Value();

    const auto editInstance = [&](MaterialInstance& instance) noexcept {
        Allocator& allocator = source.ObjectAllocator();
        material::ScalarParameterOverride roughness(allocator);
        roughness.key = Key(allocator, 0x30);
        roughness.key.scope.kind = material::ParameterScopeKind::FunctionCall;
        if (!roughness.key.scope.callPath.TryPushBack(Guid{0x40, 4})) {
            return false;
        }

        roughness.value = 0.25f;
        material::StaticEnumOverride preset(allocator);
        preset.key = Key(allocator, 0x32);
        preset.value = 3;
        auto fontIndex = source.AddElement(source.OwnerAccess(), handle, instance.fontOverrides);
        if (!fontIndex) {
            return false;
        }

        FontParameterOverride& font = instance.fontOverrides[fontIndex.Value()];
        font.key = Key(allocator, 0x33);
        font.page = 2;
        instance.traitOverrides.blendMode = BlendMode::Translucent;
        instance.traitOverrides.shadingModel = material::ShadingModelPreset::PreintegratedSkin;
        instance.traitOverrides.blendableLocation =
            material::BlendableLocation::ReplacingTonemapper;
        instance.traitOverrides.maxWorldPositionOffset = 12.5f;
        instance.traitOverrides.blendablePriority = -3;
        instance.lightBakeOverrides.diffuseBoost = 2.0f;
        // 엔진 기본 물리 재질로 덮기(마커 참 + null 참조 — UE bOverridePhysMaterial).
        instance.overridePhysicalMaterial = true;
#if ROCKS_WITH_EDITOR_DATA
        // 레이어 스택의 참조 아닌 칸(함수 참조 왕복은 다른 시험이 본다).
        instance.overridesLayerStack = true;
        auto layerIndex = source.AddElement(source.OwnerAccess(), handle, instance.layers);
        if (!layerIndex) {
            return false;
        }

        MaterialLayerEntry& entry = instance.layers[layerIndex.Value()];
        entry.layerId = Guid{0x61, 6};
        entry.visible = false;
        entry.restrictToLayerRelatives = true;
        entry.restrictToBlendRelatives = true;
        entry.linkState = MaterialLayerLinkState::UnlinkedFromParent;
        if (!entry.displayName.TryAssign("Moss") ||
            !instance.deletedParentLayerIds.TryPushBack(Guid{0x62, 6})) {
            return false;
        }
#endif
        return instance.scalarOverrides.TryPushBack(Move(roughness)) &&
               instance.staticEnumOverrides.TryPushBack(Move(preset)) &&
               instance.traitOverrides.addedVertexInputs.TryPushBack(skinned) &&
               instance.traitOverrides.removedVertexInputs.TryPushBack(staticMesh);
    };
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(source, handle, editInstance));

    const Array<uint8> files[1] = {
        asset_test::Write(env.allocator, source, package.Handle(), asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty());
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    MaterialInstance* copy = asset_test::Pointer<MaterialInstance>(*env.target, loaded.assets[0]);
    REQUIRE(copy != nullptr);
    REQUIRE(copy->scalarOverrides.Size() == 1);
    const material::ScalarParameterOverride& roughness = copy->scalarOverrides[0];
    CHECK(roughness.key.ownerAssetId == asset_test::FixedId(0x700));
    CHECK(roughness.key.parameterId == (Guid{0x30, 1}));
    CHECK(roughness.key.scope.kind == material::ParameterScopeKind::FunctionCall);
    REQUIRE(roughness.key.scope.callPath.Size() == 1);
    CHECK(roughness.key.scope.callPath[0] == (Guid{0x40, 4}));
    CHECK(roughness.value == 0.25f);
    REQUIRE(copy->staticEnumOverrides.Size() == 1);
    CHECK(copy->staticEnumOverrides[0].value == 3);
    REQUIRE(copy->fontOverrides.Size() == 1);
    CHECK(copy->fontOverrides[0].key.parameterId == (Guid{0x33, 1}));
    CHECK(copy->fontOverrides[0].page == 2);
    const material::MaterialTraitOverrides& traits = copy->traitOverrides;
    CHECK(traits.blendMode.HasValue() && traits.blendMode.Value() == BlendMode::Translucent);
    CHECK(traits.shadingModel.HasValue() &&
          traits.shadingModel.Value() == material::ShadingModelPreset::PreintegratedSkin);
    CHECK(traits.blendableLocation.HasValue() &&
          traits.blendableLocation.Value() == material::BlendableLocation::ReplacingTonemapper);
    CHECK(traits.maxWorldPositionOffset.HasValue() &&
          traits.maxWorldPositionOffset.Value() == 12.5f);
    CHECK(traits.blendablePriority.HasValue() && traits.blendablePriority.Value() == -3);
    CHECK(!traits.opacityMaskClipValue.HasValue() && !traits.twoSided.HasValue());
    REQUIRE(traits.addedVertexInputs.Size() == 1 && traits.removedVertexInputs.Size() == 1);
    CHECK(copy->lightBakeOverrides.diffuseBoost.HasValue() &&
          copy->lightBakeOverrides.diffuseBoost.Value() == 2.0f);
    CHECK(!copy->lightBakeOverrides.emissiveBoost.HasValue());
    CHECK(copy->overridePhysicalMaterial && copy->physicalMaterial.Handle().IsNull());
    CHECK(copy->physicalMaterialMask.Handle().IsNull());
#if ROCKS_WITH_EDITOR_DATA
    CHECK(copy->overridesLayerStack);
    REQUIRE(copy->layers.Size() == 1);
    const MaterialLayerEntry& layer = copy->layers[0];
    CHECK(layer.layerId == (Guid{0x61, 6}));
    CHECK(!layer.visible && layer.restrictToLayerRelatives && layer.restrictToBlendRelatives);
    CHECK(layer.linkState == MaterialLayerLinkState::UnlinkedFromParent);
    CHECK(layer.displayName.View() == StringView("Moss"));
    CHECK(layer.layer.Handle().IsNull() && layer.blend.Handle().IsNull());
    REQUIRE(copy->deletedParentLayerIds.Size() == 1);
    CHECK(copy->deletedParentLayerIds[0] == (Guid{0x62, 6}));
#endif
    CHECK(ResaveSame(env, files[0], loaded.packages[0]));
}

// 텍스처 override는 다른 패키지 텍스처의 Hard 의존이다. 두 패키지를 함께 로드하면 참조가 이어진다.
TEST(Material_InstanceTextureOverrideIsHardDependency) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> texturePackage;
    const ObjectHandle texture = MakeAsset<Texture2D>(env, 0x630, texturePackage);
    RootRef<Package> instancePackage;
    const ObjectHandle instance = MakeAsset<MaterialInstance>(env, 0x631, instancePackage);
    REQUIRE(!texture.IsNull() && !instance.IsNull());

    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, instance, [&](MaterialInstance& value) noexcept {
            auto index = source.AddElement(access, instance, value.textureOverrides);
            if (!index) {
                return false;
            }

            TextureParameterOverride& element = value.textureOverrides[index.Value()];
            element.key.parameterId = Guid{0x50, 5};
            return source
                .SetElementReference(access, instance, value.textureOverrides, index.Value(),
                                     element.value, texture)
                .IsOk();
        }));

    const Array<uint8> files[2] = {asset_test::Write(env.allocator, source, texturePackage.Handle(),
                                                     asset_test::EditorOptions()),
                                   asset_test::Write(env.allocator, source,
                                                     instancePackage.Handle(),
                                                     asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty());
    CHECK(HasDependency(env, files[1], asset_test::FixedId(0x630), PackageDependencyKind::Hard));

    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    MaterialInstance* copy = asset_test::Pointer<MaterialInstance>(*env.target, loaded.assets[1]);
    REQUIRE(copy != nullptr);
    REQUIRE(copy->textureOverrides.Size() == 1);
    CHECK(copy->textureOverrides[0].key.parameterId == (Guid{0x50, 5}));
    CHECK(copy->textureOverrides[0].value.Handle() == loaded.assets[0]);
    CHECK(ResaveSame(env, files[1], loaded.packages[1]));
}

// 레이어 스택과 함수 인스턴스 부모는 EditorOnly 의존(쿠킹 Hard 간선 없음)이고, Build 의존은 hook이
// 선언한다(4.6.1절).
TEST(Material_FunctionReferencesAreEditorOnlyAndBuild) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> functionPackage;
    const ObjectHandle function = MakeAsset<MaterialFunction>(env, 0x640, functionPackage);
    RootRef<Package> parentPackage;
    const ObjectHandle parent = MakeAsset<Material>(env, 0x641, parentPackage);
    RootRef<Package> instancePackage;
    const ObjectHandle instance = MakeAsset<MaterialInstance>(env, 0x642, instancePackage);
    RootRef<Package> functionInstancePackage;
    const ObjectHandle functionInstance =
        MakeAsset<MaterialFunctionInstance>(env, 0x643, functionInstancePackage);
    REQUIRE(!function.IsNull() && !parent.IsNull() && !instance.IsNull() &&
            !functionInstance.IsNull());

    const auto linkLayer = [&](MaterialInstance& value) noexcept {
        if (!source.SetReference(access, instance, value.parent, parent)) {
            return false;
        }

#if ROCKS_WITH_EDITOR_DATA
        value.overridesLayerStack = true;
        auto index = source.AddElement(access, instance, value.layers);
        if (!index) {
            return false;
        }

        MaterialLayerEntry& entry = value.layers[index.Value()];
        entry.layerId = Guid{0x60, 6};
        entry.linkState = MaterialLayerLinkState::LinkedToParent;
        return source
            .SetElementReference(access, instance, value.layers, index.Value(), entry.layer,
                                 function)
            .IsOk();
#else
        return true;
#endif
    };
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(source, instance, linkLayer));
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
        source, functionInstance, [&](MaterialFunctionInstance& value) noexcept {
            return static_cast<bool>(
                source.SetReference(access, functionInstance, value.parent, function));
        }));
#endif

    const Array<uint8> instanceFile = asset_test::Write(
        env.allocator, source, instancePackage.Handle(), asset_test::EditorOptions());
    REQUIRE(!instanceFile.IsEmpty());
    CHECK(
        HasDependency(env, instanceFile, asset_test::FixedId(0x641), PackageDependencyKind::Hard));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(HasDependency(env, instanceFile, asset_test::FixedId(0x640),
                        PackageDependencyKind::EditorOnly));
    CHECK(
        !HasDependency(env, instanceFile, asset_test::FixedId(0x640), PackageDependencyKind::Hard));
#endif

    AssetTypeHookTable table(env.allocator, env.types);
    Array<AssetTypeHookRegistration> registrations(env.allocator);
    REQUIRE(RegisterMaterialAssetHooks(table, registrations));
    CHECK(RegisterMaterialAssetHooks(table, registrations).Error() == ErrorCode::AlreadyExists);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(registrations.Size() == 5);
#else
    CHECK(registrations.Size() == 3);
#endif

    AssetDependencySink instanceSink(env.allocator);
    REQUIRE(table.CollectBuildDependencies(source, access, instance, TypeOf<MaterialInstance>(),
                                           asset_test::FixedId(0x642), instanceSink));
    bool parentDeclared = false;
    bool functionDeclared = false;
    for (const PackageDependencyEntry& entry : instanceSink.Dependencies()) {
        CHECK(entry.kind == PackageDependencyKind::Build);
        parentDeclared = parentDeclared || entry.asset == asset_test::FixedId(0x641);
        functionDeclared = functionDeclared || entry.asset == asset_test::FixedId(0x640);
    }

    CHECK(parentDeclared);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(functionDeclared);
    AssetDependencySink functionSink(env.allocator);
    REQUIRE(table.CollectBuildDependencies(source, access, functionInstance,
                                           TypeOf<MaterialFunctionInstance>(),
                                           asset_test::FixedId(0x643), functionSink));
    REQUIRE(functionSink.Dependencies().Size() == 1);
    CHECK(functionSink.Dependencies()[0].asset == asset_test::FixedId(0x640));

    // 덮어쓴 텍스처, sparse volume texture, 가상 텍스처, 글꼴도 낸다(부르는 머티리얼의 쿠킹이
    // 읽는다).
    RootRef<Package> overridePackages[4];
    const ObjectHandle texture = MakeAsset<Texture2D>(env, 0x644, overridePackages[0]);
    const ObjectHandle volume =
        MakeAsset<StaticSparseVolumeTexture>(env, 0x645, overridePackages[1]);
    const ObjectHandle ground = MakeAsset<RuntimeVirtualTexture>(env, 0x646, overridePackages[2]);
    const ObjectHandle caption = MakeAsset<Font>(env, 0x647, overridePackages[3]);
    REQUIRE(!texture.IsNull() && !volume.IsNull() && !ground.IsNull() && !caption.IsNull());
    REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
        source, functionInstance, [&](MaterialFunctionInstance& value) noexcept {
            auto textureAt = source.AddElement(access, functionInstance, value.textureOverrides);
            auto volumeAt =
                source.AddElement(access, functionInstance, value.sparseVolumeTextureOverrides);
            auto groundAt =
                source.AddElement(access, functionInstance, value.virtualTextureOverrides);
            auto fontAt = source.AddElement(access, functionInstance, value.fontOverrides);
            return textureAt && volumeAt && groundAt && fontAt &&
                   source
                       .SetElementReference(access, functionInstance, value.fontOverrides,
                                            fontAt.Value(),
                                            value.fontOverrides[fontAt.Value()].font, caption)
                       .IsOk() &&
                   source
                       .SetElementReference(
                           access, functionInstance, value.textureOverrides, textureAt.Value(),
                           value.textureOverrides[textureAt.Value()].value, texture)
                       .IsOk() &&
                   source
                       .SetElementReference(
                           access, functionInstance, value.sparseVolumeTextureOverrides,
                           volumeAt.Value(),
                           value.sparseVolumeTextureOverrides[volumeAt.Value()].value, volume)
                       .IsOk() &&
                   source
                       .SetElementReference(access, functionInstance, value.virtualTextureOverrides,
                                            groundAt.Value(),
                                            value.virtualTextureOverrides[groundAt.Value()].value,
                                            ground)
                       .IsOk();
        }));
    AssetDependencySink overrideSink(env.allocator);
    REQUIRE(table.CollectBuildDependencies(source, access, functionInstance,
                                           TypeOf<MaterialFunctionInstance>(),
                                           asset_test::FixedId(0x643), overrideSink));
    CHECK(overrideSink.Dependencies().Size() == 5);
    for (const uint64 expected :
         {uint64(0x640), uint64(0x644), uint64(0x645), uint64(0x646), uint64(0x647)}) {
        bool declared = false;
        for (const PackageDependencyEntry& entry : overrideSink.Dependencies()) {
            declared = declared || (entry.asset == asset_test::FixedId(expected) &&
                                    entry.kind == PackageDependencyKind::Build);
        }

        CHECK(declared);
    }
#else
    (void)functionDeclared;
#endif
    registrations.Clear();
}

#if ROCKS_WITH_EDITOR_DATA
// 그래프 노드 하나를 붙인다(속성은 리플렉션 Record).
template <class Properties>
bool AddGraphNode(asset_test::AssetEnv& env, nodegraph::GraphDocument& document, Guid id,
                  StringView type, const Properties& properties) noexcept {
    ObjectRegistry& source = *env.source;
    auto lease = env.types.AcquireValueType(GeneratedType<Properties>::Id(), TypeKind::Struct);
    if (!lease) {
        return false;
    }

    auto saved =
        SaveStructRecord(env.allocator, source, source.OwnerAccess(), lease.Value(), &properties);
    auto name = source.Names()->TryIntern(type);
    if (!saved || !name) {
        return false;
    }

    if (document.graphs.IsEmpty()) {
        nodegraph::Graph main(source.ObjectAllocator());
        main.id = Guid{0x10, 1};
        document.mainGraph = main.id;
        if (!document.graphs.TryPushBack(Move(main))) {
            return false;
        }
    }

    nodegraph::GraphNode node(source.ObjectAllocator());
    node.id = id;
    node.type = name.Value();
    node.typeSchemaVersion = 1;
    return node.properties.bytes.TryAppend(saved.Value().View()).IsOk() &&
           document.graphs[0].nodes.TryPushBack(Move(node)).IsOk();
}

// 그래프 안 FunctionCall·MaterialSample·레이어 노드 참조는 Build 의존이다(6.12절 MS2e2·MS2e3 —
// 자기·null 참조는 뺀다).
TEST(Material_GraphReferencesAreBuildDependencies) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> materialPackage;
    const ObjectHandle material = MakeAsset<Material>(env, 0x6a0, materialPackage);
    RootRef<Package> functionPackage;
    const ObjectHandle function = MakeAsset<MaterialFunction>(env, 0x6a1, functionPackage);
    REQUIRE(!material.IsNull() && !function.IsNull());

    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        material::FunctionCallProperties call(source.ObjectAllocator());
        call.materialFunction.assetId = asset_test::FixedId(0x6a1);
        material::MaterialSampleProperties sample;
        sample.materialReference.assetId = asset_test::FixedId(0x6a2);
        material::MaterialSampleProperties self;
        self.materialReference.assetId = asset_test::FixedId(0x6a0);
        material::FunctionCallProperties empty(source.ObjectAllocator());
        material::AttributeLayersProperties layers(source.ObjectAllocator());
        material::LayerStackLayer layer(source.ObjectAllocator());
        layer.layerId = Guid{0x40, 1};
        layer.layer.assetId = asset_test::FixedId(0x6a4);
        layer.blend.assetId = asset_test::FixedId(0x6a5);
        // 머티리얼은 SVT를 Hard 필드로 가지므로 Build 의존이 아니다.
        material::SparseVolumeTextureObjectProperties volume;
        volume.sparseVolumeTexture.assetId = asset_test::FixedId(0x6a9);
        // 가상 텍스처도 Hard 필드다.
        material::RuntimeVirtualTextureSampleProperties ground;
        ground.virtualTexture.assetId = asset_test::FixedId(0x6aa);
        value.graph.domain = source.Names()->TryIntern("Material").Value();
        return layers.defaultLayers.layers.TryPushBack(Move(layer)).IsOk() &&
               AddGraphNode(env, value.graph, Guid{0x20, 1}, "Material.FunctionCall", call) &&
               AddGraphNode(env, value.graph, Guid{0x20, 2}, "Material.MaterialSample", sample) &&
               AddGraphNode(env, value.graph, Guid{0x20, 3}, "Material.MaterialSample", self) &&
               AddGraphNode(env, value.graph, Guid{0x20, 4}, "Material.FunctionCall", empty) &&
               AddGraphNode(env, value.graph, Guid{0x20, 5}, "Material.AttributeLayers", layers) &&
               AddGraphNode(env, value.graph, Guid{0x20, 6}, "Material.SparseVolumeTextureObject",
                            volume) &&
               AddGraphNode(env, value.graph, Guid{0x20, 7}, "Material.RuntimeVirtualTextureSample",
                            ground);
    }));
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        source, function, [&](MaterialFunction& value) noexcept {
            material::FunctionCallProperties call(source.ObjectAllocator());
            call.materialFunction.assetId = asset_test::FixedId(0x6a3);
            material::ColorRampProperties ramp;
            ramp.colorCurve.assetId = asset_test::FixedId(0x6a6);
            material::CurveAtlasRowParameterProperties row;
            row.curve.assetId = asset_test::FixedId(0x6a8);
            row.atlas.assetId = asset_test::FixedId(0x6a7);
            material::SparseVolumeTextureObjectProperties volume;
            volume.sparseVolumeTexture.assetId = asset_test::FixedId(0x6a9);
            material::RuntimeVirtualTextureSampleParameterProperties ground;
            ground.virtualTexture.assetId = asset_test::FixedId(0x6aa);
            value.graph.domain = source.Names()->TryIntern("MaterialFunction").Value();
            return AddGraphNode(env, value.graph, Guid{0x30, 1}, "Material.FunctionCall", call) &&
                   AddGraphNode(env, value.graph, Guid{0x30, 2}, "Material.ColorRamp", ramp) &&
                   AddGraphNode(env, value.graph, Guid{0x30, 3}, "Material.CurveAtlasRowParameter",
                                row) &&
                   AddGraphNode(env, value.graph, Guid{0x30, 4},
                                "Material.SparseVolumeTextureObject", volume) &&
                   AddGraphNode(env, value.graph, Guid{0x30, 5},
                                "Material.RuntimeVirtualTextureSampleParameter", ground);
        }));

    // SVT 참조는 역할 8로(6.14절 1항), 가상 텍스처는 역할 13으로 수집된다(VirtualTexture 7.5절).
    {
        SystemAllocator scratch;
        Array<MaterialGraphReference> references(scratch);
        auto nodes = material::MaterialNodeLibrary::Get().Current();
        REQUIRE(nodes);
        REQUIRE(asset_test::WithBorrow<MaterialFunction>(
            source, function, [&](MaterialFunction& value) noexcept {
                return CollectMaterialGraphReferences(*nodes.Value(), *source.Names(), value.graph,
                                                      references)
                    .IsOk();
            }));
        usize volumes = 0;
        usize grounds = 0;
        for (const MaterialGraphReference& reference : references) {
            if (reference.role == material::MaterialAssetReferenceRole::SparseVolumeTexture) {
                ++volumes;
                CHECK(reference.asset == asset_test::FixedId(0x6a9));
            } else if (reference.role == material::MaterialAssetReferenceRole::VirtualTexture) {
                ++grounds;
                CHECK(reference.asset == asset_test::FixedId(0x6aa));
            }
        }

        CHECK(volumes == 1 && grounds == 1);
    }

    AssetTypeHookTable table(env.allocator, env.types);
    Array<AssetTypeHookRegistration> registrations(env.allocator);
    REQUIRE(RegisterMaterialAssetHooks(table, registrations));
    AssetDependencySink materialSink(env.allocator);
    REQUIRE(table.CollectBuildDependencies(source, access, material, TypeOf<Material>(),
                                           asset_test::FixedId(0x6a0), materialSink));
    REQUIRE(materialSink.Dependencies().Size() == 4);
    CHECK(materialSink.Dependencies()[0].asset == asset_test::FixedId(0x6a1));
    CHECK(materialSink.Dependencies()[1].asset == asset_test::FixedId(0x6a2));
    CHECK(materialSink.Dependencies()[2].asset == asset_test::FixedId(0x6a4));
    CHECK(materialSink.Dependencies()[3].asset == asset_test::FixedId(0x6a5));
    for (const PackageDependencyEntry& entry : materialSink.Dependencies()) {
        CHECK(entry.kind == PackageDependencyKind::Build);
    }

    AssetDependencySink functionSink(env.allocator);
    REQUIRE(table.CollectBuildDependencies(source, access, function, TypeOf<MaterialFunction>(),
                                           asset_test::FixedId(0x6a1), functionSink));
    REQUIRE(functionSink.Dependencies().Size() == 5);
    CHECK(functionSink.Dependencies()[0].asset == asset_test::FixedId(0x6a3));
    // ColorRamp 색 커브도 번역이 읽는 Build 의존이다(6.13절 MS2f4).
    CHECK(functionSink.Dependencies()[1].asset == asset_test::FixedId(0x6a6));
    // CurveAtlasRowParameter는 atlas(행 목록)만이다 — 커브 값은 atlas가 굽는다(6.10절 MS2c5).
    CHECK(functionSink.Dependencies()[2].asset == asset_test::FixedId(0x6a7));
    // 함수에는 Hard 필드가 없으므로 SVT와 런타임 가상 텍스처도 적는다(12.8절 개정 184).
    CHECK(functionSink.Dependencies()[3].asset == asset_test::FixedId(0x6a9));
    CHECK(functionSink.Dependencies()[4].asset == asset_test::FixedId(0x6aa));
    registrations.Clear();
}

// 등록한 노드가 struct 배열의 원소로 선언한 참조다(지형 14.6.1절): 원소마다 하나씩 배열 순서로
// 모으고 null 원소는 건너뛴다. 역할 규칙(Build 의존)은 최상위 필드와 같다. 등록을 빼면 모르는
// 노드라 모으지 않고, 저장이 에셋마다 Warning 하나로 알린다.
TEST(Material_ArrayElementReferencesAreCollected) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> package;
    const ObjectHandle material = MakeAsset<Material>(env, 0x6c0, package);
    REQUIRE(!material.IsNull());
    constexpr StringView NodeType = "Test.ArrayReferences";
    constexpr StringView LayerField = "layers[].layer";
    constexpr StringView BlendField = "layers[].blend";
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        material::LayerStackDefaults properties(source.ObjectAllocator());
        for (uint64 index = 0; index < 3; ++index) {
            material::LayerStackLayer layer(source.ObjectAllocator());
            // 가운데 원소는 layer가 null이다.
            if (index != 1) {
                layer.layer.assetId = asset_test::FixedId(0x6c1 + index);
            }

            layer.blend.assetId = asset_test::FixedId(0x6c8 + index);
            if (!properties.layers.TryPushBack(Move(layer))) {
                return false;
            }
        }

        value.graph.domain = source.Names()->TryIntern("Material").Value();
        return AddGraphNode(env, value.graph, Guid{0x21, 1}, NodeType, properties);
    }));

    const material::MaterialAssetReferenceField fields[] = {
        {LayerField, material::MaterialAssetReferenceRole::Function,
         &GeneratedType<material::LayerStackLayer>::Schema},
        {BlendField, material::MaterialAssetReferenceRole::Texture,
         &GeneratedType<material::LayerStackLayer>::Schema}};
    const material::MaterialNodeDefinition nodes[] = {
        material::MaterialNode(NodeType)
            .Properties(&GeneratedType<material::LayerStackDefaults>::Schema)
            .AssetReferences(fields)
            .Menu("Array References", "Test", "", "A test node.")};
    const Span<const material::MaterialNodeDefinition> lists[] = {nodes};
    AssetTypeHookTable table(env.allocator, env.types);
    Array<AssetTypeHookRegistration> registrations(env.allocator);
    REQUIRE(RegisterMaterialAssetHooks(table, registrations));
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    UnknownNodeLogSink logSink;
    LogSystem logs(env.allocator, logConfig);
    REQUIRE(logs.AddSink(logSink));
    REQUIRE(logs.Start());
    LogInstallScope installed(logs);
    const auto collect = [&](AssetDependencySink& sink) noexcept {
        return table
            .CollectBuildDependencies(source, access, material, TypeOf<Material>(),
                                      asset_test::FixedId(0x6c0), sink)
            .IsOk();
    };
    {
        auto registered = material::MaterialNodeLibrary::Get().Register(
            material::MaterialNodeGroup{"ArrayReferences", lists, {}, nullptr, {}});
        REQUIRE(registered);
        auto snapshot = material::MaterialNodeLibrary::Get().Current();
        REQUIRE(snapshot);
        SystemAllocator scratch;
        Array<MaterialGraphReference> references(scratch);
        REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            return CollectMaterialGraphReferences(*snapshot.Value(), *source.Names(), value.graph,
                                                  references)
                .IsOk();
        }));
        const uint64 expected[] = {0x6c1, 0x6c3, 0x6c8, 0x6c9, 0x6ca};
        constexpr usize LayerReferences = 2;
        REQUIRE(references.Size() == sizeof(expected) / sizeof(expected[0]));
        for (usize index = 0; index < references.Size(); ++index) {
            const MaterialGraphReference& reference = references[index];
            CHECK(reference.asset == asset_test::FixedId(expected[index]));
            CHECK(reference.field == (index < LayerReferences ? LayerField : BlendField));
            CHECK(reference.node == Guid(0x21, 1));
            CHECK(!reference.parameterDefault);
        }

        // 함수 역할만 Build 의존이다(텍스처는 Hard다).
        AssetDependencySink sink(env.allocator);
        REQUIRE(collect(sink));
        REQUIRE(sink.Dependencies().Size() == LayerReferences);
        for (usize index = 0; index < LayerReferences; ++index) {
            CHECK(sink.Dependencies()[index].asset == asset_test::FixedId(expected[index]));
            CHECK(sink.Dependencies()[index].kind == PackageDependencyKind::Build);
        }
    }

    logs.Pump();
    CHECK(logSink.warnings == 0);

    // 노드를 하나 더 두어도 Warning은 하나다. 재경유 노드는 세지 않는다.
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        const material::LayerStackDefaults properties(source.ObjectAllocator());
        return AddGraphNode(env, value.graph, Guid{0x21, 2}, NodeType, properties) &&
               AddGraphNode(env, value.graph, Guid{0x21, 3}, "Graph.Reroute", properties);
    }));
    AssetDependencySink unknown(env.allocator);
    REQUIRE(collect(unknown));
    CHECK(unknown.Dependencies().IsEmpty());
    logs.Pump();
    CHECK(logSink.warnings == 1);
    CHECK(logSink.namesType);

    auto remaining = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(remaining);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        auto found = FindUnknownMaterialNodes(*remaining.Value(), *source.Names(), value.graph);
        return found && found.Value().count == 2 && found.Value().node == Guid(0x21, 1) &&
               found.Value().type == source.Names()->TryIntern(NodeType).Value();
    }));
    registrations.Clear();
}

// 라이브러리에 드러낸 General 함수만 색인 태그를 남긴다(MaterialEditor 9.2절 MEN2b): 분류마다
// 하나, 이름, 설명(긴 값은 글자 경계에서 자름), 입력의 핀 타입, 출력 표시.
TEST(Material_FunctionLibraryTags) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    RootRef<Package> package;
    const ObjectHandle function = MakeAsset<MaterialFunction>(env, 0x6b0, package);
    REQUIRE(!function.IsNull());
    AssetTypeHookTable table(env.allocator, env.types);
    Array<AssetTypeHookRegistration> registrations(env.allocator);
    REQUIRE(RegisterMaterialAssetHooks(table, registrations));

    const auto edit = [&](auto&& change) noexcept {
        return asset_test::WithBorrow<MaterialFunction>(source, function,
                                                        [&](MaterialFunction& value) noexcept {
                                                            change(value);
                                                            return true;
                                                        });
    };
    // 태그를 모아 look에 넘긴다.
    const auto collect = [&](auto&& look) noexcept {
        AssetTagSink sink(env.allocator);
        CHECK(table.CollectTags(source, source.OwnerAccess(), function, TypeOf<MaterialFunction>(),
                                asset_test::FixedId(0x6b0), sink));
        look(sink.Tags());
    };
    const auto count = [](Span<const PackageTag> tags, StringView key, StringView value) noexcept {
        usize found = 0;
        for (const PackageTag& tag : tags) {
            found += tag.key.View() == key && tag.value.View() == value ? 1 : 0;
        }

        return found;
    };

    // 세 byte 글자로 상한을 넘긴다(상한은 3의 배수가 아니다).
    constexpr StringView Letter = "\xEA\xB0\x80";
    constexpr usize Letters = PackageMaxStringBytes / 3 + 1;
    REQUIRE(edit([&](MaterialFunction& value) noexcept {
        material::FunctionInputProperties scalar(source.ObjectAllocator());
        scalar.inputType = material::FunctionInputType::Scalar;
        material::FunctionInputProperties texture(source.ObjectAllocator());
        texture.inputType = material::FunctionInputType::Texture2D;
        material::FunctionOutputProperties output(source.ObjectAllocator());
        value.graph.domain = source.Names()->TryIntern("MaterialFunction").Value();
        CHECK(AddGraphNode(env, value.graph, Guid{0x31, 1}, "Material.FunctionInput", scalar));
        CHECK(AddGraphNode(env, value.graph, Guid{0x31, 2}, "Material.FunctionInput", scalar));
        CHECK(AddGraphNode(env, value.graph, Guid{0x31, 3}, "Material.FunctionInput", texture));
        CHECK(AddGraphNode(env, value.graph, Guid{0x31, 4}, "Material.FunctionOutput", output));
        for (const StringView category : {"Blends", "", "Math|Color"}) {
            String text(source.ObjectAllocator());
            CHECK(text.TryAssign(category) && value.libraryCategories.TryPushBack(Move(text)));
        }

        CHECK(value.userExposedCaption.TryAssign("Soft Blend"));
        for (usize index = 0; index < Letters; ++index) {
            CHECK(value.description.TryAppend(Letter));
        }
    }));
    // 드러내지 않은 함수도 노출 이름은 남긴다(호출 노드의 제목).
    const auto onlyCaption = [&](Span<const PackageTag> tags) noexcept {
        CHECK(tags.Size() == 1);
        CHECK(count(tags, MaterialFunctionCaptionTagKey, "Soft Blend") == 1);
    };
    collect(onlyCaption);

    REQUIRE(edit([](MaterialFunction& value) noexcept { value.exposeToLibrary = true; }));
    collect([&](Span<const PackageTag> tags) noexcept {
        CHECK(count(tags, MaterialFunctionLibraryTagKey, MaterialFunctionLibraryTagValue) == 1);
        CHECK(count(tags, MaterialFunctionCategoryTagKey, "Blends") == 1);
        CHECK(count(tags, MaterialFunctionCategoryTagKey, "Math|Color") == 1);
        CHECK(count(tags, MaterialFunctionCaptionTagKey, "Soft Blend") == 1);
        CHECK(count(tags, MaterialFunctionInputTagKey, "Float1") == 1);
        CHECK(count(tags, MaterialFunctionInputTagKey, "Texture2D") == 1);
        CHECK(count(tags, MaterialFunctionOutputTagKey, "Any") == 1);
        // 분류 둘, 입력 타입 둘, 나머지는 하나씩이다.
        CHECK(tags.Size() == 8);
        for (const PackageTag& tag : tags) {
            if (tag.key.View() == MaterialFunctionDescriptionTagKey) {
                CHECK(tag.value.View().ByteCount() == (Letters - 1) * Letter.ByteCount());
            }
        }
    });

    // 레이어와 혼합은 드러내지 않고 쓰임만 적는다.
    const struct {
        material::MaterialFunctionUsage usage;
        StringView value;
    } usages[] = {
        {material::MaterialFunctionUsage::Layer, MaterialFunctionLayerUsageTagValue},
        {material::MaterialFunctionUsage::LayerBlend, MaterialFunctionBlendUsageTagValue}};
    for (const auto& expected : usages) {
        REQUIRE(edit([&](MaterialFunction& value) noexcept { value.usage = expected.usage; }));
        collect([&](Span<const PackageTag> tags) noexcept {
            CHECK(tags.Size() == 2);
            CHECK(count(tags, MaterialFunctionCaptionTagKey, "Soft Blend") == 1);
            CHECK(count(tags, MaterialFunctionUsageTagKey, expected.value) == 1);
        });
    }

    registrations.Clear();
}

// 머티리얼은 스칼라 파라미터의 이름을 태그로 남긴다(MeshEditor 17.12절 MX9h1 3). 빈 이름과 다른
// 종류의 파라미터는 남기지 않고, 대소문자만 다른 이름은 하나다. 나머지 종류의 이름은 따로 모은다.
TEST(Material_TagsScalarParameterNames) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    RootRef<Package> package;
    const ObjectHandle material = MakeAsset<Material>(env, 0x6c0, package);
    REQUIRE(!material.IsNull());
    AssetTypeHookTable table(env.allocator, env.types);
    Array<AssetTypeHookRegistration> registrations(env.allocator);
    REQUIRE(RegisterMaterialAssetHooks(table, registrations));

    AssetTagSink none(env.allocator);
    REQUIRE(table.CollectTags(source, source.OwnerAccess(), material, TypeOf<Material>(),
                              asset_test::FixedId(0x6c0), none));
    CHECK(none.Tags().IsEmpty());

    const auto name = [&source](StringView text) noexcept {
        return source.Names()->TryIntern(text).Value();
    };
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        material::ScalarParameterProperties smile;
        smile.parameterName = name("Smile");
        material::ScalarParameterProperties unnamed;
        material::CurveAtlasRowParameterProperties blink;
        blink.parameterName = name("Blink");
        material::VectorParameterProperties color(source.ObjectAllocator());
        color.parameterName = name("Color");
        material::ScalarParameterProperties lower;
        lower.parameterName = name("smile");
        value.graph.domain = name("Material");
        return AddGraphNode(env, value.graph, Guid{0x20, 1}, "Material.ScalarParameter", smile) &&
               AddGraphNode(env, value.graph, Guid{0x20, 2}, "Material.ScalarParameter", unnamed) &&
               AddGraphNode(env, value.graph, Guid{0x20, 3}, "Material.CurveAtlasRowParameter",
                            blink) &&
               AddGraphNode(env, value.graph, Guid{0x20, 4}, "Material.VectorParameter", color) &&
               AddGraphNode(env, value.graph, Guid{0x20, 5}, "Material.ScalarParameter", lower);
    }));
    Array<Name> others(env.allocator);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return CollectMaterialOtherParameterNames(*source.Names(), value.graph, others).IsOk();
    }));
    CHECK(others.Size() == 1 && others[0] == name("Color"));
    AssetTagSink sink(env.allocator);
    REQUIRE(table.CollectTags(source, source.OwnerAccess(), material, TypeOf<Material>(),
                              asset_test::FixedId(0x6c0), sink));
    REQUIRE(sink.Tags().Size() == 2);
    CHECK(sink.Tags()[0].key.View() == MaterialScalarParameterTagKey &&
          sink.Tags()[0].value.View() == "Blink" && sink.Tags()[1].value.View() == "Smile");
    registrations.Clear();
}

// 사용자 aggregate(6.12절 개정 88): 칸(이름·종류·기본값·중첩 참조)이 왕복하고 재저장 byte가 같다.
// 중첩 참조는 EditorOnly 의존이고, hook은 Aggregate 종류 칸의 참조만 Build 의존으로 낸다(숨은
// 종류 칸에 남은 참조는 뺀다).
TEST(Material_AggregateRoundTripAndBuildDependencies) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> outerPackage;
    const ObjectHandle outer = MakeAsset<MaterialAggregate>(env, 0x6b0, outerPackage);
    RootRef<Package> innerPackage;
    const ObjectHandle inner = MakeAsset<MaterialAggregate>(env, 0x6b1, innerPackage);
    RootRef<Package> stalePackage;
    const ObjectHandle stale = MakeAsset<MaterialAggregate>(env, 0x6b2, stalePackage);
    REQUIRE(!outer.IsNull() && !inner.IsNull() && !stale.IsNull());

    const auto add = [&](MaterialAggregate& value, StringView name,
                         material::MaterialAggregateAttributeType type, Vec4 defaultValue,
                         ObjectHandle nested) noexcept {
        auto index = source.AddElement(access, outer, value.attributes);
        auto interned = source.Names()->TryIntern(name);
        if (!index || !interned) {
            return false;
        }

        MaterialAggregateAttribute& attribute = value.attributes[index.Value()];
        attribute.name = interned.Value();
        attribute.type = type;
        attribute.defaultValue = defaultValue;
        return nested.IsNull() ||
               source
                   .SetElementReference(access, outer, value.attributes, index.Value(),
                                        attribute.aggregate, nested)
                   .IsOk();
    };
    REQUIRE(asset_test::WithBorrow<MaterialAggregate>(
        source, outer, [&](MaterialAggregate& value) noexcept {
            return add(value, "Inner", material::MaterialAggregateAttributeType::Aggregate, Vec4(),
                       inner) &&
                   add(value, "Tint", material::MaterialAggregateAttributeType::Float3,
                       Vec4(0.1f, 0.2f, 0.3f, 0.0f), ObjectHandle{}) &&
                   add(value, "Hidden", material::MaterialAggregateAttributeType::Float1, Vec4(),
                       stale);
        }));

    // 숨은 칸이 가리키는 패키지도 함께 로드한다(참조가 풀려야 로드가 끝난다).
    const Array<uint8> files[3] = {asset_test::Write(env.allocator, source, outerPackage.Handle(),
                                                     asset_test::EditorOptions()),
                                   asset_test::Write(env.allocator, source, innerPackage.Handle(),
                                                     asset_test::EditorOptions()),
                                   asset_test::Write(env.allocator, source, stalePackage.Handle(),
                                                     asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty() && !files[2].IsEmpty());
    CHECK(HasDependency(env, files[0], asset_test::FixedId(0x6b1),
                        PackageDependencyKind::EditorOnly));
    CHECK(!HasDependency(env, files[0], asset_test::FixedId(0x6b1), PackageDependencyKind::Hard));

    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    MaterialAggregate* copy = asset_test::Pointer<MaterialAggregate>(*env.target, loaded.assets[0]);
    REQUIRE(copy != nullptr);
    REQUIRE(copy->attributes.Size() == 3);
    CHECK(copy->attributes[0].name == env.target->Names()->TryIntern("Inner").Value());
    CHECK(copy->attributes[0].type == material::MaterialAggregateAttributeType::Aggregate);
    CHECK(copy->attributes[0].aggregate.Handle() == loaded.assets[1]);
    CHECK(copy->attributes[1].type == material::MaterialAggregateAttributeType::Float3);
    CHECK(copy->attributes[1].defaultValue.y == 0.2f);
    CHECK(ResaveSame(env, files[0], loaded.packages[0]));

    AssetTypeHookTable table(env.allocator, env.types);
    Array<AssetTypeHookRegistration> registrations(env.allocator);
    REQUIRE(RegisterMaterialAssetHooks(table, registrations));
    AssetDependencySink sink(env.allocator);
    REQUIRE(table.CollectBuildDependencies(source, access, outer, TypeOf<MaterialAggregate>(),
                                           asset_test::FixedId(0x6b0), sink));
    REQUIRE(sink.Dependencies().Size() == 1);
    CHECK(sink.Dependencies()[0].asset == asset_test::FixedId(0x6b1));
    CHECK(sink.Dependencies()[0].kind == PackageDependencyKind::Build);
    registrations.Clear();
}
#endif

// 함수·컬렉션 왕복: EditorOnly 필드·쓰임·상속 칸이 남고 재저장 byte가 같다.
TEST(Material_FunctionAndCollectionRoundTrip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    RootRef<Package> functionPackage;
    const ObjectHandle function = MakeAsset<MaterialFunction>(env, 0x650, functionPackage);
    RootRef<Package> collectionPackage;
    const ObjectHandle collection = MakeAsset<ParameterCollection>(env, 0x651, collectionPackage);
    REQUIRE(!function.IsNull() && !collection.IsNull());
    const Name wetness = source.Names()->TryIntern("Wetness").Value();

    const auto editFunction = [&](MaterialFunction& value) noexcept {
        value.usage = material::MaterialFunctionUsage::LayerBlend;
#if ROCKS_WITH_EDITOR_DATA
        value.exposeToLibrary = true;
        return value.userExposedCaption.TryAssign("Blend Layers") &&
               value.description.TryAssign("Blends two layers.");
#else
        return true;
#endif
    };
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(source, function, editFunction));
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        source, collection, [&](ParameterCollection& value) noexcept {
            material::ScalarCollectionParameter scalar;
            scalar.id = Guid{0x70, 7};
            scalar.name = wetness;
            scalar.defaultValue = 0.5f;
            material::ScalarCollectionBaseOverride inherited;
            inherited.parameterId = Guid{0x71, 7};
            inherited.value = 0.75f;
            return value.scalars.TryPushBack(scalar) &&
                   value.scalarBaseOverrides.TryPushBack(inherited);
        }));

    const Array<uint8> files[2] = {
        asset_test::Write(env.allocator, source, functionPackage.Handle(),
                          asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, collectionPackage.Handle(),
                          asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty());
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    MaterialFunction* functionCopy =
        asset_test::Pointer<MaterialFunction>(*env.target, loaded.assets[0]);
    ParameterCollection* collectionCopy =
        asset_test::Pointer<ParameterCollection>(*env.target, loaded.assets[1]);
    REQUIRE(functionCopy != nullptr && collectionCopy != nullptr);
    CHECK(functionCopy->usage == material::MaterialFunctionUsage::LayerBlend);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(functionCopy->exposeToLibrary);
    CHECK(functionCopy->userExposedCaption.View() == StringView("Blend Layers"));
#endif
    REQUIRE(collectionCopy->scalars.Size() == 1);
    CHECK(collectionCopy->scalars[0].defaultValue == 0.5f);
    REQUIRE(collectionCopy->scalarBaseOverrides.Size() == 1);
    CHECK(collectionCopy->scalarBaseOverrides[0].value == 0.75f);
    CHECK(collectionCopy->base.Handle().IsNull());
    CHECK(ResaveSame(env, files[0], loaded.packages[0]));
    CHECK(ResaveSame(env, files[1], loaded.packages[1]));
}

#if ROCKS_WITH_EDITOR_DATA
// MaterialFunctionInstance 왕복: 부모와 글꼴(다른 패키지 — EditorOnly 의존)·static enum·글꼴 page·
// 컬렉션 override·scalar override가 남고, 로드하면 부모 참조가 이어지며, 재저장 byte가 같다.
TEST(Material_FunctionInstanceRoundTrip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> functionPackage;
    const ObjectHandle function = MakeAsset<MaterialFunction>(env, 0x670, functionPackage);
    RootRef<Package> instancePackage;
    const ObjectHandle instance = MakeAsset<MaterialFunctionInstance>(env, 0x671, instancePackage);
    RootRef<Package> fontPackage;
    const ObjectHandle caption = MakeAsset<Font>(env, 0x672, fontPackage);
    REQUIRE(!function.IsNull() && !instance.IsNull() && !caption.IsNull());

    REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
        source, instance, [&](MaterialFunctionInstance& value) noexcept {
            Allocator& allocator = source.ObjectAllocator();
            if (!source.SetReference(access, instance, value.parent, function)) {
                return false;
            }

            material::ScalarParameterOverride scalar(allocator);
            scalar.key = Key(allocator, 0x34);
            scalar.value = 0.125f;
            material::StaticEnumOverride preset(allocator);
            preset.key = Key(allocator, 0x35);
            preset.value = 5;
            auto fontIndex = source.AddElement(access, instance, value.fontOverrides);
            if (!fontIndex) {
                return false;
            }

            FontParameterOverride& font = value.fontOverrides[fontIndex.Value()];
            font.key = Key(allocator, 0x36);
            font.page = 4;
            if (!source.SetElementReference(access, instance, value.fontOverrides,
                                            fontIndex.Value(), font.font, caption)) {
                return false;
            }

            material::AssetParameterOverride collection(allocator);
            collection.key = Key(allocator, 0x37);
            collection.value.assetId = asset_test::FixedId(0x8F1);
            return value.scalarOverrides.TryPushBack(Move(scalar)) &&
                   value.staticEnumOverrides.TryPushBack(Move(preset)) &&
                   value.collectionOverrides.TryPushBack(Move(collection));
        }));

    const Array<uint8> files[3] = {
        asset_test::Write(env.allocator, source, functionPackage.Handle(),
                          asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, instancePackage.Handle(),
                          asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, fontPackage.Handle(),
                          asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty() && !files[2].IsEmpty());
    CHECK(HasDependency(env, files[1], asset_test::FixedId(0x672),
                        PackageDependencyKind::EditorOnly));
    CHECK(HasDependency(env, files[1], asset_test::FixedId(0x670),
                        PackageDependencyKind::EditorOnly));
    CHECK(!HasDependency(env, files[1], asset_test::FixedId(0x670), PackageDependencyKind::Hard));

    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    MaterialFunctionInstance* copy =
        asset_test::Pointer<MaterialFunctionInstance>(*env.target, loaded.assets[1]);
    REQUIRE(copy != nullptr);
    CHECK(copy->parent.Handle() == loaded.assets[0]);
    REQUIRE(copy->scalarOverrides.Size() == 1);
    CHECK(copy->scalarOverrides[0].key.parameterId == (Guid{0x34, 1}));
    CHECK(copy->scalarOverrides[0].value == 0.125f);
    REQUIRE(copy->staticEnumOverrides.Size() == 1);
    CHECK(copy->staticEnumOverrides[0].value == 5);
    REQUIRE(copy->fontOverrides.Size() == 1);
    CHECK(copy->fontOverrides[0].font.Handle() == loaded.assets[2]);
    CHECK(copy->fontOverrides[0].page == 4);
    REQUIRE(copy->collectionOverrides.Size() == 1);
    CHECK(copy->collectionOverrides[0].value.assetId == asset_test::FixedId(0x8F1));
    CHECK(ResaveSame(env, files[1], loaded.packages[1]));
}
#endif

// 파라미터 컬렉션 참조: 머티리얼의 parameterCollections와 컬렉션 base는 Hard 의존이고, 세 패키지를
// 함께 로드하면 참조가 이어진다. 상속 기본값 덮기(scalar·vector)가 남는다.
TEST(Material_ParameterCollectionReferencesAreHard) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> basePackage;
    const ObjectHandle base = MakeAsset<ParameterCollection>(env, 0x680, basePackage);
    RootRef<Package> childPackage;
    const ObjectHandle child = MakeAsset<ParameterCollection>(env, 0x681, childPackage);
    RootRef<Package> materialPackage;
    const ObjectHandle material = MakeAsset<Material>(env, 0x682, materialPackage);
    REQUIRE(!base.IsNull() && !child.IsNull() && !material.IsNull());

    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        source, base, [&](ParameterCollection& value) noexcept {
            material::VectorCollectionParameter tint;
            tint.id = Guid{0x72, 7};
            tint.defaultValue = LinearColor(1.0f, 0.0f, 0.0f, 1.0f);
            return value.vectors.TryPushBack(tint);
        }));
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        source, child, [&](ParameterCollection& value) noexcept {
            material::VectorCollectionBaseOverride inherited;
            inherited.parameterId = Guid{0x72, 7};
            inherited.value = LinearColor(0.0f, 0.5f, 1.0f, 1.0f);
            return source.SetReference(access, child, value.base, base).IsOk() &&
                   value.vectorBaseOverrides.TryPushBack(inherited);
        }));
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return source.AddReference(access, material, value.parameterCollections, child).IsOk();
    }));

    const Array<uint8> files[3] = {
        asset_test::Write(env.allocator, source, basePackage.Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, childPackage.Handle(),
                          asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, materialPackage.Handle(),
                          asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty() && !files[2].IsEmpty());
    CHECK(HasDependency(env, files[1], asset_test::FixedId(0x680), PackageDependencyKind::Hard));
    CHECK(HasDependency(env, files[2], asset_test::FixedId(0x681), PackageDependencyKind::Hard));

    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    ParameterCollection* childCopy =
        asset_test::Pointer<ParameterCollection>(*env.target, loaded.assets[1]);
    Material* materialCopy = asset_test::Pointer<Material>(*env.target, loaded.assets[2]);
    REQUIRE(childCopy != nullptr && materialCopy != nullptr);
    CHECK(childCopy->base.Handle() == loaded.assets[0]);
    REQUIRE(childCopy->vectorBaseOverrides.Size() == 1);
    CHECK(childCopy->vectorBaseOverrides[0].parameterId == (Guid{0x72, 7}));
    CHECK(childCopy->vectorBaseOverrides[0].value == LinearColor(0.0f, 0.5f, 1.0f, 1.0f));
    REQUIRE(materialCopy->parameterCollections.Size() == 1);
    CHECK(materialCopy->parameterCollections[0] == loaded.assets[1]);
    CHECK(ResaveSame(env, files[1], loaded.packages[1]));
    CHECK(ResaveSame(env, files[2], loaded.packages[2]));
}

#if ROCKS_WITH_EDITOR_DATA
// 쿠킹 패키지: 레이어 스택의 함수 참조와 함수 인스턴스의 모든 참조(부모·텍스처 override)는
// EditorOnly라 쿠킹 패키지에 의존 항목이 아예 없다. 부모 머티리얼은 쿠킹에도 Hard다(4.6.1절).
TEST(Material_CookedPackagesDropEditorOnlyReferences) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    const PackageKind cooked = PackageKind::Cooked;
    RootRef<Package> functionPackage;
    const ObjectHandle function = MakeAsset<MaterialFunction>(env, 0x690, functionPackage, cooked);
    RootRef<Package> parentPackage;
    const ObjectHandle parent = MakeAsset<Material>(env, 0x691, parentPackage, cooked);
    RootRef<Package> instancePackage;
    const ObjectHandle instance = MakeAsset<MaterialInstance>(env, 0x692, instancePackage, cooked);
    RootRef<Package> functionInstancePackage;
    const ObjectHandle functionInstance =
        MakeAsset<MaterialFunctionInstance>(env, 0x693, functionInstancePackage, cooked);
    RootRef<Package> texturePackage;
    const ObjectHandle texture = MakeAsset<Texture2D>(env, 0x694, texturePackage, cooked);
    REQUIRE(!function.IsNull() && !parent.IsNull() && !instance.IsNull() &&
            !functionInstance.IsNull() && !texture.IsNull());

    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, instance, [&](MaterialInstance& value) noexcept {
            if (!source.SetReference(access, instance, value.parent, parent)) {
                return false;
            }

            value.overridesLayerStack = true;
            auto index = source.AddElement(access, instance, value.layers);
            return index && source
                                .SetElementReference(access, instance, value.layers, index.Value(),
                                                     value.layers[index.Value()].layer, function)
                                .IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
        source, functionInstance, [&](MaterialFunctionInstance& value) noexcept {
            if (!source.SetReference(access, functionInstance, value.parent, function)) {
                return false;
            }

            auto index = source.AddElement(access, functionInstance, value.textureOverrides);
            return index && source
                                .SetElementReference(
                                    access, functionInstance, value.textureOverrides, index.Value(),
                                    value.textureOverrides[index.Value()].value, texture)
                                .IsOk();
        }));

    const Array<uint8> instanceFile = asset_test::Write(
        env.allocator, source, instancePackage.Handle(), asset_test::CookedOptions());
    const Array<uint8> functionInstanceFile = asset_test::Write(
        env.allocator, source, functionInstancePackage.Handle(), asset_test::CookedOptions());
    REQUIRE(!instanceFile.IsEmpty() && !functionInstanceFile.IsEmpty());
    CHECK(CookedHasHard(env, instanceFile, asset_test::FixedId(0x691)));
    CHECK(!CookedMentions(env, instanceFile, asset_test::FixedId(0x690)));
    CHECK(!CookedMentions(env, functionInstanceFile, asset_test::FixedId(0x690)));
    CHECK(!CookedMentions(env, functionInstanceFile, asset_test::FixedId(0x694)));
}

// Build hook의 패키지 판정(4.6.1절): 다른 패키지의 하위 객체(Outer 2단)는 그 패키지 id로, 자기
// 패키지 안 객체와 null 참조는 건너뛰고, 패키지 없는 객체는 InvalidArgument로 실패한다.
TEST(Material_BuildHookResolvesOutermostPackage) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> functionPackage;
    const ObjectHandle function = MakeAsset<MaterialFunction>(env, 0x6A0, functionPackage);
    RootRef<Package> instancePackage;
    const ObjectHandle instance = MakeAsset<MaterialInstance>(env, 0x6A1, instancePackage);
    REQUIRE(!function.IsNull() && !instance.IsNull());
    const ObjectHandle remoteInner =
        asset_test::Make<MaterialFunction>(source, TypeOf<MaterialFunction>(), function, "Inner");
    const ObjectHandle localInner =
        asset_test::Make<MaterialFunction>(source, TypeOf<MaterialFunction>(), instance, "Local");
    REQUIRE(!remoteInner.IsNull() && !localInner.IsNull());

    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, instance, [&](MaterialInstance& value) noexcept {
            value.overridesLayerStack = true;
            const ObjectHandle targets[] = {remoteInner, localInner};
            for (const ObjectHandle target : targets) {
                auto index = source.AddElement(access, instance, value.layers);
                if (!index ||
                    !source
                         .SetElementReference(access, instance, value.layers, index.Value(),
                                              value.layers[index.Value()].layer, target)
                         .IsOk()) {
                    return false;
                }
            }

            return true;
        }));

    AssetTypeHookTable table(env.allocator, env.types);
    Array<AssetTypeHookRegistration> registrations(env.allocator);
    REQUIRE(RegisterMaterialAssetHooks(table, registrations));

    // 부모 null·혼합 함수 null·자기 패키지 레이어는 건너뛰고 다른 패키지 하위 객체만 남는다.
    AssetDependencySink instanceSink(env.allocator);
    REQUIRE(table.CollectBuildDependencies(source, access, instance, TypeOf<MaterialInstance>(),
                                           asset_test::FixedId(0x6A1), instanceSink));
    REQUIRE(instanceSink.Dependencies().Size() == 1);
    CHECK(instanceSink.Dependencies()[0].asset == asset_test::FixedId(0x6A0));
    CHECK(instanceSink.Dependencies()[0].kind == PackageDependencyKind::Build);

    // 복제처럼 저장 id가 원본과 달라도 자기 패키지 판정은 객체 소속으로 한다.
    AssetDependencySink copySink(env.allocator);
    REQUIRE(table.CollectBuildDependencies(source, access, instance, TypeOf<MaterialInstance>(),
                                           asset_test::FixedId(0x6AF), copySink));
    REQUIRE(copySink.Dependencies().Size() == 1);
    CHECK(copySink.Dependencies()[0].asset == asset_test::FixedId(0x6A0));

    // 패키지 정책 Registry는 패키지 없는 객체를 만들지 못한다(ObjectIdentity.h RegistryPolicy).
    // 정책 없는 Registry에서 패키지 없는 대상을 가리키면 hook은 건너뛰지 않고 InvalidArgument로
    // 실패한다.
    RegistryOptions looseOptions;
    looseOptions.names = &env.names;
    auto looseRegistry = UniquePtr<ObjectRegistry>::TryMake(
        env.allocator, env.allocator, env.types, ContextId{0x4d41544c4f4f5345ull, 3}, looseOptions);
    REQUIRE(looseRegistry);
    ObjectRegistry& loose = *looseRegistry.Value();
    const ObjectAccessContext looseAccess = loose.OwnerAccess();
    auto looseFunction = loose.NewObject<MaterialFunction>(looseAccess, TypeOf<MaterialFunction>(),
                                                           ObjectHandle{}, "LooseFunction");
    auto looseInstance = loose.NewObject<MaterialFunctionInstance>(
        looseAccess, TypeOf<MaterialFunctionInstance>(), ObjectHandle{}, "LooseInstance");
    REQUIRE(looseFunction && looseInstance);
    const ObjectHandle looseInstanceHandle = looseInstance.Value().Handle();
    const ObjectHandle looseFunctionHandle = looseFunction.Value().Handle();
    REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
        loose, looseInstanceHandle, [&](MaterialFunctionInstance& value) noexcept {
            return loose
                .SetReference(looseAccess, looseInstanceHandle, value.parent, looseFunctionHandle)
                .IsOk();
        }));

    AssetDependencySink looseSink(env.allocator);
    CHECK(table
              .CollectBuildDependencies(loose, looseAccess, looseInstanceHandle,
                                        TypeOf<MaterialFunctionInstance>(),
                                        asset_test::FixedId(0x6A2), looseSink)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(looseSink.Dependencies().IsEmpty());
    registrations.Clear();
}
#endif

// 선행 TODO 필드 검사(MD12): 기본값이면 비어 있고, 필드 하나만 바꾸면 그 (선행, 필드) 하나만
// 나온다.
TEST(Material_CollectsUsedPrerequisitesPerField) {
    SystemAllocator allocator;
    {
        Material material(allocator);
        Array<MaterialPrerequisiteUse> uses(allocator);
        REQUIRE(CollectUsedPrerequisites(material, uses));
        CHECK(uses.IsEmpty());
    }

    struct MaterialCase {
        void (*mutate)(Material&) noexcept;
        MaterialPrerequisite prerequisite;
        StringView field;
    };

    const MaterialCase materialCases[] = {
        {[](Material& m) noexcept { m.traits.relaxVirtualTextureRestrictions = true; },
         MaterialPrerequisite::VirtualTexture, "traits.relaxVirtualTextureRestrictions"},
        {[](Material& m) noexcept { m.neuralProfile.assetId = asset_test::FixedId(1); },
         MaterialPrerequisite::NeuralProfile, "neuralProfile"},
    };

    for (const MaterialCase& testCase : materialCases) {
        Material material(allocator);
        testCase.mutate(material);
        Array<MaterialPrerequisiteUse> uses(allocator);
        REQUIRE(CollectUsedPrerequisites(material, uses));
        CHECK(ExactlyOne(uses, testCase.prerequisite, testCase.field));
    }

    {
        MaterialInstance instance(allocator);
        Array<MaterialPrerequisiteUse> uses(allocator);
        REQUIRE(CollectUsedPrerequisites(instance, uses));
        CHECK(uses.IsEmpty());
    }

    struct InstanceCase {
        void (*mutate)(MaterialInstance&, Allocator&) noexcept;
        MaterialPrerequisite prerequisite;
        StringView field;
    };

    const InstanceCase instanceCases[] = {
        {[](MaterialInstance& i, Allocator& a) noexcept {
             (void)i.textureCollectionOverrides.TryPushBack(material::AssetParameterOverride(a));
         },
         MaterialPrerequisite::TextureCollection, "textureCollectionOverrides"},
    };

    for (const InstanceCase& testCase : instanceCases) {
        MaterialInstance instance(allocator);
        testCase.mutate(instance, allocator);
        Array<MaterialPrerequisiteUse> uses(allocator);
        REQUIRE(CollectUsedPrerequisites(instance, uses));
        CHECK(ExactlyOne(uses, testCase.prerequisite, testCase.field));
    }

    // 조명 굽기 설정은 정적 조명 굽기가 읽으므로 선행 진단이 없다(MPQ-LightBake 충족).
    {
        Material material(allocator);
        material.lightBakeSettings.diffuseBoost = 2.0f;
        MaterialInstance instance(allocator);
        instance.lightBakeOverrides.emissiveBoost = 3.0f;
        Array<MaterialPrerequisiteUse> uses(allocator);
        REQUIRE(CollectUsedPrerequisites(material, uses));
        REQUIRE(CollectUsedPrerequisites(instance, uses));
        CHECK(uses.IsEmpty());
    }

    // Polyte 대체 머티리얼은 렌더러가 읽는 값이라 선행 진단이 없다(Docs/Design/Polyte 12장).
    {
        Material material(allocator);
        REQUIRE(material.virtualizedGeometryOverride.TryAssign(asset_test::FixedId(1), {}));
        MaterialInstance instance(allocator);
        instance.overrideVirtualizedGeometry = true;
        REQUIRE(instance.virtualizedGeometryOverride.TryAssign(asset_test::FixedId(1), {}));
        Array<MaterialPrerequisiteUse> uses(allocator);
        REQUIRE(CollectUsedPrerequisites(material, uses));
        REQUIRE(CollectUsedPrerequisites(instance, uses));
        CHECK(uses.IsEmpty());
    }

    // 상태가 TODO가 아닌 override(블렌드 모드 Translucent·AlphaHoldout — 렌더러가 그린다, Renderer
    // 46.7절 HO4)는 쓰여도 진단이 없다.
    const BlendMode drawnBlends[] = {BlendMode::Translucent, BlendMode::AlphaHoldout};
    for (const BlendMode blend : drawnBlends) {
        MaterialInstance instance(allocator);
        instance.traitOverrides.blendMode = blend;
        Array<MaterialPrerequisiteUse> uses(allocator);
        REQUIRE(CollectUsedPrerequisites(instance, uses));
        CHECK(uses.IsEmpty());
        Material material(allocator);
        material.traits.blendMode = blend;
        Array<MaterialPrerequisiteUse> materialUses(allocator);
        REQUIRE(CollectUsedPrerequisites(material, materialUses));
        CHECK(materialUses.IsEmpty());
    }

    {
        MaterialFunctionInstance instance(allocator);
        Array<MaterialPrerequisiteUse> uses(allocator);
        REQUIRE(CollectUsedPrerequisites(instance, uses));
        CHECK(uses.IsEmpty());
    }

#if ROCKS_WITH_EDITOR_DATA
    struct FunctionInstanceCase {
        void (*mutate)(MaterialFunctionInstance&, Allocator&) noexcept;
        MaterialPrerequisite prerequisite;
        StringView field;
    };

    const FunctionInstanceCase functionCases[] = {
        {[](MaterialFunctionInstance& i, Allocator& a) noexcept {
             (void)i.textureCollectionOverrides.TryPushBack(material::AssetParameterOverride(a));
         },
         MaterialPrerequisite::TextureCollection, "textureCollectionOverrides"},
    };

    for (const FunctionInstanceCase& testCase : functionCases) {
        MaterialFunctionInstance instance(allocator);
        testCase.mutate(instance, allocator);
        Array<MaterialPrerequisiteUse> uses(allocator);
        REQUIRE(CollectUsedPrerequisites(instance, uses));
        CHECK(ExactlyOne(uses, testCase.prerequisite, testCase.field));
    }

    // 상태가 TODO가 아닌 override(컬렉션·static enum)는 진단이 없다.
    {
        MaterialFunctionInstance instance(allocator);
        REQUIRE(
            instance.collectionOverrides.TryPushBack(material::AssetParameterOverride(allocator)));
        REQUIRE(instance.staticEnumOverrides.TryPushBack(material::StaticEnumOverride(allocator)));
        Array<MaterialPrerequisiteUse> uses(allocator);
        REQUIRE(CollectUsedPrerequisites(instance, uses));
        CHECK(uses.IsEmpty());
    }
#endif
}

// 물리 재질 사슬(PhysicsModule 7.1.32절 PH7b1a, UE GetPhysicalMaterial): 머티리얼은 자기 값(없으면
// null = 엔진 기본), 인스턴스는 override 마커가 참이면 자기 값(null이면 엔진 기본), 거짓이면 부모,
// 부모가 없으면 엔진 기본이다. 순환 사슬은 상한에서 멈춰 엔진 기본이다. 다른 클래스는
// TypeMismatch, null은 InvalidArgument다. 물리 재질 참조는 Hard 의존이고 저장·로드 왕복이 이어진다.
TEST(Material_PhysicalMaterialChain) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> icePackage;
    const ObjectHandle ice = MakeAsset<PhysicalMaterial>(env, 0x6a0, icePackage);
    RootRef<Package> rubberPackage;
    const ObjectHandle rubber = MakeAsset<PhysicalMaterial>(env, 0x6a1, rubberPackage);
    RootRef<Package> rootPackage;
    const ObjectHandle root = MakeAsset<Material>(env, 0x6a2, rootPackage);
    RootRef<Package> bareRootPackage;
    const ObjectHandle bareRoot = MakeAsset<Material>(env, 0x6a3, bareRootPackage);
    RootRef<Package> inheritPackage;
    const ObjectHandle inherit = MakeAsset<MaterialInstance>(env, 0x6a4, inheritPackage);
    RootRef<Package> ownPackage;
    const ObjectHandle own = MakeAsset<MaterialInstance>(env, 0x6a5, ownPackage);
    RootRef<Package> defaultPackage;
    const ObjectHandle toDefault = MakeAsset<MaterialInstance>(env, 0x6a6, defaultPackage);
    RootRef<Package> orphanPackage;
    const ObjectHandle orphan = MakeAsset<MaterialInstance>(env, 0x6a7, orphanPackage);
    RootRef<Package> loopPackage;
    const ObjectHandle loop = MakeAsset<MaterialInstance>(env, 0x6a8, loopPackage);
    REQUIRE(!ice.IsNull() && !rubber.IsNull() && !root.IsNull() && !bareRoot.IsNull() &&
            !inherit.IsNull() && !own.IsNull() && !toDefault.IsNull() && !orphan.IsNull() &&
            !loop.IsNull());
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        return source.SetReference(access, root, value.physicalMaterial, ice).IsOk();
    }));
    const auto instance = [&](ObjectHandle target, ObjectHandle parent, bool override,
                              ObjectHandle physical) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            source, target, [&](MaterialInstance& value) noexcept {
                value.overridePhysicalMaterial = override;
                return source.SetReference(access, target, value.parent, parent).IsOk() &&
                       source.SetReference(access, target, value.physicalMaterial, physical).IsOk();
            });
    };
    REQUIRE(instance(inherit, root, false, rubber));
    REQUIRE(instance(own, inherit, true, rubber));
    REQUIRE(instance(toDefault, root, true, ObjectHandle{}));
    REQUIRE(instance(orphan, ObjectHandle{}, false, ObjectHandle{}));
    REQUIRE(instance(loop, loop, false, ObjectHandle{}));

    const auto resolve = [&](ObjectHandle material) noexcept {
        return ResolveMaterialPhysicalMaterial(source, access, material);
    };
    CHECK(resolve(root) && resolve(root).Value() == ice);
    CHECK(resolve(bareRoot) && resolve(bareRoot).Value().IsNull());
    CHECK(resolve(inherit) && resolve(inherit).Value() == ice);
    CHECK(resolve(own) && resolve(own).Value() == rubber);
    CHECK(resolve(toDefault) && resolve(toDefault).Value().IsNull());
    CHECK(resolve(orphan) && resolve(orphan).Value().IsNull());
    CHECK(resolve(loop) && resolve(loop).Value().IsNull());
    CHECK(resolve(ice).Error() == ErrorCode::TypeMismatch);
    CHECK(resolve(ObjectHandle{}).Error() == ErrorCode::InvalidArgument);

    const Array<uint8> files[2] = {
        asset_test::Write(env.allocator, source, icePackage.Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, rootPackage.Handle(),
                          asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty());
    CHECK(HasDependency(env, files[1], asset_test::FixedId(0x6a0), PackageDependencyKind::Hard));
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    const Material* rootCopy = asset_test::Pointer<Material>(*env.target, loaded.assets[1]);
    REQUIRE(rootCopy != nullptr);
    CHECK(rootCopy->physicalMaterial.Handle() == loaded.assets[0]);
    CHECK(ResaveSame(env, files[1], loaded.packages[1]));
}

// 물리 재질 마스크(PhysicsModule 14.7절): 색마다의 재질과 마스크를 받은 머티리얼 하나에서 읽는다.
// 인스턴스는 부모의 값을 쓰지 않는다. 마스크나 재질 한쪽만 있으면 마스크가 없는 것과 같다. 참조는
// Hard 의존이고 저장·로드 왕복이 이어지며 선행 진단이 없다.
TEST(Material_PhysicalMask) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> packages[7];
    const ObjectHandle ice = MakeAsset<PhysicalMaterial>(env, 0x6b0, packages[0]);
    const ObjectHandle mask = MakeAsset<PhysicalMaterialMask>(env, 0x6b1, packages[1]);
    const ObjectHandle root = MakeAsset<Material>(env, 0x6b2, packages[2]);
    const ObjectHandle empty = MakeAsset<MaterialInstance>(env, 0x6b3, packages[3]);
    const ObjectHandle own = MakeAsset<MaterialInstance>(env, 0x6b4, packages[4]);
    const ObjectHandle maskOnly = MakeAsset<Material>(env, 0x6b5, packages[5]);
    const ObjectHandle mapOnly = MakeAsset<Material>(env, 0x6b6, packages[6]);
    REQUIRE(!ice.IsNull() && !mask.IsNull() && !root.IsNull() && !empty.IsNull() && !own.IsNull() &&
            !maskOnly.IsNull() && !mapOnly.IsNull());
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        return source.SetReference(access, root, value.physicalMaterialMask, mask).IsOk() &&
               source.SetReference(access, root, value.physicalMaterialMap.green, ice).IsOk() &&
               source.SetReference(access, root, value.physicalMaterialMap.black, ice).IsOk();
    }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, empty, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, empty, value.parent, root).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, own, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, own, value.parent, root).IsOk() &&
                   source.SetReference(access, own, value.physicalMaterialMask, mask).IsOk() &&
                   source.SetReference(access, own, value.physicalMaterialMap.red, ice).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<Material>(source, maskOnly, [&](Material& value) noexcept {
        return source.SetReference(access, maskOnly, value.physicalMaterialMask, mask).IsOk();
    }));
    REQUIRE(asset_test::WithBorrow<Material>(source, mapOnly, [&](Material& value) noexcept {
        return source.SetReference(access, mapOnly, value.physicalMaterialMap.red, ice).IsOk();
    }));

    // present의 bit마다 그 색의 칸만 ice다. 0이면 마스크도 없다.
    const auto matches = [&](ObjectHandle material, uint32 present) noexcept {
        auto resolved = ResolveMaterialPhysicalMask(source, access, material);
        if (!resolved || resolved.Value().mask != (present != 0 ? mask : ObjectHandle{})) {
            return false;
        }

        for (usize color = 0; color < MaterialMaskColorCount; ++color) {
            const bool filled = (present & (1u << color)) != 0;
            if (resolved.Value().materials[color] != (filled ? ice : ObjectHandle{})) {
                return false;
            }
        }

        return true;
    };
    const auto bit = [](MaterialMaskColor color) noexcept {
        return 1u << static_cast<uint32>(color);
    };
    CHECK(matches(root, bit(MaterialMaskColor::Green) | bit(MaterialMaskColor::Black)));
    CHECK(matches(own, bit(MaterialMaskColor::Red)));
    CHECK(matches(empty, 0));
    CHECK(matches(maskOnly, 0));
    CHECK(matches(mapOnly, 0));
    CHECK(ResolveMaterialPhysicalMask(source, access, ice).Error() == ErrorCode::TypeMismatch);
    CHECK(ResolveMaterialPhysicalMask(source, access, ObjectHandle{}).Error() ==
          ErrorCode::InvalidArgument);

    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        Array<MaterialPrerequisiteUse> uses(env.allocator);
        return CollectUsedPrerequisites(value, uses).IsOk() && uses.IsEmpty();
    }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, own, [&](MaterialInstance& value) noexcept {
            Array<MaterialPrerequisiteUse> uses(env.allocator);
            return CollectUsedPrerequisites(value, uses).IsOk() && uses.IsEmpty();
        }));

    const Array<uint8> files[3] = {
        asset_test::Write(env.allocator, source, packages[0].Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, packages[1].Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, packages[2].Handle(),
                          asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty() && !files[2].IsEmpty());
    CHECK(HasDependency(env, files[2], asset_test::FixedId(0x6b0), PackageDependencyKind::Hard));
    CHECK(HasDependency(env, files[2], asset_test::FixedId(0x6b1), PackageDependencyKind::Hard));
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    const Material* copy = asset_test::Pointer<Material>(*env.target, loaded.assets[2]);
    REQUIRE(copy != nullptr);
    CHECK(copy->physicalMaterialMask.Handle() == loaded.assets[1]);
    CHECK(copy->physicalMaterialMap.green.Handle() == loaded.assets[0]);
    CHECK(copy->physicalMaterialMap.black.Handle() == loaded.assets[0]);
    CHECK(copy->physicalMaterialMap.red.Handle().IsNull());
    CHECK(ResaveSame(env, files[2], loaded.packages[2]));
}

// 후처리 속성 사슬(Renderer 51.9.7절 PP6d, UE GetBlendableLocation·GetBlendablePriority·
// GetUserSceneTextureOverride): 가장 가까운 인스턴스의 값이 이긴다. ReplacingTonemapper로는 바꿀
// 수도, 거기서 벗어날 수도 없다. PostProcess 영역이 아니면 거짓이다.
TEST(Material_PostProcessChain) {
    using material::BlendableLocation;
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    NamePool names(env.allocator);
    REQUIRE(names.Initialize());
    const auto name = [&names](StringView text) noexcept {
        auto interned = names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    };
    const Name heat = name("Heat");
    const Name cold = name("Cold");
    const Name warm = name("Warm");
    const Name mask = name("Mask");
    const Name bloom = name("Bloom");
    RootRef<Package> packages[6];
    ObjectHandle materials[6];
    for (usize index = 0; index < 6; ++index) {
        const uint64 id = 0x6c0 + index;
        materials[index] = index < 3 ? MakeAsset<Material>(env, id, packages[index])
                                     : MakeAsset<MaterialInstance>(env, id, packages[index]);
        REQUIRE(!materials[index].IsNull());
    }

    const ObjectHandle root = materials[0];
    const ObjectHandle replacing = materials[1];
    const ObjectHandle surface = materials[2];
    const ObjectHandle parent = materials[3];
    const ObjectHandle leaf = materials[4];
    const ObjectHandle locked = materials[5];
    const auto edit = [&](ObjectHandle target, BlendableLocation location) noexcept {
        return asset_test::WithBorrow<Material>(source, target, [&](Material& value) noexcept {
            value.traits.domain = MaterialDomain::PostProcess;
            value.traits.postProcess.location = location;
            value.traits.postProcess.priority = 4;
            value.traits.postProcess.outputAlpha = true;
            value.traits.postProcess.userSceneTexture = heat;
            value.traits.maxWorldPositionOffset = 60.0f;
            value.traits.displacement.enableTessellation = true;
            value.traits.displacement.magnitude = 12.0f;
            value.traits.displacement.center = 0.25f;
            return true;
        });
    };
    REQUIRE(edit(root, BlendableLocation::SceneColorBeforeBloom));
    REQUIRE(edit(replacing, BlendableLocation::ReplacingTonemapper));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, parent, [&](MaterialInstance& value) noexcept {
            value.traitOverrides.blendableLocation = BlendableLocation::SceneColorAfterDepthOfField;
            value.traitOverrides.blendablePriority = -3;
            value.traitOverrides.maxWorldPositionOffset = 25.0f;
            value.traitOverrides.displacementMagnitude = 8.0f;
            value.traitOverrides.enableDisplacementFade = true;
            value.traitOverrides.displacementFadeStartSizePixels = 6.0f;
            return value.userSceneTextureOverrides.TryPushBack({heat, cold}).IsOk() &&
                   value.userSceneTextureOverrides.TryPushBack({mask, heat}).IsOk() &&
                   value.userSceneTextureOverrides.TryPushBack({Name{}, bloom}).IsOk() &&
                   source.SetReference(access, parent, value.parent, root).IsOk();
        }));
    // 잎의 자리는 들어갈 수 없는 자리라 부모 값이 남고, None 이름은 건너뛴다.
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, leaf, [&](MaterialInstance& value) noexcept {
            value.traitOverrides.blendableLocation = BlendableLocation::ReplacingTonemapper;
            value.traitOverrides.displacementMagnitude = 3.0f;
            return value.userSceneTextureOverrides.TryPushBack({heat, warm}).IsOk() &&
                   value.userSceneTextureOverrides.TryPushBack({mask, Name{}}).IsOk() &&
                   source.SetReference(access, leaf, value.parent, parent).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, locked, [&](MaterialInstance& value) noexcept {
            value.traitOverrides.blendableLocation = BlendableLocation::SceneColorBeforeBloom;
            value.traitOverrides.maxWorldPositionOffset = -5.0f;
            value.traitOverrides.displacementFadeEndSizePixels = -1.0f;
            return source.SetReference(access, locked, value.parent, replacing).IsOk();
        }));

    material::MaterialPostProcessTraits traits;
    Array<UserSceneTextureOverride> overrides(env.allocator);
    const auto resolve = [&](ObjectHandle target) noexcept {
        auto resolved = ResolveMaterialPostProcess(source, access, target, traits, overrides);
        return resolved && resolved.Value();
    };
    CHECK(resolve(root));
    CHECK(traits.location == BlendableLocation::SceneColorBeforeBloom && traits.priority == 4 &&
          traits.outputAlpha && overrides.IsEmpty() && traits.userSceneTexture == heat);
    // 쓰는 이름은 key가 None인 override만 바꾼다(heat를 읽는 이름의 override는 무관하다).
    CHECK(resolve(parent));
    CHECK(traits.location == BlendableLocation::SceneColorAfterDepthOfField &&
          traits.priority == -3 && overrides.Size() == 2 && traits.userSceneTexture == bloom);
    CHECK(resolve(leaf));
    CHECK(traits.location == BlendableLocation::SceneColorAfterDepthOfField &&
          traits.priority == -3 && traits.outputAlpha && traits.userSceneTexture == bloom);
    REQUIRE(overrides.Size() == 2);
    CHECK(overrides[0].key == heat && overrides[0].value == warm);
    CHECK(overrides[1].key == mask && overrides[1].value == heat);
    CHECK(resolve(locked));
    CHECK(traits.location == BlendableLocation::ReplacingTonemapper && traits.priority == 4 &&
          traits.userSceneTexture.IsNone());
    auto other = ResolveMaterialPostProcess(source, access, surface, traits, overrides);
    CHECK(other && !other.Value());
    CHECK(ResolveMaterialPostProcess(source, access, ObjectHandle{}, traits, overrides).Error() ==
          ErrorCode::InvalidArgument);
    // 최대 WPO 변위(Renderer 53.5절): 루트 값, 부모 인스턴스 override, 그 값을 물려받는 잎, 0
    // 이하는 제한 없음(0)이다.
    const auto limit = [&](ObjectHandle target) noexcept {
        auto resolved = ResolveMaterialMaxWorldPositionOffset(source, access, target);
        return resolved ? resolved.Value() : -1.0f;
    };
    CHECK(limit(root) == 60.0f && limit(surface) == 0.0f);
    CHECK(limit(parent) == 25.0f && limit(leaf) == 25.0f);
    CHECK(limit(locked) == 0.0f);
    CHECK(ResolveMaterialMaxWorldPositionOffset(source, access, ObjectHandle{}).Error() ==
          ErrorCode::InvalidArgument);
    // 변위(Polyte 9.2절): 칸마다 잎에 가까운 값이 이기고, 나머지는 물려받는다. 음수 fade는 오류다.
    const auto displacement = [&](ObjectHandle target) noexcept {
        auto resolved = ResolveMaterialDisplacement(source, access, target);
        return resolved ? resolved.Value() : material::MaterialDisplacementTraits{};
    };
    const material::MaterialDisplacementTraits own = displacement(root);
    CHECK(own.enableTessellation && own.magnitude == 12.0f && own.center == 0.25f &&
          !own.enableFade);
    const material::MaterialDisplacementTraits middle = displacement(parent);
    CHECK(middle.enableTessellation && middle.magnitude == 8.0f && middle.center == 0.25f);
    CHECK(middle.enableFade && middle.fadeStartSizePixels == 6.0f &&
          middle.fadeEndSizePixels == 1.0f);
    const material::MaterialDisplacementTraits last = displacement(leaf);
    CHECK(last.magnitude == 3.0f && last.center == 0.25f && last.fadeStartSizePixels == 6.0f);
    CHECK(ResolveMaterialDisplacement(source, access, locked).Error() == ErrorCode::CorruptData);
    CHECK(ResolveMaterialDisplacement(source, access, ObjectHandle{}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, parent, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, parent, value.parent, leaf).IsOk();
        }));
    CHECK(ResolveMaterialPostProcess(source, access, leaf, traits, overrides).Error() ==
          ErrorCode::CorruptData);
    CHECK(ResolveMaterialMaxWorldPositionOffset(source, access, leaf).Error() ==
          ErrorCode::CorruptData);
    CHECK(ResolveMaterialDisplacement(source, access, leaf).Error() == ErrorCode::CorruptData);
}

// subsurface profile 에셋(Renderer 32.6.5절): settings 왕복, Material::subsurfaceProfiles는 Hard
// 참조다.
TEST(Material_SubsurfaceProfileRoundTrip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    CHECK(IsA(env.types, TypeOf<SubsurfaceProfile>(), GeneratedType<Asset>::Id()));
    RootRef<Package> profilePackage;
    const ObjectHandle profile = MakeAsset<SubsurfaceProfile>(env, 0x6b0, profilePackage);
    RootRef<Package> materialPackage;
    const ObjectHandle material = MakeAsset<Material>(env, 0x6b1, materialPackage);
    REQUIRE(!profile.IsNull() && !material.IsNull());
    REQUIRE(asset_test::WithBorrow<SubsurfaceProfile>(
        source, profile, [&](SubsurfaceProfile& value) noexcept {
            value.settings.meanFreePathDistance = 2.5f;
            value.settings.implementation = material::SubsurfaceImplementation::Separable;
            value.settings.tint = LinearColor(0.25f, 0.5f, 0.75f, 1.0f);
            value.settings.lobeMix = 0.5f;
            return true;
        }));
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return source.AddReference(access, material, value.subsurfaceProfiles, profile).IsOk();
    }));

    const Array<uint8> files[2] = {asset_test::Write(env.allocator, source, profilePackage.Handle(),
                                                     asset_test::EditorOptions()),
                                   asset_test::Write(env.allocator, source,
                                                     materialPackage.Handle(),
                                                     asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty());
    CHECK(HasDependency(env, files[1], asset_test::FixedId(0x6b0), PackageDependencyKind::Hard));
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    const SubsurfaceProfile* profileCopy =
        asset_test::Pointer<SubsurfaceProfile>(*env.target, loaded.assets[0]);
    const Material* materialCopy = asset_test::Pointer<Material>(*env.target, loaded.assets[1]);
    REQUIRE(profileCopy != nullptr && materialCopy != nullptr);
    CHECK(profileCopy->settings.meanFreePathDistance == 2.5f);
    CHECK(profileCopy->settings.implementation == material::SubsurfaceImplementation::Separable);
    CHECK(profileCopy->settings.tint == LinearColor(0.25f, 0.5f, 0.75f, 1.0f));
    CHECK(profileCopy->settings.lobeMix == 0.5f);
    // 바꾸지 않은 칸은 UE 기본값 그대로다.
    CHECK(profileCopy->settings.ior == material::SubsurfaceProfileSettings{}.ior);
    REQUIRE(materialCopy->subsurfaceProfiles.Size() == 1);
    CHECK(materialCopy->subsurfaceProfiles[0] == loaded.assets[0]);
    CHECK(ResaveSame(env, files[0], loaded.packages[0]));
    CHECK(ResaveSame(env, files[1], loaded.packages[1]));
}

// toon profile 에셋(ToonShading 3절): 기본값은 UE와 같고 TrySetDefaultRamps가 네 ramp를 채운다.
// 필드와 Material::toonProfiles(Hard)는 저장·로드에서 그대로다.
TEST(Material_ToonProfileRoundTrip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    CHECK(IsA(env.types, TypeOf<ToonProfile>(), GeneratedType<Asset>::Id()));
    RootRef<Package> profilePackage;
    const ObjectHandle profile = MakeAsset<ToonProfile>(env, 0x6e0, profilePackage);
    RootRef<Package> materialPackage;
    const ObjectHandle material = MakeAsset<Material>(env, 0x6e1, materialPackage);
    REQUIRE(!profile.IsNull() && !material.IsNull());
    REQUIRE(asset_test::WithBorrow<ToonProfile>(source, profile, [&](ToonProfile& value) noexcept {
        const bool defaults = value.shadowExtinction == 10.0f && value.hatchingStrength == 1.0f &&
                              value.diffuseIndirectScale == 1.0f &&
                              value.specularIndirectRampRepetition == 0.0f &&
                              !value.diffuseRampIncludesShadow;
        value.shadowExtinction = 4.0f;
        value.diffuseRampOffsetSize = 3.0f;
        value.diffuseRampIncludesShadow = true;
        return defaults && value.TrySetDefaultRamps().IsOk();
    }));
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return source.AddReference(access, material, value.toonProfiles, profile).IsOk();
    }));

    const Array<uint8> files[2] = {asset_test::Write(env.allocator, source, profilePackage.Handle(),
                                                     asset_test::EditorOptions()),
                                   asset_test::Write(env.allocator, source,
                                                     materialPackage.Handle(),
                                                     asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty());
    CHECK(HasDependency(env, files[1], asset_test::FixedId(0x6e0), PackageDependencyKind::Hard));
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    const ToonProfile* copy = asset_test::Pointer<ToonProfile>(*env.target, loaded.assets[0]);
    const Material* materialCopy = asset_test::Pointer<Material>(*env.target, loaded.assets[1]);
    REQUIRE(copy != nullptr && materialCopy != nullptr);
    CHECK(copy->shadowExtinction == 4.0f);
    CHECK(copy->diffuseRampOffsetSize == 3.0f);
    CHECK(copy->diffuseRampIncludesShadow);
    REQUIRE(materialCopy->toonProfiles.Size() == 1);
    CHECK(materialCopy->toonProfiles[0] == loaded.assets[0]);
    CHECK(ResaveSame(env, files[0], loaded.packages[0]));
    CHECK(ResaveSame(env, files[1], loaded.packages[1]));
}

// 기본 ramp 값이다(UE ToonProfile.cpp 생성자): 계단의 평평한 곳과 바깥 끝을 본다.
TEST(Material_ToonDefaultRamps) {
    const auto diffuse = [](float at) noexcept {
        return material::EvaluateToonRampKeys(material::ToonDefaultDiffuseRamp(), at);
    };
    CHECK(diffuse(-1.0f) == 0.0f);
    CHECK(diffuse(0.1f) == 0.0f);
    CHECK(diffuse(0.4f) == 0.25f);
    CHECK(diffuse(0.6f) == 0.5f);
    CHECK(diffuse(0.9f) == 0.75f);
    CHECK(diffuse(2.0f) == 1.0f);
    CHECK(material::EvaluateToonRampKeys(material::ToonDefaultSpecularRamp(), 0.25f) == 0.0f);
    CHECK(material::EvaluateToonRampKeys(material::ToonDefaultSpecularRamp(), 0.75f) == 1.0f);
    CHECK(material::EvaluateToonRampKeys(material::ToonDefaultLinearRamp(), 0.5f) == 0.5f);
}

#if ROCKS_WITH_EDITOR_DATA
// profile override 사슬(UE MaterialInstance.cpp:5357–5366): Material은 없음, 토글이 꺼진 인스턴스는
// 부모 값, 켜진 인스턴스는 자기 값(null이면 부모 override도 끊는다). 부모가 없으면 NotFound, 순환은
// CorruptData다.
TEST(Material_SubsurfaceProfileOverrideChain) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> skinPackage;
    const ObjectHandle skin = MakeAsset<SubsurfaceProfile>(env, 0x6c0, skinPackage);
    RootRef<Package> waxPackage;
    const ObjectHandle wax = MakeAsset<SubsurfaceProfile>(env, 0x6c1, waxPackage);
    RootRef<Package> rootPackage;
    const ObjectHandle root = MakeAsset<Material>(env, 0x6c2, rootPackage);
    RootRef<Package> ownPackage;
    const ObjectHandle own = MakeAsset<MaterialInstance>(env, 0x6c3, ownPackage);
    RootRef<Package> inheritPackage;
    const ObjectHandle inherit = MakeAsset<MaterialInstance>(env, 0x6c4, inheritPackage);
    RootRef<Package> replacePackage;
    const ObjectHandle replace = MakeAsset<MaterialInstance>(env, 0x6c5, replacePackage);
    RootRef<Package> cutPackage;
    const ObjectHandle cut = MakeAsset<MaterialInstance>(env, 0x6c6, cutPackage);
    RootRef<Package> orphanPackage;
    const ObjectHandle orphan = MakeAsset<MaterialInstance>(env, 0x6c7, orphanPackage);
    RootRef<Package> loopPackage;
    const ObjectHandle loop = MakeAsset<MaterialInstance>(env, 0x6c8, loopPackage);
    REQUIRE(!skin.IsNull() && !wax.IsNull() && !root.IsNull() && !own.IsNull() &&
            !inherit.IsNull() && !replace.IsNull() && !cut.IsNull() && !orphan.IsNull() &&
            !loop.IsNull());
    const auto instance = [&](ObjectHandle target, ObjectHandle parent, bool override,
                              ObjectHandle profile) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            source, target, [&](MaterialInstance& value) noexcept {
                value.overrideSubsurfaceProfile = override;
                return source.SetReference(access, target, value.parent, parent).IsOk() &&
                       source.SetReference(access, target, value.subsurfaceProfileOverride, profile)
                           .IsOk();
            });
    };
    REQUIRE(instance(own, root, true, skin));
    // 토글이 꺼져 있으면 자기 값(wax)은 쓰지 않는다.
    REQUIRE(instance(inherit, own, false, wax));
    REQUIRE(instance(replace, inherit, true, wax));
    REQUIRE(instance(cut, own, true, ObjectHandle{}));
    REQUIRE(instance(orphan, ObjectHandle{}, false, ObjectHandle{}));
    REQUIRE(instance(loop, loop, false, ObjectHandle{}));

    const auto resolve = [&](ObjectHandle material) noexcept {
        return ResolveMaterialSubsurfaceProfileOverride(source, access, material);
    };
    CHECK(resolve(root) && resolve(root).Value().IsNull());
    CHECK(resolve(own) && resolve(own).Value() == skin);
    CHECK(resolve(inherit) && resolve(inherit).Value() == skin);
    CHECK(resolve(replace) && resolve(replace).Value() == wax);
    CHECK(resolve(cut) && resolve(cut).Value().IsNull());
    CHECK(resolve(orphan).Error() == ErrorCode::NotFound);
    CHECK(resolve(loop).Error() == ErrorCode::CorruptData);
    CHECK(resolve(skin).Error() == ErrorCode::TypeMismatch);
    CHECK(resolve(ObjectHandle{}).Error() == ErrorCode::InvalidArgument);

    // override는 Hard 참조로 저장·로드된다.
    const Array<uint8> files[3] = {
        asset_test::Write(env.allocator, source, skinPackage.Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, rootPackage.Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, ownPackage.Handle(), asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty() && !files[2].IsEmpty());
    CHECK(HasDependency(env, files[2], asset_test::FixedId(0x6c0), PackageDependencyKind::Hard));
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    const MaterialInstance* ownCopy =
        asset_test::Pointer<MaterialInstance>(*env.target, loaded.assets[2]);
    REQUIRE(ownCopy != nullptr);
    CHECK(ownCopy->overrideSubsurfaceProfile);
    CHECK(ownCopy->subsurfaceProfileOverride.Handle() == loaded.assets[0]);
    CHECK(ResaveSame(env, files[2], loaded.packages[2]));
}

// specular profile 에셋(LayeredSurface 12.3절): 기본은 ViewLight이고 키가 없다.
// TrySetDefaultColors가 두 곡선을 흰색으로 채운다. 필드와 Material::specularProfiles(Hard)는
// 저장·로드에서 그대로다.
TEST(Material_SpecularProfileRoundTrip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    CHECK(IsA(env.types, TypeOf<SpecularProfile>(), GeneratedType<Asset>::Id()));
    RootRef<Package> profilePackage;
    const ObjectHandle profile = MakeAsset<SpecularProfile>(env, 0x710, profilePackage);
    RootRef<Package> materialPackage;
    const ObjectHandle material = MakeAsset<Material>(env, 0x711, materialPackage);
    REQUIRE(!profile.IsNull() && !material.IsNull());
    REQUIRE(asset_test::WithBorrow<SpecularProfile>(
        source, profile, [&](SpecularProfile& value) noexcept {
            const bool defaults = value.format == SpecularProfileFormat::ViewLight &&
                                  value.viewColor.r.KeyCount() == 0 &&
                                  value.texture.Handle().IsNull();
            value.format = SpecularProfileFormat::HalfVector;
            return defaults && value.TrySetDefaultColors().IsOk() &&
                   value.lightColor.b.TryAddKey(0.5f, 0.25f).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return source.AddReference(access, material, value.specularProfiles, profile).IsOk();
    }));

    const Array<uint8> files[2] = {asset_test::Write(env.allocator, source, profilePackage.Handle(),
                                                     asset_test::EditorOptions()),
                                   asset_test::Write(env.allocator, source,
                                                     materialPackage.Handle(),
                                                     asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty());
    CHECK(HasDependency(env, files[1], asset_test::FixedId(0x710), PackageDependencyKind::Hard));
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    const SpecularProfile* copy =
        asset_test::Pointer<SpecularProfile>(*env.target, loaded.assets[0]);
    const Material* materialCopy = asset_test::Pointer<Material>(*env.target, loaded.assets[1]);
    REQUIRE(copy != nullptr && materialCopy != nullptr);
    CHECK(copy->format == SpecularProfileFormat::HalfVector);
    CHECK(copy->viewColor.r.Evaluate(0.3f) == 1.0f);
    CHECK(copy->lightColor.g.Evaluate(0.5f) == 1.0f);
    CHECK(copy->lightColor.b.Evaluate(0.5f) == 0.25f);
    REQUIRE(materialCopy->specularProfiles.Size() == 1);
    CHECK(materialCopy->specularProfiles[0] == loaded.assets[0]);
    CHECK(ResaveSame(env, files[0], loaded.packages[0]));
    CHECK(ResaveSame(env, files[1], loaded.packages[1]));
}

// toon profile override 사슬이다(ToonShading 4.2절 — UE MaterialInstance.cpp ToonProfileOverride).
// 규칙은 subsurface profile과 같다.
TEST(Material_ToonProfileOverrideChain) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> packages[5];
    const ObjectHandle first = MakeAsset<ToonProfile>(env, 0x6f0, packages[0]);
    const ObjectHandle second = MakeAsset<ToonProfile>(env, 0x6f1, packages[1]);
    const ObjectHandle root = MakeAsset<Material>(env, 0x6f2, packages[2]);
    const ObjectHandle own = MakeAsset<MaterialInstance>(env, 0x6f3, packages[3]);
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x6f4, packages[4]);
    REQUIRE(!first.IsNull() && !second.IsNull() && !root.IsNull() && !own.IsNull() &&
            !leaf.IsNull());
    const auto instance = [&](ObjectHandle target, ObjectHandle parent, bool override,
                              ObjectHandle profile) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            source, target, [&](MaterialInstance& value) noexcept {
                value.overrideToonProfile = override;
                return source.SetReference(access, target, value.parent, parent).IsOk() &&
                       source.SetReference(access, target, value.toonProfileOverride, profile)
                           .IsOk();
            });
    };
    const auto resolve = [&](ObjectHandle material) noexcept {
        return ResolveMaterialToonProfileOverride(source, access, material);
    };
    REQUIRE(instance(own, root, true, first));
    // 토글이 꺼져 있으면 자기 값(second)은 쓰지 않는다.
    REQUIRE(instance(leaf, own, false, second));
    CHECK(resolve(root) && resolve(root).Value().IsNull());
    CHECK(resolve(own) && resolve(own).Value() == first);
    CHECK(resolve(leaf) && resolve(leaf).Value() == first);
    REQUIRE(instance(leaf, own, true, second));
    CHECK(resolve(leaf) && resolve(leaf).Value() == second);
    REQUIRE(instance(leaf, own, true, ObjectHandle{}));
    CHECK(resolve(leaf) && resolve(leaf).Value().IsNull());
    // subsurface profile override와 섞이지 않는다.
    CHECK(ResolveMaterialSubsurfaceProfileOverride(source, access, own).Value().IsNull());
    CHECK(resolve(first).Error() == ErrorCode::TypeMismatch);

    const Array<uint8> files[3] = {
        asset_test::Write(env.allocator, source, packages[0].Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, packages[2].Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, packages[3].Handle(),
                          asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty() && !files[2].IsEmpty());
    CHECK(HasDependency(env, files[2], asset_test::FixedId(0x6f0), PackageDependencyKind::Hard));
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    const MaterialInstance* copy =
        asset_test::Pointer<MaterialInstance>(*env.target, loaded.assets[2]);
    REQUIRE(copy != nullptr);
    CHECK(copy->overrideToonProfile);
    CHECK(copy->toonProfileOverride.Handle() == loaded.assets[0]);
    CHECK(ResaveSame(env, files[2], loaded.packages[2]));
}

// specular profile override 사슬이다(LayeredSurface 12.3절 — UE SpecularProfileOverride). 규칙은
// toon profile과 같다.
TEST(Material_SpecularProfileOverrideChain) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> packages[5];
    const ObjectHandle first = MakeAsset<SpecularProfile>(env, 0x720, packages[0]);
    const ObjectHandle second = MakeAsset<SpecularProfile>(env, 0x721, packages[1]);
    const ObjectHandle root = MakeAsset<Material>(env, 0x722, packages[2]);
    const ObjectHandle own = MakeAsset<MaterialInstance>(env, 0x723, packages[3]);
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x724, packages[4]);
    REQUIRE(!first.IsNull() && !second.IsNull() && !root.IsNull() && !own.IsNull() &&
            !leaf.IsNull());
    const auto instance = [&](ObjectHandle target, ObjectHandle parent, bool override,
                              ObjectHandle profile) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            source, target, [&](MaterialInstance& value) noexcept {
                value.overrideSpecularProfile = override;
                return source.SetReference(access, target, value.parent, parent).IsOk() &&
                       source.SetReference(access, target, value.specularProfileOverride, profile)
                           .IsOk();
            });
    };
    const auto resolve = [&](ObjectHandle material) noexcept {
        return ResolveMaterialSpecularProfileOverride(source, access, material);
    };
    REQUIRE(instance(own, root, true, first));
    // 토글이 꺼져 있으면 자기 값(second)은 쓰지 않는다.
    REQUIRE(instance(leaf, own, false, second));
    CHECK(resolve(root) && resolve(root).Value().IsNull());
    CHECK(resolve(own) && resolve(own).Value() == first);
    CHECK(resolve(leaf) && resolve(leaf).Value() == first);
    REQUIRE(instance(leaf, own, true, second));
    CHECK(resolve(leaf) && resolve(leaf).Value() == second);
    REQUIRE(instance(leaf, own, true, ObjectHandle{}));
    CHECK(resolve(leaf) && resolve(leaf).Value().IsNull());
    // toon profile override와 섞이지 않는다.
    CHECK(ResolveMaterialToonProfileOverride(source, access, own).Value().IsNull());
    CHECK(resolve(first).Error() == ErrorCode::TypeMismatch);

    const Array<uint8> files[3] = {
        asset_test::Write(env.allocator, source, packages[0].Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, packages[2].Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, packages[3].Handle(),
                          asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty() && !files[2].IsEmpty());
    CHECK(HasDependency(env, files[2], asset_test::FixedId(0x720), PackageDependencyKind::Hard));
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    const MaterialInstance* copy =
        asset_test::Pointer<MaterialInstance>(*env.target, loaded.assets[2]);
    REQUIRE(copy != nullptr);
    CHECK(copy->overrideSpecularProfile);
    CHECK(copy->specularProfileOverride.Handle() == loaded.assets[0]);
    CHECK(ResaveSame(env, files[2], loaded.packages[2]));
}

// Polyte 대체 머티리얼 사슬이다(Docs/Design/Polyte 12.1절 — UE GetNaniteOverride). 토글이 켜진 가장
// 가까운 인스턴스의 값(null이면 대체 없음)이고, 없으면 루트 Material의 값이다. 대체의 대체는 보지
// 않는다.
TEST(Material_PolyteOverrideChain) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    constexpr uint64 FirstId = 0x730;
    constexpr uint64 SecondId = 0x731;
    constexpr uint64 RootId = 0x732;
    const AssetId first = asset_test::FixedId(FirstId);
    const AssetId second = asset_test::FixedId(SecondId);
    RootRef<Package> packages[10];
    const ObjectHandle root = MakeAsset<Material>(env, RootId, packages[0]);
    const ObjectHandle inherit = MakeAsset<MaterialInstance>(env, 0x733, packages[1]);
    const ObjectHandle own = MakeAsset<MaterialInstance>(env, 0x734, packages[2]);
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x735, packages[3]);
    const ObjectHandle cut = MakeAsset<MaterialInstance>(env, 0x736, packages[4]);
    const ObjectHandle orphan = MakeAsset<MaterialInstance>(env, 0x737, packages[5]);
    const ObjectHandle loop = MakeAsset<MaterialInstance>(env, 0x738, packages[6]);
    const ObjectHandle target = MakeAsset<Material>(env, FirstId, packages[7]);
    const ObjectHandle edited = MakeAsset<Material>(env, 0x739, packages[8]);
    const ObjectHandle profile = MakeAsset<ToonProfile>(env, 0x73a, packages[9]);
    REQUIRE(!root.IsNull() && !inherit.IsNull() && !own.IsNull() && !leaf.IsNull() &&
            !cut.IsNull() && !orphan.IsNull() && !loop.IsNull() && !target.IsNull() &&
            !edited.IsNull() && !profile.IsNull());
    const auto material = [&](ObjectHandle asset, AssetId replacement) noexcept {
        return asset_test::WithBorrow<Material>(source, asset, [&](Material& value) noexcept {
            return value.virtualizedGeometryOverride.TryAssign(replacement, {}).IsOk();
        });
    };
    const auto instance = [&](ObjectHandle asset, ObjectHandle parent, bool isOverridden,
                              AssetId replacement) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            source, asset, [&](MaterialInstance& value) noexcept {
                value.overrideVirtualizedGeometry = isOverridden;
                return source.SetReference(access, asset, value.parent, parent).IsOk() &&
                       value.virtualizedGeometryOverride.TryAssign(replacement, {}).IsOk();
            });
    };
    const auto resolve = [&](ObjectHandle asset) noexcept {
        return ResolveMaterialPolyteOverride(source, access, asset);
    };
    // 새 머티리얼에는 대체가 없다.
    CHECK(resolve(root) && resolve(root).Value().IsNull());
    REQUIRE(material(root, first));
    // 토글이 꺼져 있으면 자기 값(second)은 쓰지 않는다.
    REQUIRE(instance(inherit, root, false, second));
    REQUIRE(instance(own, inherit, true, second));
    REQUIRE(instance(leaf, own, false, AssetId{}));
    REQUIRE(instance(cut, own, true, AssetId{}));
    REQUIRE(instance(orphan, ObjectHandle{}, false, AssetId{}));
    REQUIRE(instance(loop, loop, false, AssetId{}));
    // 대체 머티리얼의 대체다.
    REQUIRE(material(target, second));
    CHECK(resolve(root) && resolve(root).Value() == first);
    CHECK(resolve(inherit) && resolve(inherit).Value() == first);
    CHECK(resolve(own) && resolve(own).Value() == second);
    CHECK(resolve(leaf) && resolve(leaf).Value() == second);
    CHECK(resolve(cut) && resolve(cut).Value().IsNull());
    CHECK(resolve(orphan).Error() == ErrorCode::NotFound);
    CHECK(resolve(loop).Error() == ErrorCode::CorruptData);
    CHECK(resolve(profile).Error() == ErrorCode::TypeMismatch);
    CHECK(resolve(ObjectHandle{}).Error() == ErrorCode::InvalidArgument);

    // 편집 중인 루트로 바꿔 본다. 덮은 인스턴스의 값은 그대로다.
    REQUIRE(material(edited, second));
    const MaterialRootSubstitute substitute{root, edited};
    const auto replaced = ResolveMaterialPolyteOverride(source, access, inherit, substitute);
    CHECK(replaced && replaced.Value() == second);
    const auto kept = ResolveMaterialPolyteOverride(source, access, cut, substitute);
    CHECK(kept && kept.Value().IsNull());

    // 자기 자신을 가리키는 값도 그대로 준다.
    REQUIRE(material(edited, asset_test::FixedId(0x739)));
    CHECK(resolve(edited) && resolve(edited).Value() == asset_test::FixedId(0x739));

    // 대체는 Soft 참조로 저장된다. 대체 머티리얼(second)을 열지 않아도 인스턴스가 열린다.
    const Array<uint8> files[3] = {
        asset_test::Write(env.allocator, source, packages[0].Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, packages[1].Handle(), asset_test::EditorOptions()),
        asset_test::Write(env.allocator, source, packages[2].Handle(),
                          asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty() && !files[1].IsEmpty() && !files[2].IsEmpty());
    CHECK(HasDependency(env, files[0], first, PackageDependencyKind::Soft));
    CHECK(HasDependency(env, files[2], second, PackageDependencyKind::Soft));
    CHECK(!HasDependency(env, files[2], second, PackageDependencyKind::Hard));
    Loaded loaded;
    REQUIRE(LoadFiles(env, files, loaded));
    const Material* rootCopy = asset_test::Pointer<Material>(*env.target, loaded.assets[0]);
    const MaterialInstance* ownCopy =
        asset_test::Pointer<MaterialInstance>(*env.target, loaded.assets[2]);
    REQUIRE(rootCopy != nullptr && ownCopy != nullptr);
    CHECK(rootCopy->virtualizedGeometryOverride.asset == first);
    CHECK(ownCopy->overrideVirtualizedGeometry);
    CHECK(ownCopy->virtualizedGeometryOverride.asset == second);
    CHECK(ResaveSame(env, files[0], loaded.packages[0]));
    CHECK(ResaveSame(env, files[2], loaded.packages[2]));
}

// blend mode·양면 사슬(Docs/Design/Renderer 37.5a절): 값마다 잎에 가장 가까운 override, 없으면 루트
// traits다.
TEST(Material_SurfaceSidesChain) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> packages[6];
    const ObjectHandle root = MakeAsset<Material>(env, 0x700, packages[0]);
    const ObjectHandle middle = MakeAsset<MaterialInstance>(env, 0x701, packages[1]);
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x702, packages[2]);
    const ObjectHandle orphan = MakeAsset<MaterialInstance>(env, 0x703, packages[3]);
    const ObjectHandle loop = MakeAsset<MaterialInstance>(env, 0x704, packages[4]);
    const ObjectHandle profile = MakeAsset<SubsurfaceProfile>(env, 0x705, packages[5]);
    REQUIRE(!root.IsNull() && !middle.IsNull() && !leaf.IsNull() && !orphan.IsNull() &&
            !loop.IsNull() && !profile.IsNull());
    const auto instance = [&](ObjectHandle target, ObjectHandle parent, Optional<BlendMode> blend,
                              Optional<bool> twoSided) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            source, target, [&](MaterialInstance& value) noexcept {
                value.traitOverrides.blendMode = blend;
                value.traitOverrides.twoSided = twoSided;
                return source.SetReference(access, target, value.parent, parent).IsOk();
            });
    };
    const auto is = [&](ObjectHandle material, BlendMode blend, bool twoSided) noexcept {
        auto sides = ResolveMaterialSurfaceSides(source, access, material);
        return sides && sides.Value().blendMode == blend && sides.Value().twoSided == twoSided;
    };
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [](Material& value) noexcept {
        value.traits.blendMode = BlendMode::Masked;
        value.traits.twoSided = true;
        return true;
    }));
    REQUIRE(instance(middle, root, {}, Optional<bool>(false)));
    REQUIRE(instance(leaf, middle, Optional<BlendMode>(BlendMode::Translucent), {}));
    REQUIRE(instance(loop, loop, {}, {}));
    CHECK(is(root, BlendMode::Masked, true));
    CHECK(is(middle, BlendMode::Masked, false));
    CHECK(is(leaf, BlendMode::Translucent, false));
    REQUIRE(instance(leaf, middle, {}, Optional<bool>(true)));
    CHECK(is(leaf, BlendMode::Masked, true));

    const auto errorOf = [&](ObjectHandle material) noexcept {
        return ResolveMaterialSurfaceSides(source, access, material).Error();
    };
    CHECK(errorOf(ObjectHandle{}) == ErrorCode::InvalidArgument);
    CHECK(errorOf(orphan) == ErrorCode::NotFound);
    CHECK(errorOf(loop) == ErrorCode::CorruptData);
    CHECK(errorOf(profile) == ErrorCode::TypeMismatch);
}

// 조명 굽기 설정 사슬(4.6.1절): 필드마다 잎에 가장 가까운 override, 없으면 루트 값이다. 값은 굽기
// 범위로 자른다. 부모가 없으면 NotFound, 순환은 CorruptData다.
TEST(Material_LightBakeSettingsChain) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> rootPackage;
    const ObjectHandle root = MakeAsset<Material>(env, 0x6d0, rootPackage);
    RootRef<Package> middlePackage;
    const ObjectHandle middle = MakeAsset<MaterialInstance>(env, 0x6d1, middlePackage);
    RootRef<Package> leafPackage;
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x6d2, leafPackage);
    RootRef<Package> orphanPackage;
    const ObjectHandle orphan = MakeAsset<MaterialInstance>(env, 0x6d3, orphanPackage);
    RootRef<Package> loopPackage;
    const ObjectHandle loop = MakeAsset<MaterialInstance>(env, 0x6d4, loopPackage);
    RootRef<Package> profilePackage;
    const ObjectHandle profile = MakeAsset<SubsurfaceProfile>(env, 0x6d5, profilePackage);
    REQUIRE(!root.IsNull() && !middle.IsNull() && !leaf.IsNull() && !orphan.IsNull() &&
            !loop.IsNull() && !profile.IsNull());

    const auto setRoot = [&](const MaterialLightBakeSettings& settings) noexcept {
        return asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
            value.lightBakeSettings = settings;
            return true;
        });
    };
    const auto setInstance = [&](ObjectHandle target, ObjectHandle parent,
                                 const MaterialLightBakeOverrides& overrides) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            source, target, [&](MaterialInstance& value) noexcept {
                value.lightBakeOverrides = overrides;
                // 인스턴스의 lightBakeSettings는 읽지 않는다.
                value.lightBakeSettings.diffuseBoost = 99.0f;
                return source.SetReference(access, target, value.parent, parent).IsOk();
            });
    };
    const auto resolve = [&](ObjectHandle material) noexcept {
        return ResolveMaterialLightBakeSettings(source, access, material);
    };

    MaterialLightBakeSettings rootSettings;
    rootSettings.castShadowAsMasked = true;
    rootSettings.emissiveBoost = 2.0f;
    rootSettings.diffuseBoost = 3.0f;
    rootSettings.exportResolutionScale = 4.0f;
    MaterialLightBakeOverrides middleOverrides;
    middleOverrides.emissiveBoost = 5.0f;
    middleOverrides.diffuseBoost = 6.0f;
    MaterialLightBakeOverrides leafOverrides;
    leafOverrides.castShadowAsMasked = false;
    leafOverrides.diffuseBoost = 0.0f;
    REQUIRE(setRoot(rootSettings));
    REQUIRE(setInstance(middle, root, middleOverrides));
    REQUIRE(setInstance(leaf, middle, leafOverrides));
    REQUIRE(setInstance(orphan, ObjectHandle{}, leafOverrides));
    REQUIRE(setInstance(loop, loop, MaterialLightBakeOverrides{}));

    const auto own = resolve(root);
    REQUIRE(own);
    CHECK(own.Value().castShadowAsMasked);
    CHECK(own.Value().emissiveBoost == 2.0f && own.Value().diffuseBoost == 3.0f);
    CHECK(own.Value().exportResolutionScale == 4.0f);
    const auto inherited = resolve(middle);
    REQUIRE(inherited);
    CHECK(inherited.Value().castShadowAsMasked);
    CHECK(inherited.Value().emissiveBoost == 5.0f && inherited.Value().diffuseBoost == 6.0f);
    CHECK(inherited.Value().exportResolutionScale == 4.0f);
    // 거짓·0도 값이 있는 override다.
    const auto nearest = resolve(leaf);
    REQUIRE(nearest);
    CHECK(!nearest.Value().castShadowAsMasked);
    CHECK(nearest.Value().emissiveBoost == 5.0f && nearest.Value().diffuseBoost == 0.0f);
    CHECK(nearest.Value().exportResolutionScale == 4.0f);

    // 범위: 배율은 [0.1, 10], boost는 0 이상이고 NaN은 하한이다.
    const float quietNaN = platform::PlatformMath::QuietNaN<float>();
    rootSettings.exportResolutionScale = 100.0f;
    rootSettings.emissiveBoost = -1.0f;
    rootSettings.diffuseBoost = quietNaN;
    REQUIRE(setRoot(rootSettings));
    const auto high = resolve(root);
    REQUIRE(high);
    CHECK(high.Value().exportResolutionScale == MaxLightBakeExportResolutionScale);
    CHECK(high.Value().emissiveBoost == 0.0f && high.Value().diffuseBoost == 0.0f);
    middleOverrides.exportResolutionScale = quietNaN;
    REQUIRE(setInstance(middle, root, middleOverrides));
    const auto low = resolve(leaf);
    REQUIRE(low);
    CHECK(low.Value().exportResolutionScale == MinLightBakeExportResolutionScale);

    CHECK(resolve(orphan).Error() == ErrorCode::NotFound);
    CHECK(resolve(loop).Error() == ErrorCode::CorruptData);
    CHECK(resolve(profile).Error() == ErrorCode::TypeMismatch);
    CHECK(resolve(ObjectHandle{}).Error() == ErrorCode::InvalidArgument);
}
#endif

} // namespace material_asset_tests_file
