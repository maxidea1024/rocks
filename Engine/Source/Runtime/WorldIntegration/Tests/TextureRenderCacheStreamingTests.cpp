#include "TextureRenderCacheRig.h"

#include <Base/InitializerList.h>
#include <Core/Hash/Crc32.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// 큰 mip을 sidecar에 둔 텍스처를 캐시가 올리는
// 시험이다(Docs/Design/TextureStreaming 5.7.3·5.7.8절). 쿠킹 패키지와 sidecar를 AssetManager로
// 읽고, Inline 렌더 lane과 기록 장치에 올린다.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::texture_cache_test;
using rocks::render::testing::RecordingDevice;

namespace texture_render_cache_streaming_tests_file {

constexpr uint64 StreamedA = 21;
constexpr uint64 StreamedB = 22;
constexpr uint32 LargeStreamed = LargeMips - ResidentTailMips;

constexpr TextureUserKind Full = TextureUserKind::Full;
constexpr TextureUserKind Streamed = TextureUserKind::Streamed;

TextureNode LargeNode(uint32 seed = 0) noexcept {
    TextureNode node{StreamedA};
    node.side = LargeSide;
    node.sidecar = true;
    node.seed = seed;
    return node;
}

// 예산이 꼬리에도 모자라므로, 모든 mip을 요구하는 텍스처도 고정 목표가 없으면 꼬리만 상주한다.
streaming::ResidencySettings TinyPool() noexcept {
    streaming::ResidencySettings settings;
    settings.poolBytes = 1;
    settings.framesPerUpdate = 1;
    return settings;
}

bool StartWith(TextureRenderCacheRig& rig, const TextureNode& node, TextureUserKind kind,
               bool enabled) noexcept {
    if (!rig.ready || !rig.AddTexture(node) || !rig.Start(true)) {
        return false;
    }

    if (!rig.cache->Streamer().SetSettings(TinyPool())) {
        return false;
    }

    rig.cache->Streamer().SetEnabled(enabled);
    return rig.cache->Acquire(FixedId(StreamedA), kind).IsOk();
}

bool IsReadyWith(const TextureRenderCacheRig& rig, TextureUserKind kind, uint32 baseMip) noexcept {
    const TextureRenderInfo info = rig.InfoOf(StreamedA, kind);
    return info.state == TextureRenderState::Ready && info.baseMip == baseMip;
}

TextureRenderState StateOf(const TextureRenderCacheRig& rig, TextureUserKind kind) noexcept {
    return rig.InfoOf(StreamedA, kind).state;
}

// 장치에 마지막으로 올린 mip들이 node의 byte인지 본다. 꼬리가 아닌 mip을 모두 본다.
bool UploadedAll(TextureRenderCacheRig& rig, const TextureNode& node, uint32 firstMip,
                 render::RenderHandle handle) noexcept {
    auto texture = rig.lane.Handles().Texture(handle);
    if (!texture) {
        return false;
    }

    uint32 found = 0;
    for (const RecordingDevice::StagingUpload& upload : rig.device.StagingUploads()) {
        if (!(upload.texture == texture.Value())) {
            continue;
        }

        const uint32 level = firstMip + upload.mipLevel;
        const Span<const uint8> bytes = rig.payload.MipBytes(node, level);
        if (upload.size != bytes.Size() || upload.crc != Crc32(bytes)) {
            return false;
        }

        found |= 1u << level;
    }

    uint32 expected = 0;
    for (uint32 level = firstMip; level + ResidentTailMips < MipCountOf(node.side); ++level) {
        expected |= 1u << level;
    }

    return found == expected;
}

// 꺼져 있으면 꼬리를 먼저 만들고 나머지를 모두 올린 뒤에야 Ready다. handle은 그대로고, 올린 byte는
// 쿠킹한 것이다. 놓으면 남는 것이 없다.
TEST(WorldIntegration_TextureCacheStreamsEverythingWhenDisabled) {
    for (const TextureUserKind kind : {Full, Streamed}) {
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, LargeNode(), kind, false));
        rig.streamed.hold = true;
        REQUIRE(rig.RunFrame());
        const TextureRenderInfo tail = rig.InfoOf(StreamedA, kind);
        CHECK(tail.state == TextureRenderState::Uploading && !tail.handle.IsNull());
        CHECK(tail.mips == LargeMips && tail.baseMip == LargeStreamed);
        CHECK(tail.width == LargeSide && tail.height == LargeSide);
        CHECK(rig.DeviceMips(StreamedA) == ResidentTailMips);
        rig.Stream(8);
        CHECK(StateOf(rig, Full) == TextureRenderState::Uploading);
        CHECK(StateOf(rig, Streamed) == TextureRenderState::Uploading);
        CHECK(rig.cache->CountIn(TextureRenderState::Uploading) == 1);
        CHECK(!rig.streamed.held.IsEmpty());

        rig.streamed.hold = false;
        rig.streamed.Complete();
        REQUIRE(rig.SettleStreaming());
        CHECK(IsReadyWith(rig, Full, 0) && IsReadyWith(rig, Streamed, 0));
        CHECK(rig.InfoOf(StreamedA).handle == tail.handle);
        CHECK(rig.DeviceMips(StreamedA) == LargeMips);
        CHECK(UploadedAll(rig, LargeNode(), 0, tail.handle));
        CHECK(rig.cache->CountIn(TextureRenderState::Ready) == 1);

        REQUIRE(rig.cache->Release(FixedId(StreamedA), kind));
        CHECK(rig.cache->Streamer().Stats().textures == 0);
        REQUIRE(rig.lane.DrainRetires());
        CHECK(rig.lane.Handles().Count() == 0);
        REQUIRE(rig.Settle());
        CHECK(rig.ResidentUnits() == 0);
    }
}

// 큰 mip이 처음 다 올라온 때의 번호를 정보에 싣는다(5.7.7절).
TEST(WorldIntegration_TextureCacheReportsTheFirstArrival) {
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Streamed, true));
    rig.streamed.hold = true;
    REQUIRE(rig.cache->Streamer().SetSettings({}));
    REQUIRE(rig.cache->Streamer().AddUnmeasuredUser(FixedId(StreamedA)));
    REQUIRE(rig.RunFrame());
    CHECK(rig.InfoOf(StreamedA, Streamed).settledRevision == 0);
    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Streamed, 0));
    CHECK(rig.InfoOf(StreamedA, Streamed).settledRevision == 1);
    CHECK(rig.InfoOf(StreamedA, Full).settledRevision == 1);
    rig.cache->Streamer().RemoveUnmeasuredUser(FixedId(StreamedA));
    REQUIRE(rig.cache->Release(FixedId(StreamedA), Streamed));
}

