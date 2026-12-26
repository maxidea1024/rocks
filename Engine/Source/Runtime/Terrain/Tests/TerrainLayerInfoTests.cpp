// 칠 layer 정의 에셋 시험(Docs/Design/Terrain 12.1절 "에셋·설정", 2.6절 TN2a 세부): UE 기본값,
// 패키지 왕복(에디터·쿠킹 — 쿠킹은 에디터 전용 필드 없음)과 재저장 byte 같음, Validate
// 경계(필드마다 경계 안·밖·NaN), 병합 입력 값 변환(blendGroup 규칙·구멍 표지·대표 에셋 아님), 사용
// 표시 색(고정 기대 byte)과 새 layer info 기본(기본 원본 없음·사본).
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <Core/FileRead.h>
#include <Core/Text/String.h>
#include <Platform/Memory.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/Layers/TerrainLayerInfo.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/TerrainSettings.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks::test::terrain_layer_info_tests_file {

namespace {

// 시험 패키지 id다(layer info·물리 재질·텍스처).
constexpr uint64 LayerInfoPackageId = 0x7a10;
constexpr uint64 MaterialPackageId = 0x7a11;
constexpr uint64 TexturePackageId = 0x7a12;

float FloatNaN() noexcept {
    return platform::BitCast<float>(0x7fc00000u);
}

float FloatInfinity() noexcept {
    return platform::BitCast<float>(0x7f800000u);
}

// 지형 형식을 등록한 에셋 환경과 그 안의 layer info 하나다.
struct LayerInfoRig {
    explicit LayerInfoRig(PackageKind kind = PackageKind::Editor,
                          AssetId id = asset_test::FixedId(LayerInfoPackageId)) noexcept {
        if (!env.Ready() || !RegisterTerrainTypes(env.modules)) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), id, kind);
        if (!made) {
            return;
        }

        package = Move(made.Value());
        handle = asset_test::Make<TerrainLayerInfo>(registry, GeneratedType<TerrainLayerInfo>::Id(),
                                                    package.Handle(), "");
        info = asset_test::Pointer<TerrainLayerInfo>(registry, handle);
    }

    bool Ready() const noexcept {
        return info != nullptr;
    }

    Name Intern(StringView text) noexcept {
        return env.names.TryIntern(text).Value();
    }

    asset_test::AssetEnv env;
    RootRef<Package> package;
    ObjectHandle handle;
    TerrainLayerInfo* info = nullptr;
};

// target Registry에 id 패키지와 그 대표 에셋 T를 만든다(왕복이 import를 이 패키지로 푼다).
template <class T>
ObjectHandle MakeTargetAsset(asset_test::AssetEnv& env, uint64 id, PackageKind kind,
                             RootRef<Package>& package) noexcept {
    ObjectRegistry& target = *env.target;
    auto made = NewPackage(target, target.OwnerAccess(), asset_test::FixedId(id), kind);
    if (!made) {
        return ObjectHandle{};
    }

    package = Move(made.Value());
    return asset_test::Make<T>(target, GeneratedType<T>::Id(), package.Handle(), "");
}

// source Registry에 id 패키지와 그 대표 에셋 T를 만든다(참조 대상).
template <class T>
ObjectHandle MakeSourceAsset(asset_test::AssetEnv& env, uint64 id, PackageKind kind,
                             RootRef<Package>& package) noexcept {
    ObjectRegistry& source = *env.source;
    auto made = NewPackage(source, source.OwnerAccess(), asset_test::FixedId(id), kind);
    if (!made) {
        return ObjectHandle{};
    }

    package = Move(made.Value());
    return asset_test::Make<T>(source, GeneratedType<T>::Id(), package.Handle(), "");
}

