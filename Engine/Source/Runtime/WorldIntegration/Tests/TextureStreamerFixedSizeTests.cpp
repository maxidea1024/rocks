#include "TextureStreamerTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>

// 정해진 크기로 한 번 그려 두는 사용자(TextureUseKind::FixedSize)의 시험이다(Docs/Design/
// TextureStreaming 5.10.6절): 요구하는 크기, 기다리는 때, 다시 그리라고 하는 때.
using namespace rocks;
using namespace rocks::texture_streamer_test;

namespace rocks::texture_streamer_fixed_size_tests_file {

constexpr TextureUserId NoPicture{};
constexpr float EveryMip = NumericLimits<float>::Max();

TextureUse Fixed(uint64 asset, float texels) noexcept {
    return TextureUse{
        .texture = AssetOf(asset), .texelFactor = texels, .kind = TextureUseKind::FixedSize};
}

TextureUserId AddPicture(StreamerRig& rig, Span<const TextureUse> uses,
                         uint32 world = MainWorld) noexcept {
    auto added = rig.streamer.AddUser(world, StreamerRig::At(1000.0), uses);
    CHECK(added);
    return added ? added.Value() : TextureUserId{};
}

TextureUserId AddPicture(StreamerRig& rig, uint64 asset, float texels) noexcept {
    const TextureUse use = Fixed(asset, texels);
    return AddPicture(rig, Span<const TextureUse>(&use, 1));
}

void SetPicture(StreamerRig& rig, TextureUserId user, uint64 asset, float texels) noexcept {
    const TextureUse use = Fixed(asset, texels);
    CHECK(rig.streamer.SetUses(user, Span<const TextureUse>(&use, 1)));
}

// 풀에 텍스처 하나의 mip을 mips개까지만 들인다.
void LimitTo(StreamerRig& rig, uint32 mips) noexcept {
    rig.settings.poolBytes = streaming::residency_test::SquareTexture(11, 1, 4).BytesFor(mips);
    rig.settings.marginBytes = 0;
    rig.settings.temporaryBytes = 64 * Mebibyte;
    rig.Configure();
}

// 사용자 하나를 프레임마다 묻는 그림이다. 번호가 바뀐 때만 물어도 놓치지 않는지 함께 본다.
struct Picture {
    // count Tick 동안 다시 그린 횟수다.
    uint32 Redraws(StreamerRig& rig, uint32 count = 60) noexcept {
        uint32 redraws = 0;
        for (uint32 tick = 0; tick < count; ++tick) {
            rig.Tick();
            const bool mayHave = rig.streamer.SharperRevision() != seen;
            seen = rig.streamer.SharperRevision();
            const bool sharper = rig.streamer.TakeSharperTextures(user);
            CHECK(!sharper || mayHave);
            CHECK(!rig.streamer.TakeSharperTextures(user));
            redraws += sharper ? 1u : 0u;
        }

        return redraws;
    }

    TextureUserId user;
    uint64 seen = 0;
};

} // namespace rocks::texture_streamer_fixed_size_tests_file

using namespace rocks::texture_streamer_fixed_size_tests_file;

// 관찰 지점이나 거리와 상관없이 적은 크기만큼 올라온다. assetScale을 곱하지 않는다.
TEST(TextureStreamer_FixedSizeNeedsItsTexels) {
    StreamerRig rig;
    rig.input.viewpoints = {};
    StreamedTextureDesc scaled = rig.Describe(AssetOf(1), 11, 4);
    scaled.plan.assetScale = 0.5f;
    const StreamedTextureId texture = rig.Add(scaled);
    const StreamedTextureId whole = rig.Add(AssetOf(2));
    const TextureUserId user = AddPicture(rig, 1, 256.0f);
    const TextureUserId wholeUser = AddPicture(rig, 2, EveryMip);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 9 && rig.streamer.ResidentMips(whole) == 11);
    CHECK(rig.streamer.TakeSharperTextures(user));
    CHECK(rig.streamer.TakeSharperTextures(wholeUser));

    // 화면의 쓰임과는 큰 쪽이 듣는다.
    rig.input.viewpoints = Span<const streaming::StreamingViewpoint>(&rig.view, 1);
    const TextureUserId seen = rig.Use(AssetOf(1), 1.0, 2048.0f);
    rig.Settle();
    CHECK(rig.streamer.ResidentMips(texture) == 11);
    rig.streamer.RemoveUser(seen);
    rig.streamer.RemoveUser(user);
    rig.Settle();
    // 풀이 남아 mip은 그대로 있을 수 있다. 요구만 없어진다.
    const auto unused = rig.streamer.FindResidency(texture);
    REQUIRE(unused);
    CHECK(unused.Value().idealMips == 4);
}