// 켜져 있으면 Streamed 사용자는 꼬리만으로 Ready다. Full 사용자가 오면 그 사용자만 기다리고, 떠나면
// 계획이 정한 만큼으로 줄어든다. 그동안 handle은 바뀌지 않는다.
TEST(WorldIntegration_TextureCacheFullUserJoinsAndLeaves) {
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Streamed, true));
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(rig.SettleStreaming());
    const render::RenderHandle handle = rig.InfoOf(StreamedA).handle;
    CHECK(IsReadyWith(rig, Streamed, LargeStreamed));
    CHECK(StateOf(rig, Full) == TextureRenderState::Uploading);
    CHECK(cache.CountIn(TextureRenderState::Ready) == 1);
    CHECK(rig.device.StagingUploads().IsEmpty());

    rig.streamed.hold = true;
    REQUIRE(cache.Acquire(FixedId(StreamedA), Full));
    CHECK(cache.UsersOf(FixedId(StreamedA)) == 2);
    rig.Stream(4);
    CHECK(IsReadyWith(rig, Streamed, LargeStreamed));
    CHECK(StateOf(rig, Full) == TextureRenderState::Uploading);
    CHECK(cache.CountIn(TextureRenderState::Uploading) == 1);
    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Full, 0) && IsReadyWith(rig, Streamed, 0));
    CHECK(rig.InfoOf(StreamedA).handle == handle && UploadedAll(rig, LargeNode(), 0, handle));

    // 둘째 Full 사용자가 남아 있으면 줄지 않는다.
    REQUIRE(cache.Acquire(FixedId(StreamedA), Full));
    REQUIRE(cache.Release(FixedId(StreamedA), Full));
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Full, 0));
    REQUIRE(cache.Release(FixedId(StreamedA), Full));
    REQUIRE(rig.SettleStreaming());
    rig.Stream(8);
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Streamed, LargeStreamed));
    CHECK(rig.InfoOf(StreamedA).handle == handle);
    CHECK(rig.DeviceMips(StreamedA) == ResidentTailMips);
    REQUIRE(cache.Release(FixedId(StreamedA), Streamed));
}

// Full 사용자가 mip을 내리는 도중에 오면, 아직 모두 있어도 Ready가 아니다. Ready를 준 뒤에
// 잃으면 그 사용자는 다시 기다리지 않는다.
TEST(WorldIntegration_TextureCacheFullUserDuringAShrink) {
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Streamed, true));
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(cache.Acquire(FixedId(StreamedA), Full));
    REQUIRE(rig.SettleStreaming());
    REQUIRE(IsReadyWith(rig, Full, 0));
    REQUIRE(cache.Release(FixedId(StreamedA), Full));
    bool shrinking = false;
    for (uint32 frame = 0; frame < 20 && !shrinking; ++frame) {
        rig.Stream();
        shrinking =
            IsReadyWith(rig, Streamed, 0) && StateOf(rig, Full) == TextureRenderState::Uploading;
    }

    REQUIRE(shrinking);
    REQUIRE(cache.Acquire(FixedId(StreamedA), Full));
    CHECK(StateOf(rig, Full) == TextureRenderState::Uploading);
    CHECK(cache.CountIn(TextureRenderState::Uploading) == 1);
    bool ready = false;
    for (uint32 frame = 0; frame < 40; ++frame) {
        REQUIRE(rig.Settle());
        rig.Stream();
        const bool now = StateOf(rig, Full) == TextureRenderState::Ready;
        CHECK(now || !ready);
        CHECK(!now || rig.DeviceMips(StreamedA) == LargeMips);
        ready = now;
    }

    CHECK(ready);
    REQUIRE(cache.Release(FixedId(StreamedA), Full));
    REQUIRE(cache.Release(FixedId(StreamedA), Streamed));
}

// 종류를 다르게 놓으면 InvalidArgument이고 사용자는 그대로다.
TEST(WorldIntegration_TextureCacheReleaseKindMustMatch) {
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Streamed, false));
    TextureRenderCache& cache = *rig.cache;
    CHECK(cache.Release(FixedId(StreamedA), Full).Error() == ErrorCode::InvalidArgument);
    REQUIRE(cache.Acquire(FixedId(StreamedA), Full));
    REQUIRE(cache.Release(FixedId(StreamedA), Streamed));
    CHECK(cache.Release(FixedId(StreamedA), Streamed).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.UsersOf(FixedId(StreamedA)) == 1);
    REQUIRE(cache.Release(FixedId(StreamedA), Full));
    CHECK(cache.Count() == 0);
}

// sidecar를 열지 못하거나 읽지 못하면 Full 사용자에게는 Failed와 그 오류를, Streamed 사용자에게는
// 올라온 꼬리를 준다. 같은 mip을 되풀이해 읽지 않는다.
TEST(WorldIntegration_TextureCacheReportsUnreadableMips) {
    enum class Damage : uint8 {
        Missing,
        Corrupt,
        ReadError
    };
    for (const Damage damage : {Damage::Missing, Damage::Corrupt, Damage::ReadError}) {
        for (const bool enabled : {false, true}) {
            TextureRenderCacheRig rig;
            REQUIRE(StartWith(rig, LargeNode(), Full, enabled));
            REQUIRE(rig.streamed.files.Size() == 1);
            ErrorCode expected = ErrorCode::NotFound;
            if (damage == Damage::Missing) {
                REQUIRE(rig.streamed.files[0].path.TryAssign("elsewhere"));
            } else if (damage == Damage::Corrupt) {
                // 마지막 byte는 어느 mip의 것이다.
                rig.streamed.files[0].bytes.Last() ^= 0xff;
                expected = ErrorCode::CorruptData;
            } else {
                rig.streamed.hold = true;
                expected = ErrorCode::IoError;
            }

            REQUIRE(rig.RunFrame());
            for (uint32 frame = 0; frame < 16; ++frame) {
                rig.Stream();
                rig.streamed.FailFirst(ErrorCode::IoError);
            }

            rig.streamed.hold = false;
            rig.streamed.Complete();
            REQUIRE(rig.SettleStreaming());
            const TextureRenderInfo full = rig.InfoOf(StreamedA, Full);
            CHECK(full.state == TextureRenderState::Failed && full.error == expected);
            CHECK(IsReadyWith(rig, Streamed, LargeStreamed));
            CHECK(rig.cache->CountIn(TextureRenderState::Failed) == 1);
            const uint64 failed = rig.cache->Streamer().Stats().transfers.failed;
            rig.Stream(8);
            CHECK(rig.cache->Streamer().Stats().transfers.failed == failed);
        }
    }
}

// 남은 mip을 읽지 못한 텍스처는, 에셋이 다시 저장된 뒤에 한 번 더 읽어 본다. IO 오류가 풀렸으면
// 제대로 올라온다.
TEST(WorldIntegration_TextureCacheRetriesAfterARefresh) {
    TextureNode other = LargeNode();
    other.id = StreamedB;
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddTexture(other));
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Full, false));
    rig.streamed.hold = true;
    REQUIRE(rig.RunFrame());
    for (uint32 frame = 0; frame < 16; ++frame) {
        rig.Stream();
        rig.streamed.FailFirst(ErrorCode::IoError);
    }

    CHECK(StateOf(rig, Full) == TextureRenderState::Failed);
    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    CHECK(StateOf(rig, Full) == TextureRenderState::Failed);

    REQUIRE(rig.Save(version, {StreamedB}));
    REQUIRE(rig.SettleStreaming());
    REQUIRE(rig.cache->HasReadyNext());
    Array<AssetId> changed(rig.allocator);
    CHECK(rig.PublishNext(changed) == 1);
    rig.cache->ReleaseRetired(rig.cache->RetiredCount());
    CHECK(IsReadyWith(rig, Full, 0));
    REQUIRE(rig.cache->Release(FixedId(StreamedA), Full));
}