// 모든 필드를 기본이 아닌 값으로 채운다(참조는 source의 두 에셋).
bool FillAllFields(LayerInfoRig& rig, ObjectHandle material, ObjectHandle texture) noexcept {
    ObjectRegistry& registry = *rig.env.source;
    const Name layerName = rig.Intern("Grass");
    const Name group = rig.Intern("Ground");
    return asset_test::WithBorrow<TerrainLayerInfo>(
        registry, rig.handle, [&](TerrainLayerInfo& value) noexcept {
            if (!registry.SetReference(registry.OwnerAccess(), rig.handle, value.physicalMaterial,
                                       material)) {
                return false;
            }

#if ROCKS_WITH_EDITOR_DATA
            if (!registry.SetReference(registry.OwnerAccess(), rig.handle,
                                       value.splineFalloffModulationTexture, texture)) {
                return false;
            }

            value.minimumCollisionRelevanceWeight = 0.25f;
            value.splineFalloffModulationColorMask = TerrainSplineModulationColorMask::Blue;
            value.splineFalloffModulationTiling = 2.5f;
            value.splineFalloffModulationBias = 0.125f;
            value.splineFalloffModulationScale = 3.0f;
#else
            (void)texture;
#endif
            value.layerName = layerName;
            value.hardness = 0.75f;
            value.layerUsageDebugColor = LinearColor(0.25f, 0.5f, 0.75f, 1.0f);
            value.blendMethod = TerrainLayerBlendMethod::PremultipliedAlphaBlending;
            value.blendGroup = group;
            return true;
        });
}

// 저장소 Engine 폴더 아래 relative 파일을 읽는다(시험 소스 위치 기준 — Engine/Source/Runtime/
// Terrain/Tests에서 네 단계 위, 1 MiB 안).
bool ReadEngineContentFile(StringView relative, Allocator& allocator, Array<uint8>& out) noexcept {
    // 파일 이름과 디렉터리 넷(Tests·Terrain·Runtime·Source)을 걷어 낸다. __FILE__가 뿌리 기준
    // 상대 경로면(-fmacro-prefix-map) 앞부분이 "Engine/"이 된다(작업 디렉터리 = 저장소 뿌리).
    constexpr uint32 LevelsBelowEngine = 5;
    constexpr uint64 MaxEngineFileBytes = 1024u * 1024u;
    const StringView source(__FILE__);
    usize cut = source.ByteCount();
    for (uint32 level = 0; level < LevelsBelowEngine && cut > 0; ++level) {
        --cut;
        while (cut > 0 && source.Data()[cut - 1] != '/' && source.Data()[cut - 1] != '\\') {
            --cut;
        }
    }

    String path(allocator);
    bool existed = false;
    return path.TryAssign(StringView(source.Data(), cut)).IsOk() &&
           path.TryAppend(relative).IsOk() &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxEngineFileBytes, out,
                         existed)
               .IsOk() &&
           existed;
}

// target에 읽은 layer info 패키지다(roots가 살려 둔다).
struct LoadedLayerInfo {
    RootRef<Object> roots[1];
    ObjectHandle packages[1];
    TerrainLayerInfo* info = nullptr;
};

// rig 패키지(참조 없음)를 에디터 패키지로 쓰고 target에 읽어 대표 layer info를 out에 둔다.
bool LoadRepresentative(LayerInfoRig& rig, LoadedLayerInfo& out) noexcept {
    ObjectRegistry& source = *rig.env.source;
    const Array<uint8> bytes = asset_test::Write(rig.env.allocator, source, rig.package.Handle(),
                                                 asset_test::EditorOptions());
    if (bytes.IsEmpty()) {
        return false;
    }

    Array<uint8> files[1] = {asset_test::Copy(rig.env.allocator, bytes.View())};
    if (!asset_test::LoadAll(rig.env, *rig.env.target, files, PackageKind::Editor, nullptr,
                             out.roots, out.packages)) {
        return false;
    }

    ObjectRegistry& target = *rig.env.target;
    auto found = target.FindObject(target.OwnerAccess(), out.packages[0], StringView());
    if (!found) {
        return false;
    }

    out.info = asset_test::Pointer<TerrainLayerInfo>(target, found.Value());
    return out.info != nullptr;
}