TEST(TextureStreamer_FixedSizeRejectsBadSizes) {
    StreamerRig rig;
    for (const float texels : {0.0f, -1.0f, NumericLimits<float>::Max() * 2.0f}) {
        const TextureUse use = Fixed(1, texels);
        auto added =
            rig.streamer.AddUser(MainWorld, StreamerRig::At(1.0), Span<const TextureUse>(&use, 1));
        CHECK(!added && added.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(!rig.streamer.TakeSharperTextures(NoPicture));
}

// 자기 크기만큼 있으면 다 된 것이다. 다른 쓰임이 더 큰 mip을 올리는 동안에도, 다 올린 뒤에도 다시
// 그리지 않는다.
TEST(TextureStreamer_FixedSizeIgnoresLargerMips) {
    StreamerRig rig;
    StreamedTextureDesc desc = rig.Describe(AssetOf(1), 11, 9);
    desc.plan.residentTailMips = 4;
    const StreamedTextureId texture = rig.Add(desc);
    rig.mips.source.immediate = false;
    rig.Use(AssetOf(1), 1.0, 1024.0f);
    Picture picture{.user = AddPicture(rig, 1, 256.0f)};
    CHECK(rig.streamer.IsUserSettled(picture.user, NoPicture));
    CHECK(picture.Redraws(rig, 5) == 0 && rig.streamer.ResidentMips(texture) == 9);
    CHECK(rig.streamer.SharperRevision() == 0);
    rig.mips.source.CompleteAll();
    rig.mips.source.immediate = true;
    CHECK(picture.Redraws(rig) == 0);
    CHECK(rig.streamer.ResidentMips(texture) == 11 && rig.streamer.SharperRevision() == 0);
}

// 텍스처 여럿이 다른 프레임에 끝나도 모두 자리 잡은 뒤에 한 번만 다시 그린다.
TEST(TextureStreamer_FixedSizeRedrawsOnce) {
    StreamerRig rig;
    rig.mips.source.immediate = false;
    StreamedTextureId textures[3];
    TextureUse uses[3];
    for (uint32 index = 0; index < 3; ++index) {
        textures[index] = rig.Add(AssetOf(index + 1), 8, 4);
        uses[index] = Fixed(index + 1, 128.0f);
    }

    Picture picture{.user = AddPicture(rig, uses)};
    for (uint32 finished = 0; finished < 3; ++finished) {
        CHECK(picture.Redraws(rig, 5) == 0);
        CHECK(!rig.streamer.IsUserSettled(picture.user, NoPicture));
        REQUIRE(!rig.mips.source.pending.IsEmpty());
        // 텍스처 하나의 읽기를 모두 끝낸다.
        const usize each = rig.mips.source.pending.Size() / (3 - finished);
        for (usize read = 0; read < each; ++read) {
            rig.mips.source.Complete();
        }
    }

    CHECK(picture.Redraws(rig) == 1);
    for (const StreamedTextureId texture : textures) {
        CHECK(rig.streamer.ResidentMips(texture) == 8);
    }
}

// 줄었다가 그만큼 돌아오면 다시 그린다. 덜 돌아왔으면 선명한 그림을 그대로 둔다.
TEST(TextureStreamer_FixedSizeRedrawsAfterADrop) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1));
    Picture picture{.user = AddPicture(rig, 1, 512.0f)};
    CHECK(picture.Redraws(rig) == 1 && rig.streamer.ResidentMips(texture) == 10);

    LimitTo(rig, 7);
    CHECK(picture.Redraws(rig, 200) == 0 && rig.streamer.ResidentMips(texture) == 7);
    LimitTo(rig, 9);
    CHECK(picture.Redraws(rig, 200) == 0 && rig.streamer.ResidentMips(texture) == 9);
    LimitTo(rig, 11);
    CHECK(picture.Redraws(rig, 200) == 1 && rig.streamer.ResidentMips(texture) == 10);
    CHECK(picture.Redraws(rig, 100) == 0);
}