// 실패했던 텍스처가 다시 해서 모두 올라오면 PublishNext가 알린다. handle이 그대로라 쓰는 쪽은 그
// 알림으로만 안다. 실패한 적이 없으면 알리지 않는다.
TEST(WorldIntegration_TextureCacheReportsRecovery) {
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Full, false));
    TextureRenderCache& cache = *rig.cache;
    rig.streamed.hold = true;
    REQUIRE(rig.RunFrame());
    for (uint32 frame = 0; frame < 16; ++frame) {
        rig.Stream();
        rig.streamed.FailFirst(ErrorCode::IoError);
    }

    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    const TextureRenderInfo failed = rig.InfoOf(StreamedA);
    REQUIRE(failed.state == TextureRenderState::Failed && !failed.handle.IsNull());
    CHECK(!cache.HasReadyNext());

    // 켜고 끄면 멈춘 것을 한 번 더 해 본다.
    cache.Streamer().SetEnabled(true);
    cache.Streamer().SetEnabled(false);
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Full, 0) && rig.InfoOf(StreamedA).handle == failed.handle);
    CHECK(cache.HasReadyNext() && cache.NextCount() == 0);
    Array<AssetId> changed(rig.allocator);
    CHECK(rig.PublishNext(changed) == 0);
    REQUIRE(changed.Size() == 1);
    CHECK(changed[0] == FixedId(StreamedA));
    CHECK(!cache.HasReadyNext() && cache.RetiredCount() == 0);
    CHECK(rig.PublishNext(changed) == 0 && changed.Size() == 1);

    cache.Streamer().SetEnabled(true);
    cache.Streamer().SetEnabled(false);
    REQUIRE(rig.SettleStreaming());
    CHECK(!cache.HasReadyNext());

    // 되살아난 뒤에는 실패를 잊는다. 줄었다가 다시 다 올라와도 알리지 않는다.
    REQUIRE(cache.Acquire(FixedId(StreamedA), Streamed));
    REQUIRE(cache.Release(FixedId(StreamedA), Full));
    REQUIRE(cache.Streamer().SetSettings(TinyPool()));
    cache.Streamer().SetEnabled(true);
    REQUIRE(rig.SettleStreaming());
    CHECK(StateOf(rig, Full) != TextureRenderState::Ready);
    cache.Streamer().SetEnabled(false);
    REQUIRE(rig.SettleStreaming());
    CHECK(StateOf(rig, Full) == TextureRenderState::Ready && !cache.HasReadyNext());
    REQUIRE(cache.Release(FixedId(StreamedA), Streamed));
}

// 새 판의 바이트는 장치에 만든 때부터 세고, 바꾼 옛 판은 놓기를 기다리지 않고 뺀다.
TEST(WorldIntegration_TextureCacheCountsNonStreamingRefreshBytes) {
    constexpr uint64 Bytes = 4 * (256 + 64 + 16 + 4 + 1);
    TextureNode whole = LargeNode();
    whole.sidecar = false;
    TextureNode changedNode = LargeNode(32);
    changedNode.sidecar = false;
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddTexture(changedNode));
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, whole, Full, false));
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(rig.SettleStreaming());
    CHECK(cache.NonStreamingBytes() == Bytes);
    REQUIRE(rig.Save(version, {StreamedA}));
    REQUIRE(rig.SettleStreaming());
    REQUIRE(cache.HasReadyNext());
    CHECK(cache.NonStreamingBytes() == 2 * Bytes);
    Array<AssetId> changed(rig.allocator);
    REQUIRE(rig.PublishNext(changed) == 1);
    CHECK(cache.NonStreamingBytes() == Bytes);
    cache.ReleaseRetired(cache.RetiredCount());
    CHECK(cache.NonStreamingBytes() == Bytes);
    REQUIRE(cache.Release(FixedId(StreamedA), Full));
    CHECK(cache.NonStreamingBytes() == 0);
}

// 장치가 할당 크기를 답하면 그 값으로 센다. 꼬리부터 전체까지 모두 할당 단위 하나에 들어가면 mip을
// 다 올려도 메모리가 늘지 않으므로, 예산이 없어도 다 올린다.
TEST(WorldIntegration_TextureCacheUsesAllocatedSizes) {
    constexpr uint64 Unit = 65536;
    {
        TextureNode whole = LargeNode();
        whole.sidecar = false;
        TextureRenderCacheRig rig;
        rig.device.SetAllocationUnit(Unit);
        REQUIRE(StartWith(rig, whole, Full, false));
        REQUIRE(rig.SettleStreaming());
        CHECK(rig.cache->NonStreamingBytes() == Unit);
        REQUIRE(rig.cache->Release(FixedId(StreamedA), Full));
        CHECK(rig.cache->NonStreamingBytes() == 0);
    }

    for (const bool answers : {false, true}) {
        TextureRenderCacheRig rig;
        rig.device.SetAllocationUnit(answers ? Unit : 0);
        REQUIRE(StartWith(rig, LargeNode(), Streamed, true));
        const TextureUse use{.texture = FixedId(StreamedA), .kind = TextureUseKind::FullMips};
        REQUIRE(rig.cache->Streamer().AddUser(0, {}, Span<const TextureUse>(&use, 1)));
        REQUIRE(rig.SettleStreaming());
        CHECK(IsReadyWith(rig, Streamed, answers ? 0 : LargeStreamed));
        REQUIRE(rig.cache->Release(FixedId(StreamedA), Streamed));
    }
}

// 꼬리만 있을 때도 스트리밍 텍스처의 메모리로 센다. 스트리밍하지 않는 텍스처는 그 밖의 것이다.
TEST(WorldIntegration_TextureCacheMarksStreamedMemory) {
    for (const bool streams : {false, true}) {
        TextureNode node = LargeNode();
        node.sidecar = streams;
        TextureRenderCacheRig rig;
        const uint64 before = rig.device.QueryMemoryUsage().otherBytes;
        REQUIRE(StartWith(rig, node, Streamed, true));
        REQUIRE(rig.SettleStreaming());
        const uint64 bytes = streams ? 4 * (4 + 1) : 4 * (256 + 64 + 16 + 4 + 1);
        const graphics::DeviceMemoryUsage usage = rig.device.QueryMemoryUsage();
        CHECK(usage.streamedTextureBytes == (streams ? bytes : 0));
        CHECK(usage.otherBytes - before == (streams ? 0 : bytes));
        REQUIRE(rig.cache->Release(FixedId(StreamedA), Streamed));
    }
}

// 스트리밍하지 않는 텍스처의 바이트는 장치에 있는 것만 센다.
TEST(WorldIntegration_TextureCacheCountsNonStreamingBytes) {
    TextureNode whole = LargeNode();
    whole.sidecar = false;
    {
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, whole, Full, false));
        REQUIRE(rig.SettleStreaming());
        // 16×16부터 1×1까지 RGBA8 다섯 mip이다.
        CHECK(rig.cache->NonStreamingBytes() == 4 * (256 + 64 + 16 + 4 + 1));
        REQUIRE(rig.cache->Release(FixedId(StreamedA), Full));
        CHECK(rig.cache->NonStreamingBytes() == 0);
    }

    {
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, LargeNode(), Full, false));
        REQUIRE(rig.SettleStreaming());
        CHECK(rig.cache->NonStreamingBytes() == 0);
        REQUIRE(rig.cache->Release(FixedId(StreamedA), Full));
    }

    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, whole, Full, false));
    rig.device.SetCreateTextureError(ErrorCode::OutOfMemory);
    REQUIRE(rig.SettleStreaming());
    CHECK(StateOf(rig, Full) == TextureRenderState::Failed);
    CHECK(rig.cache->NonStreamingBytes() == 0);
    REQUIRE(rig.cache->Release(FixedId(StreamedA), Full));
}

