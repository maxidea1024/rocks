#include <Base/InitializerList.h>
#include <StaticLightingWorld/VolumeLightmapLoad.h>
#include "LevelLightingRegistryFixture.h"

// 볼륨 라이트맵 byte 읽기의 시험이다(Docs/Design/Ignis 14.6.8절): 패키지 안과 sidecar, 진행 중
// 취소, 읽기 실패, 등록부 항목이 사라진 뒤의 수명.
using namespace rocks;
namespace volume_lightmap_load_tests {

using namespace rocks::lighting_registry_test;

using LoadState = VolumeLightmapLoad::State;

// 벽돌이 있는 자기 몫 볼륨을 가진 주 Level을 편입한 장면이다.
struct VolumeScene {
    explicit VolumeScene(AssetEnv& env) noexcept : io(env.allocator), scene(env) {
    }

    bool Begin(bool isStreamed) noexcept {
        if (!scene.MakeAuthor()) {
            return false;
        }

        LitSpec spec = SpecOf(LitAId, 1, true);
        spec.hasVolumeBricks = true;
        spec.isVolumeStreamed = isStreamed;
        scene.streamedIo = &io;
        const AuthoredLevel source = scene.Author(true);
        if (!scene.Cook(Span<const LitSpec>(&spec, 1)) || !scene.MakeWorld(true)) {
            return false;
        }

        level = scene.Adopt(source, LitAId, {}, true);
        return !level.IsNull() && scene.rig.Settle() && scene.registry->IsRegistered(level);
    }

    Result<SharedPtr<VolumeLightmapLoad>> Start(ObjectHandle of) noexcept {
        return VolumeLightmapLoad::Start(allocator, *scene.registry->Manager(),
                                         scene.registry->FindVolume(of));
    }

    SystemAllocator allocator;
    asset_test::GateStreamedIo io;
    RegistryScene scene;
    ObjectHandle level;
};

bool HasPattern(Span<const uint8> bytes, uint8 seed, usize count) noexcept {
    if (bytes.Size() != count) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        if (bytes[index] != LitVolumeByte(seed, index)) {
            return false;
        }
    }

    return true;
}

// 층마다 자기 byte와 형식을 갖는지다(RegistryScene::FillVolume의 순서).
void CheckLayers(const VolumeLightmapView& view, uint8 seed) noexcept {
    constexpr usize ColorBytes = LitVolumeTexels * 4;
    CHECK(view.ambientVector.format == graphics::PixelFormat::RG11B10Ufloat);
    CHECK(HasPattern(view.ambientVector.texels, seed++, ColorBytes));
    for (const VolumeLightmapLayerView& layer : view.shCoefficients) {
        CHECK(layer.format == graphics::PixelFormat::BGRA8Unorm);
        CHECK(HasPattern(layer.texels, seed++, ColorBytes));
    }

    CHECK(HasPattern(view.skyBentNormal.texels, seed++, ColorBytes));
    CHECK(view.directionalLightShadowing.format == graphics::PixelFormat::R8Unorm);
    CHECK(HasPattern(view.directionalLightShadowing.texels, seed, LitVolumeTexels));
}