// 왕복 하나: 쓰고, 참조 대상을 target에 만들어 import를 잇고, 읽고, 다시 써서 같은 byte인지 본다.
void CheckRoundTrip(PackageKind kind) noexcept {
    LayerInfoRig rig(kind);
    REQUIRE(rig.Ready());
    RootRef<Package> materialPackage;
    RootRef<Package> texturePackage;
    const ObjectHandle material =
        MakeSourceAsset<PhysicalMaterial>(rig.env, MaterialPackageId, kind, materialPackage);
    const ObjectHandle texture =
        MakeSourceAsset<Texture2D>(rig.env, TexturePackageId, kind, texturePackage);
    REQUIRE(!material.IsNull() && !texture.IsNull());
    REQUIRE(FillAllFields(rig, material, texture));

    const PackageWriteOptions options =
        kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
    ObjectRegistry& source = *rig.env.source;
    const Array<uint8> first =
        asset_test::Write(rig.env.allocator, source, rig.package.Handle(), options);
    REQUIRE(!first.IsEmpty());
    const Array<uint8> again =
        asset_test::Write(rig.env.allocator, source, rig.package.Handle(), options);
    CHECK(asset_test::SameBytes(first.View(), again.View()));

    RootRef<Package> loadedMaterialPackage;
    RootRef<Package> loadedTexturePackage;
    const ObjectHandle loadedMaterial =
        MakeTargetAsset<PhysicalMaterial>(rig.env, MaterialPackageId, kind, loadedMaterialPackage);
    const ObjectHandle loadedTexture =
        MakeTargetAsset<Texture2D>(rig.env, TexturePackageId, kind, loadedTexturePackage);
    REQUIRE(!loadedMaterial.IsNull() && !loadedTexture.IsNull());
    asset_test::TestResolver resolver;
    resolver.Add(asset_test::FixedId(MaterialPackageId), loadedMaterialPackage.Handle());
    resolver.Add(asset_test::FixedId(TexturePackageId), loadedTexturePackage.Handle());

    Array<uint8> files[1] = {asset_test::Copy(rig.env.allocator, first.View())};
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    REQUIRE(asset_test::LoadAll(rig.env, *rig.env.target, files, kind, &resolver, roots, handles));
    ObjectRegistry& target = *rig.env.target;
    auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const TerrainLayerInfo* loaded = asset_test::Pointer<TerrainLayerInfo>(target, found.Value());
    REQUIRE(loaded != nullptr);
    CHECK(loaded->Id() == asset_test::FixedId(LayerInfoPackageId));
    CHECK(loaded->layerName == rig.Intern("Grass"));
    CHECK(loaded->physicalMaterial.Handle() == loadedMaterial);
    CHECK(loaded->hardness == 0.75f);
    CHECK(loaded->layerUsageDebugColor == LinearColor(0.25f, 0.5f, 0.75f, 1.0f));
    CHECK(loaded->blendMethod == TerrainLayerBlendMethod::PremultipliedAlphaBlending);
    CHECK(loaded->blendGroup == rig.Intern("Ground"));
#if ROCKS_WITH_EDITOR_DATA
    if (kind == PackageKind::Editor) {
        CHECK(loaded->splineFalloffModulationTexture.Handle() == loadedTexture);
        CHECK(loaded->minimumCollisionRelevanceWeight == 0.25f);
        CHECK(loaded->splineFalloffModulationColorMask == TerrainSplineModulationColorMask::Blue);
        CHECK(loaded->splineFalloffModulationTiling == 2.5f);
        CHECK(loaded->splineFalloffModulationBias == 0.125f);
        CHECK(loaded->splineFalloffModulationScale == 3.0f);
    } else {
        // 쿠킹 패키지에는 에디터 전용 필드가 없다(읽으면 기본값).
        CHECK(loaded->splineFalloffModulationTexture.Handle().IsNull());
        CHECK(loaded->minimumCollisionRelevanceWeight == 0.0f);
        CHECK(loaded->splineFalloffModulationColorMask == TerrainSplineModulationColorMask::Red);
        CHECK(loaded->splineFalloffModulationTiling == 1.0f);
        CHECK(loaded->splineFalloffModulationBias == 0.5f);
        CHECK(loaded->splineFalloffModulationScale == 1.0f);
    }
#endif

    auto contents =
        ReadPackage(rig.env.allocator, first.View(), asset_test::LoadOptions(kind).read);
    REQUIRE(contents);
    const Array<uint8> resaved =
        asset_test::ResaveAsRead(rig.env.allocator, target, handles[0], contents.Value());
    CHECK(asset_test::SameBytes(first.View(), resaved.View()));
}

} // namespace

// UE ULandscapeLayerInfoObject 기본값(LandscapeLayerInfoObject.h:64–113·259–263 — 템플릿 값)이다.
TEST(Terrain_LayerInfoDefaultsMatchUe) {
    LayerInfoRig rig;
    REQUIRE(rig.Ready());
    const TerrainLayerInfo& info = *rig.info;
    CHECK(info.layerName == Name());
    CHECK(info.physicalMaterial.Handle().IsNull());
    CHECK(info.hardness == 0.0f);
    CHECK(info.layerUsageDebugColor == LinearColor(0.0f, 0.0f, 0.0f, 0.0f));
    CHECK(info.blendMethod == TerrainLayerBlendMethod::None);
    CHECK(info.blendGroup == Name());
#if ROCKS_WITH_EDITOR_DATA
    CHECK(info.minimumCollisionRelevanceWeight == 0.0f);
    CHECK(info.splineFalloffModulationTexture.Handle().IsNull());
    CHECK(info.splineFalloffModulationColorMask == TerrainSplineModulationColorMask::Red);
    CHECK(info.splineFalloffModulationTiling == 1.0f);
    CHECK(info.splineFalloffModulationBias == 0.5f);
    CHECK(info.splineFalloffModulationScale == 1.0f);
#endif
    CHECK(info.Validate());
}