// 그룹의 상한까지 올라오면 Ready다. 꺼져 있을 때도 상한 위의 mip을 기다리지 않는다. 상한이
// 올라가면 Ready인 채로 나머지가 올라온다.
TEST(WorldIntegration_TextureCacheStopsAtTheGroupLimit) {
    for (const TextureUserKind kind : {Full, Streamed}) {
        TextureRenderCacheRig rig;
        TextureNode node = LargeNode();
        node.lowSize = LargeSide / 2;
        REQUIRE(StartWith(rig, node, kind, false));
        REQUIRE(rig.cache->Streamer().SetGroupLevels({.quality = 0}));
        REQUIRE(rig.SettleStreaming());
        CHECK(IsReadyWith(rig, Full, 1) && IsReadyWith(rig, Streamed, 1));
        CHECK(rig.DeviceMips(StreamedA) == LargeMips - 1);

        REQUIRE(rig.cache->Streamer().SetGroupLevels({}));
        CHECK(IsReadyWith(rig, kind, 1));
        REQUIRE(rig.SettleStreaming());
        CHECK(IsReadyWith(rig, Full, 0) && IsReadyWith(rig, Streamed, 0));
        REQUIRE(rig.cache->Release(FixedId(StreamedA), kind));
    }
}

// 스트리밍하지 않는 텍스처는 메모리 등급과 품질 등급의 상한만큼 위쪽 mip을 만들지 않는다. 실행
// 중에 바뀌는 품질 등급은 보지 않는다.
TEST(WorldIntegration_TextureCacheSkipsMipsOfNonStreamingTextures) {
    struct Case {
        streaming::TextureGroupLevels levels;
        TextureGroup group;
        uint32 baseMip;
        uint64 bytes;
    };
    constexpr uint64 Whole = 4 * (256 + 64 + 16 + 4 + 1);
    const Case cases[] = {
        {{.quality = 0}, TextureGroup::World, 0, Whole},
        {{.maxQuality = 0}, TextureGroup::World, 2, 4 * (16 + 4 + 1)},
        // 꼬리의 mip까지 건너뛴다.
        {{.memoryTier = 2}, TextureGroup::World, 4, 4},
        {{.memoryTier = 2}, TextureGroup::UI, 0, Whole},
    };
    for (const Case& each : cases) {
        TextureNode node = LargeNode();
        node.sidecar = false;
        node.group = each.group;
        node.lowSize = 4;
        node.smallestSize = 1;
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, node, Full, false));
        REQUIRE(rig.cache->Streamer().SetGroupLevels(each.levels));
        REQUIRE(rig.SettleStreaming());
        CHECK(IsReadyWith(rig, Full, each.baseMip));
        CHECK(rig.DeviceMips(StreamedA) == LargeMips - each.baseMip);
        CHECK(rig.InfoOf(StreamedA).width == LargeSide && rig.InfoOf(StreamedA).mips == LargeMips);
        CHECK(rig.cache->NonStreamingBytes() == each.bytes);
        REQUIRE(rig.cache->Release(FixedId(StreamedA), Full));
    }
}

// 켜고 끄기: 켜져 있을 때 꼬리로 보인 텍스처는 꺼도 계속 Ready고, 나머지 mip이 올라온다. 다시 켜면
// 예산에 맞게 줄어든다.
TEST(WorldIntegration_TextureCacheTogglesWhileRunning) {
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Streamed, true));
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Streamed, LargeStreamed));

    rig.streamed.hold = true;
    rig.cache->Streamer().SetEnabled(false);
    rig.Stream(4);
    CHECK(IsReadyWith(rig, Streamed, LargeStreamed));
    CHECK(StateOf(rig, Full) == TextureRenderState::Uploading);
    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Streamed, 0) && IsReadyWith(rig, Full, 0));

    rig.cache->Streamer().SetEnabled(true);
    REQUIRE(rig.SettleStreaming());
    rig.Stream(8);
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Streamed, LargeStreamed));
}

// 캐시의 Update 사이에 켰다 꺼도, 그 사이에 보인 텍스처는 계속 Ready다.
TEST(WorldIntegration_TextureCacheTogglesBetweenUpdates) {
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Streamed, false));
    rig.streamed.hold = true;
    REQUIRE(rig.RunFrame());
    rig.Stream(4);
    REQUIRE(StateOf(rig, Streamed) == TextureRenderState::Uploading);
    rig.cache->Streamer().SetEnabled(true);
    CHECK(IsReadyWith(rig, Streamed, LargeStreamed));
    rig.cache->Streamer().SetEnabled(false);
    CHECK(IsReadyWith(rig, Streamed, LargeStreamed));
    rig.Stream(4);
    CHECK(IsReadyWith(rig, Streamed, LargeStreamed));
    CHECK(StateOf(rig, Full) == TextureRenderState::Uploading);
    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Full, 0));
    REQUIRE(rig.cache->Release(FixedId(StreamedA), Streamed));
}

// 켜고 나서 꼬리가 준비되기 전에 끄면, 모든 mip이 올라올 때까지 기다린다.
TEST(WorldIntegration_TextureCacheDisabledBeforeTheTailIsReady) {
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Streamed, true));
    REQUIRE(rig.Settle());
    CHECK(rig.cache->Update(rig.input) == 1);
    rig.cache->Streamer().SetEnabled(false);
    rig.streamed.hold = true;
    (void)rig.DeliverNotices();
    rig.Stream(4);
    CHECK(StateOf(rig, Streamed) == TextureRenderState::Uploading);
    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Streamed, 0));
}

// 새 판은 옛 판만큼 mip이 올라온 뒤에만 옮긴다. 옮긴 뒤 handle은 새것이고 byte도 새것이다.
TEST(WorldIntegration_TextureCacheRefreshWaitsForTheSameMips) {
    for (const bool enabled : {false, true}) {
        for (const TextureUserKind kind : {Full, Streamed}) {
            TextureRenderCacheRig version;
            REQUIRE(version.ready && version.AddTexture(LargeNode(32)));
            TextureRenderCacheRig rig;
            REQUIRE(StartWith(rig, LargeNode(), kind, enabled));
            TextureRenderCache& cache = *rig.cache;
            REQUIRE(rig.SettleStreaming());
            const bool tailOnly = enabled && kind == Streamed;
            const uint32 baseMip = tailOnly ? LargeStreamed : 0;
            REQUIRE(IsReadyWith(rig, kind, baseMip));
            const render::RenderHandle old = rig.InfoOf(StreamedA).handle;

            REQUIRE(rig.Save(version, {StreamedA}));
            rig.streamed.hold = true;
            CHECK(cache.Update(rig.input) == 0 && cache.NextCount() == 1);
            REQUIRE(rig.RunFrame());
            rig.Stream(4);
            // 꼬리만 보이던 텍스처는 새 꼬리로 바로 옮긴다.
            CHECK(cache.HasReadyNext() == tailOnly);
            CHECK(IsReadyWith(rig, kind, baseMip) && rig.InfoOf(StreamedA).handle == old);
            rig.streamed.hold = false;
            rig.streamed.Complete();
            REQUIRE(rig.SettleStreaming());
            REQUIRE(cache.HasReadyNext());

            Array<AssetId> changed(rig.allocator);
            CHECK(rig.PublishNext(changed) == 1 && changed.Size() == 1);
            CHECK(IsReadyWith(rig, kind, baseMip));
            const render::RenderHandle fresh = rig.InfoOf(StreamedA).handle;
            CHECK(!(fresh == old) && !fresh.IsNull());
            CHECK(tailOnly || UploadedAll(rig, LargeNode(32), 0, fresh));
            // 옛 텍스처는 놓을 때까지 산다.
            CHECK(rig.lane.Handles().Texture(old));
            cache.ReleaseRetired(cache.RetiredCount());
            REQUIRE(rig.lane.DrainRetires());
            CHECK(rig.lane.Handles().Count() == 1);
            CHECK(cache.Streamer().Stats().textures == 1);
            REQUIRE(rig.SettleStreaming());
            CHECK(IsReadyWith(rig, kind, baseMip));
            REQUIRE(cache.Release(FixedId(StreamedA), kind));
        }
    }
}

