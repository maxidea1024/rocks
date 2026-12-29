#include "TextureRenderCacheRig.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 텍스처 캐시가 pin의 상태를 답하는 시험이다(Docs/Design/TextureStreaming 5.10.4절). 스트리밍하지
// 않는 텍스처는 캐시만 안다.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::texture_cache_test;

namespace texture_render_cache_pin_tests_file {

namespace {

constexpr uint64 PinnedTexture = 21;

TextureNode PinnedNode(bool sidecar) noexcept {
    TextureNode node{PinnedTexture};
    node.side = LargeSide;
    node.sidecar = sidecar;
    return node;
}

bool StartWith(TextureRenderCacheRig& rig, const TextureNode& node) noexcept {
    if (!rig.ready || !rig.AddTexture(node) || !rig.Start(true)) {
        return false;
    }

    rig.cache->Streamer().SetEnabled(true);
    return true;
}

TexturePinId PinOf(TextureRenderCacheRig& rig, uint32 mips) noexcept {
    auto pin = rig.cache->Pin({.texture = FixedId(PinnedTexture), .mips = mips});
    CHECK(pin);
    return pin ? pin.Value() : TexturePinId{};
}

TexturePinState StateOf(const TextureRenderCacheRig& rig, TexturePinId pin) noexcept {
    return rig.cache->PinStatus(pin).state;
}

} // namespace

// 쓰는 곳이 없던 텍스처의 큰 mip을 올리고, 다시 저장하면 새 판에도 이어진다. pin은 텍스처를
// 불러오지 않는다.
TEST(WorldIntegration_TextureCachePinsAStreamedTexture) {
    TextureNode saved = PinnedNode(true);
    saved.seed = 32;
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddTexture(saved));
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, PinnedNode(true)));
    const TexturePinId pin = PinOf(rig, LargeMips);
    REQUIRE(rig.SettleStreaming());
    CHECK(StateOf(rig, pin) == TexturePinState::Waiting && rig.cache->Count() == 0);

    REQUIRE(rig.cache->Acquire(FixedId(PinnedTexture), TextureUserKind::Streamed));
    CHECK(StateOf(rig, pin) == TexturePinState::Waiting);
    REQUIRE(rig.SettleStreaming());
    CHECK(StateOf(rig, pin) == TexturePinState::Ready);
    CHECK(rig.DeviceMips(PinnedTexture) == LargeMips);

    const render::RenderHandle old = rig.InfoOf(PinnedTexture).handle;
    REQUIRE(rig.Save(version, {PinnedTexture}));
    REQUIRE(rig.SettleStreaming());
    CHECK(StateOf(rig, pin) == TexturePinState::Ready);
    Array<AssetId> changed(rig.allocator);
    REQUIRE(rig.PublishNext(changed) == 1);
    rig.cache->ReleaseRetired(rig.cache->RetiredCount());
    REQUIRE(rig.SettleStreaming());
    CHECK(!(rig.InfoOf(PinnedTexture).handle == old));
    CHECK(StateOf(rig, pin) == TexturePinState::Ready);
    CHECK(rig.DeviceMips(PinnedTexture) == LargeMips);

    REQUIRE(rig.cache->Release(FixedId(PinnedTexture), TextureUserKind::Streamed));
    CHECK(StateOf(rig, pin) == TexturePinState::Waiting);
    rig.cache->Unpin(pin);
    CHECK(StateOf(rig, pin) == TexturePinState::Released);
}