// 줄었던 텍스처 여럿이 다른 프레임에 돌아와도 다 돌아온 뒤에 한 번만 다시 그린다.
TEST(TextureStreamer_FixedSizeRedrawsOnceAfterDrops) {
    StreamerRig rig;
    const StreamedTextureId textures[] = {rig.Add(AssetOf(1), 8, 4), rig.Add(AssetOf(2), 8, 4)};
    const TextureUse uses[] = {Fixed(1, 128.0f), Fixed(2, 128.0f)};
    Picture picture{.user = AddPicture(rig, uses)};
    CHECK(picture.Redraws(rig) == 1);
    LimitTo(rig, 6);
    CHECK(picture.Redraws(rig, 200) == 0);
    REQUIRE(rig.streamer.ResidentMips(textures[0]) < 8 &&
            rig.streamer.ResidentMips(textures[1]) < 8);

    rig.mips.source.immediate = false;
    LimitTo(rig, 11);
    CHECK(picture.Redraws(rig, 10) == 0);
    const usize reads = rig.mips.source.pending.Size();
    REQUIRE(reads >= 2);
    for (usize read = 0; read < reads / 2; ++read) {
        rig.mips.source.Complete();
    }

    CHECK(picture.Redraws(rig, 10) == 0);
    rig.mips.source.CompleteAll();
    rig.mips.source.immediate = true;
    CHECK(picture.Redraws(rig) == 1);
    CHECK(rig.streamer.ResidentMips(textures[0]) == 8 &&
          rig.streamer.ResidentMips(textures[1]) == 8);
}

// 등록이 바뀌면 내용이 다른 텍스처다. mip 수가 같아도 다시 그린다.
TEST(TextureStreamer_FixedSizeRedrawsANewVersion) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.AddWhole(AssetOf(1), 8, 4);
    Picture picture{.user = AddPicture(rig, 1, 128.0f)};
    // 처음 그릴 때 이미 다 있었다.
    CHECK(picture.Redraws(rig) == 0);
    StreamedTextureDesc desc = rig.Describe(AssetOf(1), 8, 8);
    desc.plan.residentTailMips = 4;
    desc.primary = false;
    const StreamedTextureId version = rig.Add(desc);
    CHECK(picture.Redraws(rig, 5) == 0);
    rig.streamer.MakePrimary(version);
    rig.streamer.Remove(texture);
    CHECK(picture.Redraws(rig) == 1);

    rig.streamer.Remove(version);
    CHECK(picture.Redraws(rig) == 0);
    rig.AddWhole(AssetOf(1), 8, 4);
    CHECK(picture.Redraws(rig) == 1);
}

// 더 올라올 수 없으면 온 만큼으로 끝낸다. 나중에 올라오면 그때 다시 그린다.
TEST(TextureStreamer_FixedSizeEndsWithoutEveryMip) {
    StreamerRig rig;
    // 가장 큰 mip을 읽지 못한다.
    rig.mips.source.failPart = 0;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 8, 4);
    Picture picture{.user = AddPicture(rig, 1, 128.0f)};
    CHECK(picture.Redraws(rig) == 1 && rig.streamer.ResidentMips(texture) == 7);
    CHECK(rig.streamer.IsSettled());
    rig.mips.source.failPart = ~0u;
    rig.streamer.ClearFailures();
    CHECK(picture.Redraws(rig) == 1 && rig.streamer.ResidentMips(texture) == 8);

    // 메모리가 모자란 동안은 기다리지 않는다. 장치에 없는 텍스처도 같다.
    rig.mips.openError = ErrorCode::OutOfMemory;
    const StreamedTextureId starved = rig.Add(AssetOf(2), 8, 4);
    const TextureUse uses[] = {Fixed(2, 128.0f), Fixed(9, 128.0f)};
    Picture late{.user = AddPicture(rig, uses), .seen = rig.streamer.SharperRevision()};
    CHECK(late.Redraws(rig, 4) == 0 && rig.streamer.IsUserSettled(late.user, NoPicture));
    CHECK(rig.streamer.SettlingTextures() == 0);
    rig.mips.openError = ErrorCode::None;
    CHECK(late.Redraws(rig, 100) == 1 && rig.streamer.ResidentMips(starved) == 8);
}