TEST(Terrain_LayerInfoPackageRoundTripEditor) {
    CheckRoundTrip(PackageKind::Editor);
}

TEST(Terrain_LayerInfoPackageRoundTripCooked) {
    CheckRoundTrip(PackageKind::Cooked);
}

// Validate 경계: 필드마다 경계 값은 받고, 경계 밖·NaN·무한은 InvalidArgument로 거부한다.
TEST(Terrain_LayerInfoValidateBounds) {
    LayerInfoRig rig;
    REQUIRE(rig.Ready());
    TerrainLayerInfo& info = *rig.info;
    const auto rejected = [&]() noexcept {
        auto valid = info.Validate();
        return !valid && valid.Error() == ErrorCode::InvalidArgument;
    };

    const float unitInside[] = {0.0f, 0.5f, 1.0f};
    const float unitOutside[] = {-0.0001f, 1.0001f, FloatNaN(), FloatInfinity()};
    for (float value : unitInside) {
        info.hardness = value;
        CHECK(info.Validate());
    }

    for (float value : unitOutside) {
        info.hardness = value;
        CHECK(rejected());
    }

    info.hardness = 0.0f;
    info.blendMethod = static_cast<TerrainLayerBlendMethod>(3);
    CHECK(rejected());
    info.blendMethod = TerrainLayerBlendMethod::PremultipliedAlphaBlending;
    CHECK(info.Validate());

#if ROCKS_WITH_EDITOR_DATA
    for (float value : unitInside) {
        info.minimumCollisionRelevanceWeight = value;
        CHECK(info.Validate());
    }

    for (float value : unitOutside) {
        info.minimumCollisionRelevanceWeight = value;
        CHECK(rejected());
    }

    info.minimumCollisionRelevanceWeight = 0.0f;
    info.splineFalloffModulationTiling = 0.01f;
    CHECK(info.Validate());
    const float tilingOutside[] = {0.0099f, 0.0f, FloatNaN(), FloatInfinity()};
    for (float value : tilingOutside) {
        info.splineFalloffModulationTiling = value;
        CHECK(rejected());
    }

    info.splineFalloffModulationTiling = 1.0f;
    const float nonNegativeOutside[] = {-0.0001f, FloatNaN(), FloatInfinity()};
    info.splineFalloffModulationBias = 0.0f;
    info.splineFalloffModulationScale = 0.0f;
    CHECK(info.Validate());
    for (float value : nonNegativeOutside) {
        info.splineFalloffModulationBias = value;
        CHECK(rejected());
    }

    info.splineFalloffModulationBias = 0.5f;
    for (float value : nonNegativeOutside) {
        info.splineFalloffModulationScale = value;
        CHECK(rejected());
    }

    info.splineFalloffModulationScale = 1.0f;
    info.splineFalloffModulationColorMask = static_cast<TerrainSplineModulationColorMask>(4);
    CHECK(rejected());
    info.splineFalloffModulationColorMask = TerrainSplineModulationColorMask::Alpha;
    CHECK(info.Validate());
#endif
}