// 패키지 안 byte는 바로 준비되고, 등록부에서 자료가 내려가도 읽을 수 있다. 조각은 색인 대신 자리를
// 갖는다.
TEST(StaticLightingWorld_VolumeLoadBorrowsResidentBytes) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    VolumeScene volumes(env);
    REQUIRE(volumes.Begin(false));
    const AuthoredLevel body = volumes.scene.Author(false);
    const ObjectHandle instance = volumes.scene.Adopt(body, 0, LitInstanceGuid);
    REQUIRE(!instance.IsNull());

    auto base = volumes.Start(volumes.level);
    auto part = volumes.Start(instance);
    REQUIRE((base && part));
    CHECK(base.Value()->Poll() == LoadState::Ready);
    CHECK(part.Value()->Poll() == LoadState::Ready);
    CHECK(volumes.io.held.IsEmpty());

    REQUIRE(volumes.scene.world->SetLevelLightingData(volumes.level, AssetId{}));
    REQUIRE(volumes.scene.rig.Settle());
    CHECK(!volumes.scene.registry->FindVolume(volumes.level).IsFound());
    const VolumeLightmapView view = base.Value()->View();
    CHECK(view.bounds.min.x == LitOwnVolumeMark);
    CHECK((view.indirectionDimensions == LitVolumeCells));
    CHECK((view.brickDataDimensions == LitVolumeBricks && view.brickSize == LitVolumeBrickSize));
    CheckLayers(view, LitOwnVolumeSeed);
    CHECK(view.indirection.Size() == LitVolumeIndirectionBytes);
    CHECK(base.Value()->SubLevelBrickPositions().IsEmpty());

    CheckLayers(part.Value()->View(), LitInstanceVolumeSeed);
    CHECK(part.Value()->View().indirection.IsEmpty());
    REQUIRE(part.Value()->SubLevelBrickPositions().Size() == 1u);
    CHECK((part.Value()->SubLevelBrickPositions()[0] == LitPartCell));

    CHECK(VolumeLightmapLoad::Start(volumes.allocator, *volumes.scene.registry->Manager(), {})
              .Error() == ErrorCode::InvalidArgument);
}

// sidecar의 byte는 읽기가 모두 끝난 뒤에 준비된다.
TEST(StaticLightingWorld_VolumeLoadReadsSidecar) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    VolumeScene volumes(env);
    REQUIRE(volumes.Begin(true));
    volumes.io.hold = true;
    auto load = volumes.Start(volumes.level);
    REQUIRE(load);
    CHECK(load.Value()->Poll() == LoadState::Loading);
    REQUIRE(!volumes.io.held.IsEmpty());
    volumes.io.CompleteFirst();
    volumes.scene.rig.worker.RunAll();
    CHECK(load.Value()->Poll() == LoadState::Loading);

    volumes.scene.CompleteStreamedReads();
    REQUIRE(load.Value()->Poll() == LoadState::Ready);
    CheckLayers(load.Value()->View(), LitOwnVolumeSeed);
    CHECK(load.Value()->View().indirection.Size() == LitVolumeIndirectionBytes);
}

// 진행 중에 취소하고 놓아도 된다. 남은 읽기가 끝날 때 사라진다.
TEST(StaticLightingWorld_VolumeLoadIsDroppedInFlight) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    VolumeScene volumes(env);
    REQUIRE(volumes.Begin(true));
    volumes.io.hold = true;
    auto load = volumes.Start(volumes.level);
    REQUIRE((load && !volumes.io.held.IsEmpty()));
    volumes.io.CompleteFirst();
    volumes.scene.rig.worker.RunAll();
    load.Value()->Cancel();
    load.Value().Reset();
    volumes.scene.CompleteStreamedReads();

    // 취소하고도 쥐고 있으면 실패로 끝난다.
    auto held = volumes.Start(volumes.level);
    REQUIRE(held);
    held.Value()->Cancel();
    volumes.scene.CompleteStreamedReads();
    CHECK(held.Value()->Poll() == LoadState::Failed);
    CHECK(held.Value()->Error() == ErrorCode::Cancelled);
}

// 읽기 하나가 실패하면 남은 읽기를 기다린 뒤 그 오류로 실패한다.
TEST(StaticLightingWorld_VolumeLoadReportsReadFailure) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    VolumeScene volumes(env);
    REQUIRE(volumes.Begin(true));
    volumes.io.hold = true;
    auto load = volumes.Start(volumes.level);
    REQUIRE((load && !volumes.io.held.IsEmpty()));
    volumes.io.FailFirst(ErrorCode::IoError);
    volumes.scene.rig.worker.RunAll();
    CHECK(load.Value()->Poll() == LoadState::Loading);
    volumes.scene.CompleteStreamedReads();
    CHECK(load.Value()->Poll() == LoadState::Failed);
    CHECK(load.Value()->Error() == ErrorCode::IoError);
}

} // namespace volume_lightmap_load_tests