// 계산이 도는 중에 새 판으로 바꾸면 그 계산을 거둘 때 기다림이 끝난다. 새 판은 아직 계획에 없으므로
// 옛 판의 결정으로 판단한다. 자기 계산을 기다리면, 새 판이 계속 올 때 끝나지 않는다.
TEST(WorldIntegration_TextureCacheRefreshKeepsThePlanOfTheOldVersion) {
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddTexture(LargeNode(32)));
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Streamed, true));
    TextureRenderCache& cache = *rig.cache;
    TextureStreamer& streamer = cache.Streamer();
    constexpr uint32 FramesPerUpdate = 8;
    streaming::ResidencySettings settings = TinyPool();
    settings.framesPerUpdate = FramesPerUpdate;
    REQUIRE(streamer.SetSettings(settings));
    REQUIRE(rig.SettleStreaming());
    REQUIRE(rig.Save(version, {StreamedA}));
    REQUIRE(rig.SettleStreaming());
    REQUIRE(cache.HasReadyNext() && IsReadyWith(rig, Streamed, LargeStreamed));

    // 쓰임이 새로 생겨 계산이 시작한다.
    const TextureUse use{.texture = FixedId(StreamedA), .kind = TextureUseKind::FullMips};
    auto user = streamer.AddUser(0, TextureUserPlace{}, Span<const TextureUse>(&use, 1));
    REQUIRE(user && !streamer.IsUserSettled(user.Value(), {}));
    rig.Stream();
    Array<AssetId> changed(rig.allocator);
    REQUIRE(rig.PublishNext(changed) == 1);
    rig.Stream(FramesPerUpdate - 1);
    CHECK(!streamer.IsUserSettled(user.Value(), {}));
    rig.Stream();
    CHECK(streamer.IsUserSettled(user.Value(), {}));

    streamer.RemoveUser(user.Value());
    cache.ReleaseRetired(cache.RetiredCount());
    REQUIRE(cache.Release(FixedId(StreamedA), Streamed));
}

// 새 판을 채운 뒤에 옛 판이 더 올라가면 새 판의 목표도 오른다. 그대로 바꾸면 바꾸는 순간 흐려진다.
TEST(WorldIntegration_TextureCacheRefreshFollowsTheRisingVersion) {
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddTexture(LargeNode(32)));
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Streamed, true));
    TextureRenderCache& cache = *rig.cache;
    // 모든 mip을 요구하는 데칼이 있지만 지금은 예산이 모자라 꼬리만 있다.
    REQUIRE(cache.Streamer().AddUnmeasuredUser(FixedId(StreamedA)));
    REQUIRE(rig.SettleStreaming());
    REQUIRE(rig.Save(version, {StreamedA}));
    REQUIRE(rig.SettleStreaming());
    REQUIRE(cache.HasReadyNext() && IsReadyWith(rig, Streamed, LargeStreamed));

    // 예산이 늘어 옛 판이 모두 올라간다. 임시 상한보다 적게 늘리면 계획이 옛 예산을 지킨다.
    rig.streamed.hold = true;
    streaming::ResidencySettings settings = TinyPool();
    settings.poolBytes = 1u << 30;
    REQUIRE(cache.Streamer().SetSettings(settings));
    rig.Stream(8);
    REQUIRE(!rig.streamed.held.IsEmpty());
    rig.streamed.Complete();
    rig.Stream(2);
    CHECK(IsReadyWith(rig, Streamed, 0));
    CHECK(!cache.HasReadyNext());
    Array<AssetId> changed(rig.allocator);
    CHECK(rig.PublishNext(changed) == 0);

    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    REQUIRE(cache.HasReadyNext());
    CHECK(rig.PublishNext(changed) == 1);
    CHECK(IsReadyWith(rig, Streamed, 0));
    CHECK(UploadedAll(rig, LargeNode(32), 0, rig.InfoOf(StreamedA).handle));
    cache.ReleaseRetired(cache.RetiredCount());
    REQUIRE(cache.Release(FixedId(StreamedA), Streamed));
}

// 새 판을 기다리는 동안 온 Full 사용자는 새 판도 모두 올리게 하고, 떠나면 새 판은 옛 판만큼이면
// 된다.
TEST(WorldIntegration_TextureCacheFullUserWhileARefreshWaits) {
    for (const bool leaves : {false, true}) {
        TextureRenderCacheRig version;
        REQUIRE(version.ready && version.AddTexture(LargeNode(32)));
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, LargeNode(), Streamed, true));
        TextureRenderCache& cache = *rig.cache;
        REQUIRE(rig.SettleStreaming());
        REQUIRE(rig.Save(version, {StreamedA}));
        REQUIRE(rig.SettleStreaming());
        REQUIRE(cache.HasReadyNext());

        rig.streamed.hold = true;
        REQUIRE(cache.Acquire(FixedId(StreamedA), Full));
        rig.Stream(2);
        CHECK(!cache.HasReadyNext() && !rig.streamed.held.IsEmpty());
        if (leaves) {
            REQUIRE(cache.Release(FixedId(StreamedA), Full));
            CHECK(cache.HasReadyNext());
        }

        rig.streamed.hold = false;
        rig.streamed.Complete();
        REQUIRE(rig.SettleStreaming());
        REQUIRE(cache.HasReadyNext());
        Array<AssetId> changed(rig.allocator);
        CHECK(rig.PublishNext(changed) == 1);
        cache.ReleaseRetired(cache.RetiredCount());
        REQUIRE(rig.SettleStreaming());
        CHECK(StateOf(rig, Streamed) == TextureRenderState::Ready);
        if (leaves) {
            CHECK(StateOf(rig, Full) == TextureRenderState::Uploading);
            CHECK(rig.DeviceMips(StreamedA) == ResidentTailMips);
        } else {
            CHECK(IsReadyWith(rig, Full, 0));
            CHECK(UploadedAll(rig, LargeNode(32), 0, rig.InfoOf(StreamedA).handle));
            REQUIRE(cache.Release(FixedId(StreamedA), Full));
        }

        REQUIRE(cache.Release(FixedId(StreamedA), Streamed));
    }
}

// 새 판의 mip 수가 줄어도 있는 만큼 올라오면 옮긴다.
TEST(WorldIntegration_TextureCacheRefreshToASmallerTexture) {
    TextureNode small = LargeNode(32);
    small.side = Side;
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddTexture(small));
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Streamed, false));
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(rig.SettleStreaming());
    REQUIRE(rig.Save(version, {StreamedA}));
    REQUIRE(rig.SettleStreaming());
    Array<AssetId> changed(rig.allocator);
    REQUIRE(rig.PublishNext(changed) == 1);
    const TextureRenderInfo info = rig.InfoOf(StreamedA, Streamed);
    CHECK(info.state == TextureRenderState::Ready && info.mips == MipCount && info.baseMip == 0);
    CHECK(info.width == Side && UploadedAll(rig, small, 0, info.handle));
    cache.ReleaseRetired(cache.RetiredCount());
    REQUIRE(cache.Release(FixedId(StreamedA), Streamed));
}