// 병합 입력 값: blendGroup은 PremultipliedAlphaBlending일 때만 옮기고(UE GetBlendGroup), 구멍
// 표지는 구멍 layer 엔진 에셋 id일 때만이다. 범위 밖이거나 대표 에셋이 아니면 out을 바꾸지 않는다.
// 대표 에셋의 Id는 로드가 채우므로 쓰고 읽은 객체로 본다.
TEST(Terrain_LayerInfoMakePaintLayerBlend) {
    LayerInfoRig rig;
    REQUIRE(rig.Ready());
    const Name group = rig.Intern("Rocks");
    rig.info->blendGroup = group;
    const Name layerName = rig.Intern("Gravel");
    rig.info->layerName = layerName;
    ObjectRegistry& source = *rig.env.source;
    // 대표 에셋이 아닌 layer info(대표 에셋 아래 하위 객체 — Id가 null)다.
    const ObjectHandle extra = asset_test::Make<TerrainLayerInfo>(
        source, GeneratedType<TerrainLayerInfo>::Id(), rig.handle, "Extra");
    REQUIRE(!extra.IsNull());
    LoadedLayerInfo loaded;
    REQUIRE(LoadRepresentative(rig, loaded));
    TerrainLayerInfo& info = *loaded.info;

    const TerrainLayerBlendMethod methods[] = {TerrainLayerBlendMethod::None,
                                               TerrainLayerBlendMethod::FinalWeightBlending,
                                               TerrainLayerBlendMethod::PremultipliedAlphaBlending};
    for (TerrainLayerBlendMethod method : methods) {
        info.blendMethod = method;
        TerrainPaintLayerBlend blend;
        REQUIRE(info.MakePaintLayerBlend(blend));
        CHECK(blend.layerInfo == asset_test::FixedId(LayerInfoPackageId));
        CHECK(blend.blendMethod == method);
        CHECK(blend.layerName == layerName);
        CHECK(blend.blendGroup ==
              (method == TerrainLayerBlendMethod::PremultipliedAlphaBlending ? group : Name()));
        CHECK(!blend.hole);
    }

    // 범위 밖이면 out 불변이다.
    TerrainPaintLayerBlend untouched;
    untouched.blendMethod = TerrainLayerBlendMethod::FinalWeightBlending;
    info.hardness = 2.0f;
    auto rejected = info.MakePaintLayerBlend(untouched);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(untouched.layerInfo.IsNull() &&
          untouched.blendMethod == TerrainLayerBlendMethod::FinalWeightBlending);
    info.hardness = 0.0f;

    // 대표 에셋이 아니면 id가 없어 거부한다.
    const TerrainLayerInfo* extraInfo = asset_test::Pointer<TerrainLayerInfo>(source, extra);
    REQUIRE(extraInfo != nullptr);
    TerrainPaintLayerBlend noId;
    auto missing = extraInfo->MakePaintLayerBlend(noId);
    CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);
    CHECK(noId.layerInfo.IsNull());

    // 구멍 layer 엔진 에셋 id면 hole이 참이고 layer 사이 섞기에서 빠진다.
    LayerInfoRig hole(PackageKind::Editor, EngineTerrainHoleLayerId);
    REQUIRE(hole.Ready());
    hole.info->blendMethod = TerrainLayerBlendMethod::FinalWeightBlending;
    LoadedLayerInfo loadedHole;
    REQUIRE(LoadRepresentative(hole, loadedHole));
    TerrainPaintLayerBlend holeBlend;
    REQUIRE(loadedHole.info->MakePaintLayerBlend(holeBlend));
    CHECK(holeBlend.layerInfo == EngineTerrainHoleLayerId);
    CHECK(holeBlend.hole);
    CHECK(!holeBlend.IsFinalWeightBlended() && !holeBlend.IsPremultipliedAlphaBlended());
}

// 사용 표시 색: 경로 UTF-8의 BLAKE3 앞 세 byte / 255, alpha 1(UE GenerateLayerUsageDebugColor
// 규칙). 기대 byte는 BLAKE3 참조 구현(Python blake3)으로 미리 구한 값이다 — 해시 알고리즘이 바뀌면
// 새 layer info의 색이 바뀌므로 이 시험이 알린다.
TEST(Terrain_LayerInfoUsageDebugColor) {
    const LinearColor grass(238.0f / 255.0f, 134.0f / 255.0f, 185.0f / 255.0f, 1.0f);
    const LinearColor rock(251.0f / 255.0f, 160.0f / 255.0f, 162.0f / 255.0f, 1.0f);
    CHECK(TerrainLayerInfo::MakeUsageDebugColor("/Game/Terrain/Grass_LayerInfo") == grass);
    CHECK(TerrainLayerInfo::MakeUsageDebugColor("/Game/Terrain/Rock_LayerInfo") == rock);
}