// 꼬리만 올라와 그릴 수 있는 텍스처도 pin이 요구한 mip이 올라올 때까지는 Loading이다.
TEST(WorldIntegration_TextureCachePinWaitsForItsMips) {
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, PinnedNode(true)));
    const TexturePinId pin = PinOf(rig, LargeMips);
    rig.streamed.hold = true;
    REQUIRE(rig.cache->Acquire(FixedId(PinnedTexture), TextureUserKind::Streamed));
    for (uint32 tick = 0; tick < 60 && rig.streamed.held.IsEmpty(); ++tick) {
        REQUIRE(rig.Settle());
        rig.Stream();
    }

    REQUIRE(!rig.streamed.held.IsEmpty());
    CHECK(rig.InfoOf(PinnedTexture, TextureUserKind::Streamed).state == TextureRenderState::Ready);
    CHECK(StateOf(rig, pin) == TexturePinState::Loading);
    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    CHECK(StateOf(rig, pin) == TexturePinState::Ready);
    CHECK(rig.DeviceMips(PinnedTexture) == LargeMips);
    REQUIRE(rig.cache->Release(FixedId(PinnedTexture), TextureUserKind::Streamed));
}

// 스트리밍하지 않는 텍스처는 올라오면 Ready다. 만들 때 뺀 mip은 요구에서도 뺀다.
TEST(WorldIntegration_TextureCacheAnswersForNonStreamingPins) {
    for (const bool limited : {false, true}) {
        TextureNode node = PinnedNode(false);
        node.lowSize = 4;
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, node));
        REQUIRE(rig.cache->Streamer().SetGroupLevels({.maxQuality = limited ? 0 : -1}));
        const TexturePinId pin = PinOf(rig, LargeMips);
        const TexturePinId small = PinOf(rig, 2);
        REQUIRE(rig.cache->Acquire(FixedId(PinnedTexture), TextureUserKind::Streamed));
        CHECK(StateOf(rig, pin) == TexturePinState::Waiting);
        REQUIRE(rig.SettleStreaming());
        CHECK(rig.cache->Streamer().Stats().textures == 0);
        CHECK(StateOf(rig, pin) == TexturePinState::Ready);
        CHECK(rig.cache->PinStatus(pin).mips == (limited ? LargeMips - 2 : LargeMips));
        CHECK(StateOf(rig, small) == TexturePinState::Ready);
        CHECK(rig.cache->PinStatus(small).mips == 2);
        REQUIRE(rig.cache->Release(FixedId(PinnedTexture), TextureUserKind::Streamed));
        CHECK(StateOf(rig, pin) == TexturePinState::Waiting);
    }
}

// 불러오지 못한 텍스처와 GPU에 올리지 않는 텍스처는 끝없이 기다리지 않는다.
TEST(WorldIntegration_TextureCacheFailsPinsOfBrokenTextures) {
    TextureNode broken = PinnedNode(true);
    broken.tailMips = 0;
    TextureNode onCpu = PinnedNode(false);
    onCpu.availability = TextureAvailability::CPU;
    for (const TextureNode& node : {broken, onCpu}) {
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, node));
        const TexturePinId pin = PinOf(rig, 1);
        REQUIRE(rig.cache->Acquire(FixedId(PinnedTexture), TextureUserKind::Streamed));
        REQUIRE(rig.SettleStreaming());
        CHECK(StateOf(rig, pin) == TexturePinState::Failed);
        REQUIRE(rig.cache->Release(FixedId(PinnedTexture), TextureUserKind::Streamed));
    }
}

// 장치 텍스처를 만들지 못한 것도 같다.
TEST(WorldIntegration_TextureCacheFailsPinsWithoutADeviceTexture) {
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, PinnedNode(true)));
    const TexturePinId pin = PinOf(rig, 1);
    REQUIRE(rig.cache->Acquire(FixedId(PinnedTexture), TextureUserKind::Streamed));
    rig.device.SetCreateTextureError(ErrorCode::OutOfMemory);
    REQUIRE(rig.SettleStreaming());
    CHECK(rig.InfoOf(PinnedTexture, TextureUserKind::Streamed).state == TextureRenderState::Failed);
    CHECK(StateOf(rig, pin) == TexturePinState::Failed);
    REQUIRE(rig.cache->Release(FixedId(PinnedTexture), TextureUserKind::Streamed));
}

} // namespace texture_render_cache_pin_tests_file