// 기다리거나 아직 다시 그리지 않은 그림이 있으면 자리 잡은 것이 아니다. 아무도 보지 않는 World의
// 것은 남을 막지 않는다.
TEST(TextureStreamer_FixedSizeHoldsTheSettling) {
    StreamerRig rig;
    rig.Add(AssetOf(1), 8, 4);
    const TextureUserId user = AddPicture(rig, 1, 128.0f);
    // 텍스처와 그림을 하나씩 센다.
    CHECK(rig.streamer.SettlingTextures() == 2 && rig.streamer.SettlingTextures(MainWorld) == 2);
    rig.Tick(60);
    CHECK(rig.streamer.SettlingTextures() == 1 && rig.streamer.SettlingTextures(MainWorld) == 1);
    CHECK(rig.streamer.SettlingTextures(MainWorld + 1) == 0 && !rig.streamer.IsSettled());
    CHECK(rig.streamer.IsUserSettled(user, NoPicture));
    CHECK(rig.streamer.TakeSharperTextures(user));
    CHECK(rig.streamer.SettlingTextures() == 0 && rig.streamer.IsSettled());

    rig.Add(AssetOf(2), 8, 4);
    const TextureUse use = Fixed(2, 128.0f);
    const TextureUserId hidden = AddPicture(rig, Span<const TextureUse>(&use, 1), MainWorld + 1);
    rig.Tick(60);
    CHECK(rig.streamer.SettlingTextures() == 0 && rig.streamer.IsSettled());
    CHECK(rig.streamer.SettlingTextures(MainWorld + 1) == 1);
    rig.streamer.RemoveUser(hidden);
    CHECK(rig.streamer.SettlingTextures(MainWorld + 1) == 0);
    CHECK(!rig.streamer.TakeSharperTextures(hidden));
}

// 목록을 바꾼다. 크기를 키우면 다시 기다리고, 정한 크기가 없어지면 묻지 않는다.
TEST(TextureStreamer_FixedSizeFollowsTheUses) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1), 11, 4);
    Picture picture{.user = AddPicture(rig, 1, 64.0f)};
    CHECK(picture.Redraws(rig) == 1 && rig.streamer.ResidentMips(texture) == 7);
    SetPicture(rig, picture.user, 1, 256.0f);
    CHECK(picture.Redraws(rig) == 1 && rig.streamer.ResidentMips(texture) == 9);
    SetPicture(rig, picture.user, 1, 256.0f);
    CHECK(picture.Redraws(rig) == 0);

    // 아직 가져가지 않은 것은 목록을 바꿔도 남는다.
    SetPicture(rig, picture.user, 1, 1024.0f);
    rig.Tick(60);
    CHECK(rig.streamer.ResidentMips(texture) == 11);
    SetPicture(rig, picture.user, 1, 1023.0f);
    CHECK(!rig.streamer.TakeSharperTextures(picture.user));
    CHECK(picture.Redraws(rig) == 1);

    const TextureUse seen{.texture = AssetOf(1), .texelFactor = 1.0e6f};
    CHECK(rig.streamer.SetUses(picture.user, Span<const TextureUse>(&seen, 1)));
    CHECK(picture.Redraws(rig) == 0 && rig.streamer.SettlingTextures() == 0);
}

// 자리 잡은 뒤에 가져가지 않은 동안 다시 줄면, 돌아올 때까지 다시 그리라고 하지 않는다.
TEST(TextureStreamer_FixedSizeWaitsAgainBeforeTheRedraw) {
    StreamerRig rig;
    const StreamedTextureId texture = rig.Add(AssetOf(1));
    const TextureUserId user = AddPicture(rig, 1, 512.0f);
    rig.Tick(60);
    LimitTo(rig, 4);
    rig.Tick(200);
    REQUIRE(rig.streamer.ResidentMips(texture) == 4);
    CHECK(!rig.streamer.TakeSharperTextures(user));
    LimitTo(rig, 11);
    rig.Tick(200);
    CHECK(rig.streamer.ResidentMips(texture) == 10 && rig.streamer.TakeSharperTextures(user));
}