// 새 layer info 기본(UE CreateTargetLayerInfo — LandscapeUtils.cpp:313–326): 기본 원본이 없으면
// 경로 색과 설정의 섞기 방식, 사본이면 색만 새 경로 색이고 섞기 방식·묶음은 사본 값이다.
TEST(Terrain_LayerInfoNewDefaults) {
    const StringView grassPath = "/Game/Terrain/Grass_LayerInfo";
    const StringView copyPath = "/Game/Terrain/Copy_LayerInfo";
    const LinearColor copyColor(171.0f / 255.0f, 21.0f / 255.0f, 213.0f / 255.0f, 1.0f);

    LayerInfoRig rig;
    REQUIRE(rig.Ready());
    TerrainSettings settings(rig.env.allocator);
    settings.targetLayerDefaultBlendMethod = TerrainLayerBlendMethod::FinalWeightBlending;
    rig.info->ApplyNewLayerInfoDefaults(settings, grassPath);
    CHECK(rig.info->layerUsageDebugColor == TerrainLayerInfo::MakeUsageDebugColor(grassPath));
    CHECK(rig.info->blendMethod == TerrainLayerBlendMethod::FinalWeightBlending);

    // 사본: 기본 원본의 값(Premultiplied·묶음·원본 색)을 가진 layer info에 색만 다시 만든다.
    const Name group = rig.env.names.TryIntern("Ground").Value();
    rig.info->blendMethod = TerrainLayerBlendMethod::PremultipliedAlphaBlending;
    rig.info->blendGroup = group;
    rig.info->hardness = 0.75f;
    rig.info->ApplyCopiedLayerInfoDefaults(copyPath);
    CHECK(rig.info->layerUsageDebugColor == copyColor);
    CHECK(rig.info->blendMethod == TerrainLayerBlendMethod::PremultipliedAlphaBlending);
    CHECK(rig.info->blendGroup == group);
    CHECK(rig.info->hardness == 0.75f);
}

// 구멍 layer 엔진 콘텐츠(2.6절 TN2a 세부): 저장소 패키지 Engine/Content/Terrain/HoleLayer.rasset의
// id가 고정 상수와 같고, 대표 에셋이 이름 Hole인 TerrainLayerInfo이며 나머지는 기본값이다. 병합
// 입력 값은 구멍 표지를 갖는다. EngineContent.json5의 requiredAssets에는 없다(지형 없는 게임에 들지
// 않게).
TEST(Terrain_HoleLayerEngineAsset) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterTerrainTypes(env.modules));
    Array<uint8> bytes(env.allocator);
    REQUIRE(ReadEngineContentFile("Content/Terrain/HoleLayer.rasset", env.allocator, bytes));
    Array<uint8> files[1] = {Move(bytes)};
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    REQUIRE(
        asset_test::LoadAll(env, *env.target, files, PackageKind::Editor, nullptr, roots, handles));
    ObjectRegistry& target = *env.target;
    auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const TerrainLayerInfo* hole = asset_test::Pointer<TerrainLayerInfo>(target, found.Value());
    REQUIRE(hole != nullptr);
    CHECK(hole->Id() == EngineTerrainHoleLayerId);
    CHECK(hole->layerName == env.names.TryIntern(EngineTerrainHoleLayerName).Value());
    CHECK(hole->physicalMaterial.Handle().IsNull());
    CHECK(hole->hardness == 0.0f);
    CHECK(hole->layerUsageDebugColor == LinearColor(0.0f, 0.0f, 0.0f, 0.0f));
    CHECK(hole->blendMethod == TerrainLayerBlendMethod::None);
    CHECK(hole->blendGroup == Name());
#if ROCKS_WITH_EDITOR_DATA
    CHECK(hole->minimumCollisionRelevanceWeight == 0.0f);
    CHECK(hole->splineFalloffModulationTexture.Handle().IsNull());
    CHECK(hole->splineFalloffModulationColorMask == TerrainSplineModulationColorMask::Red);
    CHECK(hole->splineFalloffModulationTiling == 1.0f);
    CHECK(hole->splineFalloffModulationBias == 0.5f);
    CHECK(hole->splineFalloffModulationScale == 1.0f);
#endif
    TerrainPaintLayerBlend blend;
    REQUIRE(hole->MakePaintLayerBlend(blend));
    CHECK(blend.hole && blend.layerInfo == EngineTerrainHoleLayerId);

    Array<uint8> content(env.allocator);
    REQUIRE(ReadEngineContentFile("Config/EngineContent.json5", env.allocator, content));
    const StringView text(reinterpret_cast<const char*>(content.Data()), content.Size());
    CHECK(!text.Contains("/Engine/Terrain/HoleLayer"));
    CHECK(!text.Contains("81dfd10d-56ef-4e83-8afb-c6449c6562de"));
}

} // namespace rocks::test::terrain_layer_info_tests_file
