#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"
#include "../Private/CurveThumbnail.h"
#include "../Private/EditorThumbnailsRegistration.h"
#include "../Private/MaterialMaskThumbnail.h"
#include "../Private/SoundThumbnail.h"
#include "../Private/ThumbnailAssetLoad.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <CurveAssets/CurveAssetsModule.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <CurveAssets/VectorCurveAsset.generated.h>
#include <CurveAssets/VectorCurveAsset.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPixelJob.h>
#include <Object/NativeClass.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabAsset.h>
#include <RasterCodec/RasterDecode.h>
#include <TestSupport/Test.h>

// 썸네일 일감의 에셋 로드와 이 모듈의 등록을 시험한다(Docs/Design/RocksStrata 52.6절).
namespace thumbnail_asset_load_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using editor::EditorThumbnailsRegistration;
using editor::MakeCurveThumbnail;
using editor::ShellExtensions;
using editor::ThumbnailAssetLoad;

namespace {

constexpr uint64 LineCurveId = 1;
constexpr uint64 ColorCurveId = 2;
constexpr int32 CurveImageSize = 32;

// 썸네일 일감 하나를 끝까지 돌려 image를 채운다. 로드가 끝나기 전에는 준비되지 않는다.
bool PaintCurveAsset(ManagerRig& rig, uint64 id, TypeId type, raster::RasterImage& image) noexcept {
    auto job = MakeCurveThumbnail({.allocator = rig.env.allocator,
                                   .asset = FixedId(id),
                                   .type = type,
                                   .assets = rig.manager.Get(),
                                   .maxSize = CurveImageSize});
    if (!job) {
        return false;
    }

    IntVec2 size;
    auto waiting = job.Value()->Prepare(size);
    if (!waiting || waiting.Value() || !rig.Settle()) {
        return false;
    }

    auto ready = job.Value()->Prepare(size);
    editor::AssetThumbnailPixelJob* pixels = job.Value()->AsPixelJob();
    if (!ready || !ready.Value() || size != IntVec2(CurveImageSize, CurveImageSize) ||
        pixels == nullptr) {
        return false;
    }

    image.format = raster::PixelFormat::RGBA8;
    image.width = static_cast<uint32>(CurveImageSize);
    image.height = static_cast<uint32>(CurveImageSize);
    const usize bytes = static_cast<usize>(CurveImageSize) * CurveImageSize * 4;
    return image.pixels.TryResize(bytes) && pixels->Paint(image);
}

} // namespace

// 쿠킹한 커브 에셋을 로드해 그린다. 일감을 놓으면 에셋도 놓는다.
TEST(CurveThumbnail_JobPaintsLoadedAsset) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterCurveAssetsTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const TypeId lineType = ObjectTypeIdOf<FloatCurveAsset>();
    const TypeId colorType = ObjectTypeIdOf<ColorCurveAsset>();
    auto linePackage =
        NewPackage(source, source.OwnerAccess(), FixedId(LineCurveId), PackageKind::Cooked);
    auto colorPackage =
        NewPackage(source, source.OwnerAccess(), FixedId(ColorCurveId), PackageKind::Cooked);
    REQUIRE(linePackage);
    REQUIRE(colorPackage);
    const ObjectHandle line =
        Make<FloatCurveAsset>(source, lineType, linePackage.Value().Handle(), "");
    const ObjectHandle color =
        Make<ColorCurveAsset>(source, colorType, colorPackage.Value().Handle(), "");
    REQUIRE(WithBorrow<FloatCurveAsset>(source, line, [](FloatCurveAsset& curve) noexcept {
        return curve.curve.TryAddKey(0.0f, 5.0f).IsOk();
    }));
    REQUIRE(WithBorrow<ColorCurveAsset>(source, color, [](ColorCurveAsset& curve) noexcept {
        return curve.g.TryAddKey(0.0f, 1.0f).IsOk();
    }));
    const Array<uint8> lineFile =
        Write(env.allocator, source, linePackage.Value().Handle(), CookedOptions());
    const Array<uint8> colorFile =
        Write(env.allocator, source, colorPackage.Value().Handle(), CookedOptions());
    REQUIRE(!lineFile.IsEmpty() && !colorFile.IsEmpty());

    ManagerRig rig(env);
    rig.scene.Add(LineCurveId).cookedPackage = lineFile.View();
    rig.scene.Add(ColorCurveId).cookedPackage = colorFile.View();
    REQUIRE(rig.Cook() && rig.Start());
    raster::RasterImage lineImage(env.allocator);
    REQUIRE(PaintCurveAsset(rig, LineCurveId, lineType, lineImage));
    const usize middle = (CurveImageSize / 2 * CurveImageSize + CurveImageSize / 2) * 4;
    CHECK(lineImage.pixels[middle] > 0);
    CHECK(lineImage.pixels[0] == 0);

    raster::RasterImage colorImage(env.allocator);
    REQUIRE(PaintCurveAsset(rig, ColorCurveId, colorType, colorImage));
    CHECK(colorImage.pixels[0] == 0);
    CHECK(colorImage.pixels[1] == 255);

    REQUIRE(rig.Settle());
    CHECK(rig.UnitCount() == 0);
}