// 새 판을 채우는 동안 또 저장하면 채우던 판을 버린다. 늦게 온 읽기는 무동작이고 마지막 판만 보인다.
TEST(WorldIntegration_TextureCacheRefreshAgainWhileFilling) {
    TextureRenderCacheRig second;
    TextureRenderCacheRig third;
    REQUIRE(second.ready && second.AddTexture(LargeNode(16)));
    REQUIRE(third.ready && third.AddTexture(LargeNode(32)));
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Full, false));
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(rig.SettleStreaming());
    const render::RenderHandle old = rig.InfoOf(StreamedA).handle;
    REQUIRE(rig.Save(second, {StreamedA}));
    rig.streamed.hold = true;
    REQUIRE(rig.RunFrame());
    REQUIRE(rig.RunFrame());
    rig.Stream(2);
    REQUIRE(!rig.streamed.held.IsEmpty() && !cache.HasReadyNext());

    REQUIRE(rig.Save(third, {StreamedA}));
    (void)cache.Update(rig.input);
    CHECK(cache.NextCount() == 1);
    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    Array<AssetId> changed(rig.allocator);
    REQUIRE(rig.PublishNext(changed) == 1);
    const render::RenderHandle fresh = rig.InfoOf(StreamedA).handle;
    CHECK(!(fresh == old) && UploadedAll(rig, LargeNode(32), 0, fresh));
    cache.ReleaseRetired(cache.RetiredCount());
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 1);
    REQUIRE(cache.Release(FixedId(StreamedA), Full));
}

// 새 판의 mip을 읽지 못하면 새 판을 버리고 옛 판을 그대로 둔다.
TEST(WorldIntegration_TextureCacheRefreshFailsToFill) {
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddTexture(LargeNode(32)));
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Full, false));
    TextureRenderCache& cache = *rig.cache;
    REQUIRE(rig.SettleStreaming());
    const render::RenderHandle old = rig.InfoOf(StreamedA).handle;
    REQUIRE(rig.Save(version, {StreamedA}));
    REQUIRE(rig.streamed.files.Size() == 2);
    rig.streamed.files[1].bytes.Last() ^= 0xff;
    REQUIRE(rig.SettleStreaming());
    rig.Stream(2);
    CHECK(cache.NextCount() == 0 && !cache.HasReadyNext());
    CHECK(IsReadyWith(rig, Full, 0) && rig.InfoOf(StreamedA).handle == old);
    CHECK(rig.InfoOf(StreamedA).refreshFailed);
    CHECK(cache.Streamer().Stats().textures == 1);
    REQUIRE(rig.lane.DrainRetires());
    CHECK(rig.lane.Handles().Count() == 1);
    REQUIRE(cache.Release(FixedId(StreamedA), Full));
}

// 읽는 중의 Release와 Shutdown은 진행 중인 읽기를 취소하고 handle과 lease를 모두 놓는다.
TEST(WorldIntegration_TextureCacheReleaseWhileReading) {
    for (const bool shutdown : {false, true}) {
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, LargeNode(), Full, false));
        rig.streamed.hold = true;
        // Shutdown은 취소한 읽기가 끝나기를 기다린다.
        rig.streamed.completeOnCancel = true;
        REQUIRE(rig.RunFrame());
        rig.Stream(2);
        REQUIRE(!rig.streamed.held.IsEmpty());
        if (shutdown) {
            rig.cache->Shutdown();
        } else {
            REQUIRE(rig.cache->Release(FixedId(StreamedA), Full));
        }

        CHECK(rig.cache->Count() == 0);
        rig.streamed.JoinCancelled();
        rig.streamed.Complete();
        if (!shutdown) {
            REQUIRE(rig.SettleStreaming());
        }

        REQUIRE(rig.lane.DrainRetires());
        CHECK(rig.lane.Handles().Count() == 0);
        REQUIRE(rig.Settle());
        CHECK(rig.ResidentUnits() == 0);
    }
}

// 꼬리는 만들 수 있어도 모든 mip을 올릴 수 없는 장치면 처음부터 실패다.
TEST(WorldIntegration_TextureCacheChecksTheFullSize) {
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, LargeNode(), Streamed, true));
    rig.device.MutableCaps().limits.textureSize2D = LargeSide / 2;
    REQUIRE(rig.SettleStreaming());
    const TextureRenderInfo info = rig.InfoOf(StreamedA, Streamed);
    CHECK(info.state == TextureRenderState::Failed && info.handle.IsNull());
    CHECK(info.error == ErrorCode::UnsupportedCapability &&
          info.issue == render::CookedTextureIssue::DeviceLimit);
    CHECK(rig.cache->Streamer().Stats().textures == 0);
    CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 0);
}

// 차원마다의 큰 텍스처다. 3D의 깊이는 작은 mip에서 1이 된다.
TextureNode NodeOf(TextureDimension dimension) noexcept {
    TextureNode node = LargeNode();
    node.dimension = dimension;
    node.depth = dimension == TextureDimension::Volume ? LargeSide / 2 : 1;
    node.slices = dimension == TextureDimension::Texture2DArray ? MaxSlices - 1 : 1;
    return node;
}

// 3D와 배열도 모든 mip을 올리고, 올린 byte는 쿠킹한 것이다.
TEST(WorldIntegration_TextureCacheStreamsVolumesAndArrays) {
    for (const TextureDimension dimension :
         {TextureDimension::Volume, TextureDimension::Texture2DArray}) {
        const TextureNode node = NodeOf(dimension);
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, node, Full, true));
        REQUIRE(rig.SettleStreaming());
        CHECK(IsReadyWith(rig, Full, 0) && rig.DeviceMips(StreamedA) == LargeMips);
        CHECK(UploadedAll(rig, node, 0, rig.InfoOf(StreamedA).handle));
    }
}

// 읽지 않은 mip의 메타가 틀린 텍스처는 꼬리를 올리기 전에 실패한다. 길이와 bulk가 똑같이 틀리면
// 읽기도 해시도 이상을 알지 못하므로, 여기서 거르지 않으면 앞부분만 읽은 틀린 그림이 된다.
TEST(WorldIntegration_TextureCacheChecksTheMipsItDoesNotRead) {
    // 깊이는 3D에서만, slice는 배열에서만 뜻이 있다.
    const struct {
        TextureDimension dimension;
        TextureMipFault fault;
    } cases[] = {{TextureDimension::Texture2D, TextureMipFault::Long},
                 {TextureDimension::Texture2D, TextureMipFault::Short},
                 {TextureDimension::Texture2D, TextureMipFault::Width},
                 {TextureDimension::Texture2D, TextureMipFault::Height},
                 {TextureDimension::Volume, TextureMipFault::Depth},
                 {TextureDimension::Volume, TextureMipFault::Short},
                 {TextureDimension::Texture2DArray, TextureMipFault::Slice}};
    for (const auto& [dimension, fault] : cases) {
        for (uint32 level = 0; level < LargeStreamed; ++level) {
            for (const bool isOptional : {false, true}) {
                // 선택 mip은 설치하지 않은 배포에서도 메타가 있으므로 똑같이 본다.
                TextureNode node = NodeOf(dimension);
                node.optionalMips = isOptional ? 1 : 0;
                node.fault = fault;
                node.faultyMip = level;
                TextureRenderCacheRig rig;
                REQUIRE(StartWith(rig, node, Streamed, true));
                REQUIRE(rig.SettleStreaming());
                const TextureRenderInfo info = rig.InfoOf(StreamedA, Streamed);
                CHECK(info.state == TextureRenderState::Failed && info.handle.IsNull());
                const bool hasWrongBytes = fault == TextureMipFault::Long ||
                                           fault == TextureMipFault::Short ||
                                           fault == TextureMipFault::Slice;
                CHECK(info.error == ErrorCode::CorruptData);
                CHECK(info.issue == (hasWrongBytes ? render::CookedTextureIssue::MipByteSize
                                                   : render::CookedTextureIssue::MipExtent));
                CHECK(rig.cache->Streamer().Stats().textures == 0);
                CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 0);
            }
        }
    }
}

