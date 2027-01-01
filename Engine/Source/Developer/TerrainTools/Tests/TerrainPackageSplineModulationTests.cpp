// 에디터 패키지로 답하는 spline 감쇠 변조 시험이다(Docs/Design/Terrain 8.12.3절 — 에디터 데이터
// 빌드): 고른 channel의 선형 값과 layer info의 값, 변조가 없는 layer, 없는 channel, 잃은 텍스처,
// 다른 클래스, 색인에 없는 id, 텍스처가 바뀐 뒤 다시 읽기. 편집 World의 소스와 같은 코드가 읽으므로
// 콘솔 변수와 저장된 텍스처의 바뀜은 TerrainEditor의 시험이 본다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/ObjectAccessContext.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/TerrainModule.h>
#include <TerrainTools/Spline/TerrainPackageSplineModulation.h>
#include <TerrainTools/Spline/TerrainSplineModulation.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks::test::terrain_package_spline_modulation_tests_file {

namespace {

using asset_test::AssetEnv;
using asset_test::FixedId;

constexpr uint64 ModulationColorId = 0x7b30;
constexpr uint64 ModulationGrayId = 0x7b31;
// 파일이 없는 텍스처다.
constexpr uint64 ModulationLostId = 0x7b32;
constexpr uint64 ModulationGreenLayerId = 0x7b33;
constexpr uint64 ModulationPlainLayerId = 0x7b34;
constexpr uint64 ModulationWrongChannelLayerId = 0x7b35;
constexpr uint64 ModulationLostLayerId = 0x7b36;
constexpr uint64 ModulationMissingId = 0x7b37;
constexpr float ModulationTiling = 2.0f;
constexpr float ModulationBias = 0.25f;
constexpr float ModulationScale = 3.0f;
constexpr float ModulationTolerance = 1.0e-4f;
constexpr uint32 ModulationWidth = 2;
constexpr uint8 ModulationColors[] = {51, 102, 153, 204, 255, 0, 128, 64};
constexpr uint8 ModulationGrays[] = {51, 102};

// 텍스처와 layer info의 패키지 파일, 그것을 여는 패키지 집합이다.
struct ModulationScene {
    ModulationScene() noexcept
        : project(env.allocator), set(env.allocator, editor_set_test::Config(env, project)),
          packages(env.allocator) {
        ready = env.Ready() && RegisterTextureTypes(env.modules).IsOk() &&
                RegisterTerrainTypes(env.modules).IsOk() && WriteAssets() && project.Rebuild() &&
                set.Initialize().IsOk();
    }

    ObjectRegistry& Source() noexcept {
        return *env.source;
    }

    template <class Asset>
    ObjectHandle Make(uint64 id) noexcept {
        auto made = NewPackage(Source(), Source().OwnerAccess(), FixedId(id), PackageKind::Editor);
        if (!made || !packages.TryPushBack(Move(made.Value()))) {
            return ObjectHandle{};
        }

        return asset_test::Make<Asset>(Source(), GeneratedType<Asset>::Id(),
                                       packages.Last().Handle(), "");
    }

    // 마지막에 만든 패키지를 파일로 쓴다.
    bool Write(StringView file, PackageBulkSource* bulk) noexcept {
        PackageWriteOptions options = asset_test::EditorOptions();
        options.bulkSource = bulk;
        const Array<uint8> bytes =
            asset_test::Write(env.allocator, Source(), packages.Last().Handle(), options);
        return !bytes.IsEmpty() && project.files.AddFile(file, bytes.View());
    }

    // file이 비면 객체만 만든다.
    ObjectHandle AddTexture(StringView file, uint64 id, TextureSourceFormat format,
                            Span<const uint8> texels) noexcept {
        const ObjectHandle texture = Make<Texture2D>(id);
        MemoryBulkSource bulk(env.allocator);
        auto stored = bulk.AddCopy(texels);
        const bool filled =
            !texture.IsNull() && stored &&
            asset_test::WithBorrow<Texture2D>(Source(), texture, [&](Texture2D& value) noexcept {
                value.srgb = 0;
                value.source.format = format;
                value.source.sizeX = ModulationWidth;
                value.source.sizeY = 1;
                value.source.numSlices = 1;
                value.source.bulk = stored.Value();
                return true;
            });
        return filled && (file.IsEmpty() || Write(file, &bulk)) ? texture : ObjectHandle{};
    }