TEST(ThumbnailAssetLoad_KeepsAssetWhileAlive) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    rig.scene.Add(1);
    REQUIRE(rig.Cook() && rig.Start());
    {
        ThumbnailAssetLoad load;
        CHECK(load.IsLoaded().Error() == ErrorCode::NotReady);
        REQUIRE(load.Start(env.allocator, *rig.manager, FixedId(1), TestAssetType()));
        CHECK(load.Start(env.allocator, *rig.manager, FixedId(1), TestAssetType()).Error() ==
              ErrorCode::AlreadyExists);
        auto waiting = load.IsLoaded();
        REQUIRE(waiting);
        CHECK(!waiting.Value());

        REQUIRE(rig.Settle());
        auto loaded = load.IsLoaded();
        REQUIRE(loaded);
        CHECK(loaded.Value());
        CHECK(load.Lease().Asset() == FixedId(1));
    }

    REQUIRE(rig.Settle());
    CHECK(rig.UnitCount() == 0);
}

// 로드가 끝나기 전에 부숴도 늦은 알림이 안전하다. 없는 에셋과 다른 타입은 오류다.
TEST(ThumbnailAssetLoad_DropsAndFails) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    rig.scene.Add(1);
    REQUIRE(rig.Cook() && rig.Start());
    {
        ThumbnailAssetLoad dropped;
        REQUIRE(dropped.Start(env.allocator, *rig.manager, FixedId(1), TestAssetType()));
    }

    REQUIRE(rig.Settle());
    CHECK(rig.UnitCount() == 0);

    ThumbnailAssetLoad missing;
    CHECK(missing.Start(env.allocator, *rig.manager, FixedId(2), TestAssetType()).Error() ==
          ErrorCode::NotFound);
    CHECK(missing.IsLoaded().Error() == ErrorCode::NotReady);

    ThumbnailAssetLoad mistyped;
    const TypeId curve = ObjectTypeIdOf<FloatCurveAsset>();
    if (mistyped.Start(env.allocator, *rig.manager, FixedId(1), curve)) {
        REQUIRE(rig.Settle());
        CHECK(!mistyped.IsLoaded());
    }
}

TEST(EditorThumbnails_RegistersTypes) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    EditorThumbnailsRegistration registration;
    const TypeId types[] = {ObjectTypeIdOf<FloatCurveAsset>(), ObjectTypeIdOf<VectorCurveAsset>(),
                            ObjectTypeIdOf<ColorCurveAsset>()};
    REQUIRE(registration.Register(extensions, {}));
    for (const TypeId type : types) {
        const auto* thumbnail = extensions.FindAssetThumbnail(type);
        REQUIRE(thumbnail != nullptr);
        CHECK(thumbnail->version == editor::CurveThumbnailVersion);
    }

    const TypeId sound = ObjectTypeIdOf<SoundClip>();
    const auto* soundThumbnail = extensions.FindAssetThumbnail(sound);
    REQUIRE(soundThumbnail != nullptr);
    CHECK(soundThumbnail->version == editor::SoundThumbnailVersion);

    const TypeId mask = ObjectTypeIdOf<PhysicalMaterialMask>();
    const auto* maskThumbnail = extensions.FindAssetThumbnail(mask);
    REQUIRE(maskThumbnail != nullptr);
    CHECK(maskThumbnail->version == editor::MaterialMaskThumbnailVersion);

    // 스켈레톤과 애니메이션은 대신 놓을 메시를 찾고, Prefab은 Soft로 가리키는 것도 본다.
    const TypeId skeleton = ObjectTypeIdOf<Skeleton>();
    const TypeId clip = ObjectTypeIdOf<AnimationClip>();
    const TypeId prefab = ObjectTypeIdOf<PrefabAsset>();
    const TypeId placed[] = {skeleton, clip, prefab};
    for (const TypeId type : placed) {
        const auto* thumbnail = extensions.FindAssetThumbnail(type);
        REQUIRE(thumbnail != nullptr);
        CHECK(thumbnail->findSubject.IsBound() == (type != prefab));
        CHECK(thumbnail->followsSoftDependencies == (type == prefab));
        // 무대가 없으면 만들지 못한다.
        CHECK(thumbnail->make.Execute({.allocator = allocator, .asset = FixedId(1), .type = type})
                  .Error() == ErrorCode::NotReady);
    }

    CHECK(registration.Register(extensions, {}).Error() == ErrorCode::AlreadyExists);
    EditorThumbnailsRegistration other;
    CHECK(other.Register(extensions, {}).Error() == ErrorCode::AlreadyExists);
    registration.Release();
    for (const TypeId type : types) {
        CHECK(extensions.FindAssetThumbnail(type) == nullptr);
    }

    CHECK(extensions.FindAssetThumbnail(sound) == nullptr);
    CHECK(extensions.FindAssetThumbnail(mask) == nullptr);
    for (const TypeId type : placed) {
        CHECK(extensions.FindAssetThumbnail(type) == nullptr);
    }

    REQUIRE(other.Register(extensions, {}));
    other.Release();

    // 에셋을 로드할 곳이 없으면 만들지 못한다.
    CHECK(MakeCurveThumbnail({.allocator = allocator, .asset = FixedId(1), .type = types[0]})
              .Error() == ErrorCode::NotReady);
}

} // namespace thumbnail_asset_load_tests_file