// 스트리밍 mip이 있는데 꼬리가 0이라고 적힌 텍스처는 손상이다. 처음 보일 mip이 없다.
TEST(WorldIntegration_TextureCacheRejectsAMissingTail) {
    TextureNode node = LargeNode();
    node.tailMips = 0;
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, node, Streamed, true));
    REQUIRE(rig.SettleStreaming());
    const TextureRenderInfo info = rig.InfoOf(StreamedA, Streamed);
    CHECK(info.state == TextureRenderState::Failed && info.handle.IsNull());
    CHECK(info.error == ErrorCode::CorruptData);
    CHECK(rig.cache->Streamer().Stats().textures == 0);
    CHECK(rig.CountOps(RecordingDevice::Op::CreateTexture) == 0);
}

// ---- 선택 mip ----

TextureNode OptionalNode(uint32 optionalMips, bool installed) noexcept {
    TextureNode node = LargeNode();
    node.optionalMips = optionalMips;
    node.optionalInstalled = installed;
    return node;
}

// 장치에 node의 mip level의 byte를 올린 적이 있는지다.
bool HasUploaded(const TextureRenderCacheRig& rig, const TextureNode& node, uint32 level) noexcept {
    const Span<const uint8> bytes = rig.payload.MipBytes(node, level);
    for (const RecordingDevice::StagingUpload& upload : rig.device.StagingUploads()) {
        if (upload.size == bytes.Size() && upload.crc == Crc32(bytes)) {
            return true;
        }
    }

    return false;
}

// 선택 파일이 없으면 나머지만 올린다. 그것이 모두 올라오면 Full 사용자에게 Ready다.
TEST(WorldIntegration_TextureCacheSkipsMissingOptionalMips) {
    const TextureNode node = OptionalNode(1, false);
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, node, Full, false));
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Full, 1) && rig.DeviceMips(StreamedA) == LargeMips - 1);
    CHECK(UploadedAll(rig, node, 1, rig.InfoOf(StreamedA).handle));
    CHECK(rig.cache->CountIn(TextureRenderState::Ready) == 1);
}

// 선택 파일이 있으면 필수 mip 다음에 올린다. mip 수를 적어 두는 Full 사용자는 그것까지 기다리고,
// Streamed 사용자는 기다리지 않는다.
TEST(WorldIntegration_TextureCacheLoadsOptionalMipsLast) {
    for (const bool enabled : {false, true}) {
        const TextureNode node = OptionalNode(1, true);
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, node, Full, enabled));
        REQUIRE(rig.streamed.files.Size() == 2);
        rig.streamed.hold = true;
        REQUIRE(rig.RunFrame());
        rig.Stream(4);
        CHECK(StateOf(rig, Full) == TextureRenderState::Uploading);
        // 쌓인 읽기는 필수 mip의 것뿐이다. 선택 mip의 읽기는 그 뒤에 쌓인다.
        rig.streamed.Complete();
        rig.Stream(8);
        CHECK(StateOf(rig, Full) == TextureRenderState::Uploading);
        CHECK(IsReadyWith(rig, Streamed, 1));
        CHECK(!rig.cache->Streamer().IsSettled() && !rig.streamed.held.IsEmpty());
        CHECK(!HasUploaded(rig, node, 0));

        rig.streamed.hold = false;
        rig.streamed.Complete();
        REQUIRE(rig.SettleStreaming());
        CHECK(IsReadyWith(rig, Full, 0) && rig.DeviceMips(StreamedA) == LargeMips);
        // 처음 올라온 것은 쓰는 쪽이 Ready를 기다리므로 따로 알리지 않는다.
        CHECK(!rig.cache->HasReadyNext());
        for (uint32 level = 0; level < LargeStreamed; ++level) {
            CHECK(HasUploaded(rig, node, level));
        }
    }
}

// 선택 파일을 읽지 못해도 텍스처는 실패가 아니다. 되풀이해 읽지 않고, 다시 하라고 하면 올린다.
// 그동안 Ready를 거두지 않고, 다 올라오면 mip 수를 적어 둔 쪽에 알린다.
TEST(WorldIntegration_TextureCacheKeepsGoingWithoutOptionalMips) {
    const TextureNode node = OptionalNode(1, true);
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, node, Full, false));
    REQUIRE(rig.streamed.files.Size() == 2);
    String path(rig.allocator);
    REQUIRE(path.TryAssign(rig.streamed.files[1].path.View()));
    REQUIRE(rig.streamed.files[1].path.TryAssign("elsewhere"));
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Full, 1) && IsReadyWith(rig, Streamed, 1));
    CHECK(rig.cache->CountIn(TextureRenderState::Failed) == 0);
    const uint64 failed = rig.cache->Streamer().Stats().transfers.failed;
    rig.Stream(8);
    CHECK(rig.cache->Streamer().Stats().transfers.failed == failed);

    // 다시 해도 안 되면 바뀐 것이 없다.
    rig.cache->Streamer().ClearFailures();
    REQUIRE(rig.SettleStreaming());
    CHECK(rig.cache->Streamer().Stats().transfers.failed != failed);
    CHECK(IsReadyWith(rig, Full, 1) && !rig.cache->HasReadyNext());

    REQUIRE(rig.streamed.files[1].path.TryAssign(path.View()));
    rig.streamed.hold = true;
    rig.cache->Streamer().ClearFailures();
    rig.Stream(4);
    REQUIRE(!rig.streamed.held.IsEmpty());
    CHECK(IsReadyWith(rig, Full, 1) && !rig.cache->HasReadyNext());
    rig.streamed.hold = false;
    rig.streamed.Complete();
    REQUIRE(rig.SettleStreaming());
    CHECK(IsReadyWith(rig, Full, 0));
    CHECK(rig.cache->HasReadyNext() && rig.cache->NextCount() == 0);
    Array<AssetId> changed(rig.allocator);
    CHECK(rig.PublishNext(changed) == 0 && changed.Size() == 1);
    CHECK(!rig.cache->HasReadyNext());
}

// 장치가 선택 mip의 크기를 만들 수 없으면 필수 mip까지만 쓴다. 3D의 깊이는 mip마다 절반이다.
TEST(WorldIntegration_TextureCacheLimitsOptionalMipsToTheDevice) {
    for (const bool isVolume : {false, true}) {
        TextureNode node = OptionalNode(1, true);
        node.dimension = isVolume ? TextureDimension::Volume : TextureDimension::Texture2D;
        node.depth = isVolume ? LargeSide : 1;
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, node, Full, false));
        rig.device.MutableCaps().limits.textureSize2D = LargeSide / 2;
        rig.device.MutableCaps().limits.textureSize3D = LargeSide / 2;
        REQUIRE(rig.SettleStreaming());
        CHECK(IsReadyWith(rig, Full, 1) && rig.DeviceMips(StreamedA) == LargeMips - 1);
    }
}

// 꼬리 말고는 모두 선택인 텍스처다. 파일이 없으면 등록하지 않고 처음부터 Ready다. 있으면 Streamed
// 사용자에게만 처음부터 Ready다.
TEST(WorldIntegration_TextureCacheStreamsWhenOnlyOptionalMipsRemain) {
    for (const bool installed : {false, true}) {
        const TextureNode node = OptionalNode(LargeStreamed, installed);
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, node, Full, false));
        REQUIRE(rig.streamed.files.Size() == (installed ? 1u : 0u));
        rig.streamed.hold = true;
        REQUIRE(rig.RunFrame());
        CHECK(IsReadyWith(rig, Streamed, LargeStreamed));
        CHECK(StateOf(rig, Full) ==
              (installed ? TextureRenderState::Uploading : TextureRenderState::Ready));
        CHECK(rig.cache->Streamer().Stats().textures == (installed ? 1u : 0u));
        rig.streamed.hold = false;
        rig.streamed.Complete();
        REQUIRE(rig.SettleStreaming());
        CHECK(IsReadyWith(rig, Full, installed ? 0 : LargeStreamed));
    }
}