    bool AddLayer(StringView file, uint64 id, ObjectHandle texture,
                  TerrainSplineModulationColorMask channel) noexcept {
        const ObjectHandle layer = Make<TerrainLayerInfo>(id);
        const bool filled =
            !layer.IsNull() &&
            asset_test::WithBorrow<TerrainLayerInfo>(
                Source(), layer, [&](TerrainLayerInfo& value) noexcept {
                    value.splineFalloffModulationColorMask = channel;
                    value.splineFalloffModulationTiling = ModulationTiling;
                    value.splineFalloffModulationBias = ModulationBias;
                    value.splineFalloffModulationScale = ModulationScale;
                    return texture.IsNull() ||
                           Source()
                               .SetReference(Source().OwnerAccess(), layer,
                                             value.splineFalloffModulationTexture, texture)
                               .IsOk();
                });
        return filled && Write(file, nullptr);
    }

    bool WriteAssets() noexcept {
        using Channel = TerrainSplineModulationColorMask;
        const ObjectHandle color = AddTexture("Color.rasset", ModulationColorId,
                                              TextureSourceFormat::RGBA8, ModulationColors);
        const ObjectHandle gray =
            AddTexture("Gray.rasset", ModulationGrayId, TextureSourceFormat::G8, ModulationGrays);
        const ObjectHandle lost =
            AddTexture({}, ModulationLostId, TextureSourceFormat::G8, ModulationGrays);
        return !color.IsNull() && !gray.IsNull() && !lost.IsNull() &&
               AddLayer("Green.rasset", ModulationGreenLayerId, color, Channel::Green) &&
               AddLayer("Plain.rasset", ModulationPlainLayerId, ObjectHandle{}, Channel::Red) &&
               AddLayer("Wrong.rasset", ModulationWrongChannelLayerId, gray, Channel::Green) &&
               AddLayer("Lost.rasset", ModulationLostLayerId, lost, Channel::Red);
    }

    AssetEnv env;
    editor_set_test::Project project;
    EditorPackageSet set;
    Array<RootRef<Package>> packages;
    bool ready = false;
};

bool IsGreen(const Result<const TerrainSplineModulation*>& found) noexcept {
    const auto isNear = [](float value, uint8 texel) noexcept {
        return math::Abs(value - static_cast<float>(texel) / 255.0f) <= ModulationTolerance;
    };
    if (!found || found.Value() == nullptr || !found.Value()->IsValid()) {
        return false;
    }

    const TerrainSplineModulation& modulation = *found.Value();
    return modulation.size == IntVec2(static_cast<int32>(ModulationWidth), 1) &&
           isNear(modulation.samples[0], ModulationColors[1]) &&
           isNear(modulation.samples[1], ModulationColors[5]) &&
           modulation.tiling == ModulationTiling && modulation.bias == ModulationBias &&
           modulation.scale == ModulationScale;
}

} // namespace

TEST(TerrainTools_PackageSplineModulationReadsAssets) {
    ModulationScene scene;
    REQUIRE(scene.ready);
    TerrainPackageSplineModulation modulation(scene.set);
    {
        // World의 콜백 안처럼 다른 Registry의 접근 범위에서 부른다.
        ObjectAccessScope scope(scene.Source().OwnerAccess());
        CHECK(IsGreen(modulation.Find(FixedId(ModulationGreenLayerId))));
    }

    auto plain = modulation.Find(FixedId(ModulationPlainLayerId));
    REQUIRE(plain);
    CHECK(plain.Value() == nullptr);

    // 쥔 텍스처의 바뀜만 알리고, 다음에 다시 읽는다.
    const AssetId gray[] = {FixedId(ModulationGrayId)};
    const AssetId color[] = {FixedId(ModulationColorId)};
    CHECK(!modulation.PackagesChanged(gray) && modulation.PackagesChanged(color));
    CHECK(IsGreen(modulation.Find(FixedId(ModulationGreenLayerId))));
}

// 읽지 못한 것을 "변조 없음"으로 답하지 않는다.
TEST(TerrainTools_PackageSplineModulationReportsFailures) {
    ModulationScene scene;
    REQUIRE(scene.ready);
    TerrainPackageSplineModulation modulation(scene.set);
    const auto errorOf = [&](uint64 id) noexcept { return modulation.Find(FixedId(id)).Error(); };
    CHECK(errorOf(ModulationWrongChannelLayerId) == ErrorCode::Unsupported);
    CHECK(errorOf(ModulationLostLayerId) == ErrorCode::NotFound);
    CHECK(errorOf(ModulationColorId) == ErrorCode::InvalidArgument);
    CHECK(errorOf(ModulationMissingId) == ErrorCode::NotFound);
    CHECK(IsGreen(modulation.Find(FixedId(ModulationGreenLayerId))));
}

} // namespace rocks::test::terrain_package_spline_modulation_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