// 새 판은 옛 판이 보이던 선택 mip까지 채운 뒤에 바뀐다. 새 판의 선택 파일이 없거나 읽을 수 없으면
// 필수 mip까지다.
TEST(WorldIntegration_TextureCacheNextVersionFillsOptionalMips) {
    enum class File : uint8 {
        Installed,
        Missing,
        Unreadable
    };
    for (const File file : {File::Installed, File::Missing, File::Unreadable}) {
        TextureNode saved = OptionalNode(1, file != File::Missing);
        saved.seed = 7;
        TextureRenderCacheRig version;
        REQUIRE(version.ready && version.AddTexture(saved));
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, OptionalNode(1, true), Full, false));
        REQUIRE(rig.SettleStreaming());
        REQUIRE(IsReadyWith(rig, Full, 0));
        const render::RenderHandle old = rig.InfoOf(StreamedA).handle;
        REQUIRE(rig.Save(version, {StreamedA}));
        if (file == File::Unreadable) {
            REQUIRE(rig.streamed.files.Last().path.TryAssign("elsewhere"));
        }

        Array<AssetId> changed(rig.allocator);
        bool published = false;
        for (uint32 frame = 0; frame < 60 && !published; ++frame) {
            REQUIRE(rig.Settle());
            rig.Stream();
            published = rig.PublishNext(changed) != 0;
        }

        REQUIRE(published);
        rig.cache->ReleaseRetired(rig.cache->RetiredCount());
        CHECK(!(rig.InfoOf(StreamedA).handle == old));
        // 바꾸는 순간 이미 다 올라와 있다.
        CHECK(IsReadyWith(rig, Full, file == File::Installed ? 0 : 1));
        CHECK(HasUploaded(rig, saved, 0) == (file == File::Installed));
        REQUIRE(rig.cache->Release(FixedId(StreamedA), Full));
    }
}

// 모든 mip을 요구하지 않는 사용자의 새 판도 옛 판이 보이던 선택 mip까지 채운 뒤에 바뀐다. 새 판은
// 바뀔 때까지 사용 기록이 없으므로, 옛 판의 상주를 따라가지 않으면 바뀌는 순간 흐려진다.
TEST(WorldIntegration_TextureCacheNextVersionFollowsStreamedOptionalMips) {
    TextureNode saved = OptionalNode(1, true);
    saved.seed = 7;
    TextureRenderCacheRig version;
    REQUIRE(version.ready && version.AddTexture(saved));
    TextureRenderCacheRig rig;
    REQUIRE(StartWith(rig, OptionalNode(1, true), Streamed, true));
    streaming::ResidencySettings settings = TinyPool();
    settings.poolBytes = uint64{64} << 20;
    REQUIRE(rig.cache->Streamer().SetSettings(settings));
    const TextureUse use{.texture = FixedId(StreamedA), .kind = TextureUseKind::FullMips};
    REQUIRE(rig.cache->Streamer().AddUser(0, TextureUserPlace{}, Span<const TextureUse>(&use, 1)));
    REQUIRE(rig.SettleStreaming());
    REQUIRE(IsReadyWith(rig, Streamed, 0));
    const render::RenderHandle old = rig.InfoOf(StreamedA, Streamed).handle;
    REQUIRE(rig.Save(version, {StreamedA}));

    Array<AssetId> changed(rig.allocator);
    bool published = false;
    for (uint32 frame = 0; frame < 60 && !published; ++frame) {
        REQUIRE(rig.Settle());
        rig.Stream();
        published = rig.PublishNext(changed) != 0;
    }

    REQUIRE(published);
    rig.cache->ReleaseRetired(rig.cache->RetiredCount());
    CHECK(!(rig.InfoOf(StreamedA, Streamed).handle == old));
    CHECK(IsReadyWith(rig, Streamed, 0) && HasUploaded(rig, saved, 0));
}

// 쿠킹 데이터 방문은 sidecar의 mip도 읽어 준다. 읽지 못한 mip과 선택 mip은 reader가 오류를 준다.
TEST(WorldIntegration_TextureCacheVisitsSidecarMips) {
    struct Visit {
        const TexturePayload* payload = nullptr;
        TextureNode node;
        uint32 same = 0;
        ErrorCode errors[LargeStreamed] = {};
        bool tail = false;
    };
    enum class Case : uint8 {
        Readable,
        Optional,
        Missing
    };
    for (const Case which : {Case::Readable, Case::Optional, Case::Missing}) {
        TextureRenderCacheRig rig;
        Visit visit;
        visit.payload = &rig.payload;
        visit.node = LargeNode(5);
        visit.node.optionalMips = which == Case::Optional ? 1 : 0;
        REQUIRE(StartWith(rig, visit.node, Streamed, true));
        CHECK(rig.cache
                  ->WithPlatformData(
                      FixedId(StreamedA),
                      [](void*, const TexturePlatformData&, PlatformBulkReader, void*) noexcept {},
                      nullptr)
                  .Error() == ErrorCode::NotReady);
        if (which == Case::Missing) {
            REQUIRE(rig.streamed.files[0].path.TryAssign("elsewhere"));
        }

        REQUIRE(rig.RunFrame());
        REQUIRE(rig.cache->WithPlatformData(
            FixedId(StreamedA),
            [](void* context, const TexturePlatformData& data, PlatformBulkReader reader,
               void* readerContext) noexcept {
                auto& out = *static_cast<Visit*>(context);
                for (uint32 level = 0; level < LargeStreamed; ++level) {
                    auto bytes = reader(readerContext, data.mips[level].bulk);
                    if (!bytes) {
                        out.errors[level] = bytes.Error();
                        continue;
                    }

                    const Span<const uint8> expected = out.payload->MipBytes(out.node, level);
                    bool same = bytes.Value().Size() == expected.Size();
                    for (usize index = 0; same && index < expected.Size(); ++index) {
                        same = bytes.Value()[index] == expected[index];
                    }

                    out.same |= same ? 1u << level : 0u;
                }

                auto tail = reader(readerContext, data.tailBulk);
                out.tail = tail && tail.Value().Size() == TailBytes;
            },
            &visit));
        const uint32 all = (1u << LargeStreamed) - 1;
        CHECK(visit.tail);
        CHECK(visit.same == (which == Case::Readable   ? all
                             : which == Case::Optional ? all & ~1u
                                                       : 0u));
        CHECK((visit.errors[0] == ErrorCode::None) == (which == Case::Readable));
        CHECK(which != Case::Missing || visit.errors[1] == ErrorCode::NotFound);
    }
}

// sidecar가 없으면(에디터 콘텐츠와 옛 쿠킹) 전과 같이 한 번에 올리고 등록하지 않는다.
TEST(WorldIntegration_TextureCacheKeepsPackageMipsWhole) {
    for (const bool enabled : {false, true}) {
        TextureNode node = LargeNode();
        node.sidecar = false;
        TextureRenderCacheRig rig;
        REQUIRE(StartWith(rig, node, Streamed, enabled));
        REQUIRE(rig.RunFrame());
        CHECK(IsReadyWith(rig, Streamed, 0) && IsReadyWith(rig, Full, 0));
        CHECK(rig.DeviceMips(StreamedA) == LargeMips);
        CHECK(rig.cache->Streamer().Stats().textures == 0);
    }
}

} // namespace texture_render_cache_streaming_tests_file
