#include "ResidencyTestSupport.h"

#include <Base/InitializerList.h>

#include <TextureStreaming/Private/ResidencyMath.h>

using namespace rocks;
// 필요한 mip 수의 식과 허용 범위 시험이다(Docs/Design/TextureStreaming 4.2·4.3·4.10절, 10절 TX02).
namespace texture_streaming_mips_tests_file {

using namespace rocks::streaming;
using namespace rocks::streaming::residency_test;

TEST(TextureStreaming_MipsForSizeIsExact) {
    using rocks::streaming::detail::MipsForSize;
    CHECK(MipsForSize(0.0, 1, 16) == 1);
    CHECK(MipsForSize(1.0, 1, 16) == 1);
    CHECK(MipsForSize(rocks::streaming::detail::FullMipsSize, 1, 13) == 13);
    // 2의 거듭제곱 바로 아래, 그 값, 바로 위다.
    for (uint32 power = 1; power < 16; ++power) {
        const double size = static_cast<double>(1u << power);
        CHECK(MipsForSize(size * (1.0 - 1e-15), 1, 20) == power + 1);
        CHECK(MipsForSize(size, 1, 20) == power + 1);
        CHECK(MipsForSize(size * (1.0 + 1e-15), 1, 20) == power + 2);
    }

    CHECK(MipsForSize(2.0, 5, 10) == 5);
    CHECK(MipsForSize(4096.0, 5, 10) == 10);
}

TEST(TextureStreaming_HiddenPriorityFallsWithTime) {
    using rocks::streaming::detail::HiddenPriority;
    using rocks::streaming::detail::NeverSeenFrames;
    CHECK(HiddenPriority(0, 60) == 255);
    CHECK(HiddenPriority(59, 60) == 255);
    CHECK(HiddenPriority(60, 60) == 254);
    CHECK(HiddenPriority(253 * 60, 60) == 2);
    CHECK(HiddenPriority(254 * 60, 60) == 1);
    CHECK(HiddenPriority(NeverSeenFrames - 1, 60) == 1);
    CHECK(HiddenPriority(NeverSeenFrames, 60) == 1);
    // 떨어지는 간격이 아무리 길어도 보인 적이 없으면 가장 낮다.
    CHECK(HiddenPriority(NeverSeenFrames, NumericLimits<uint32>::Max()) == 1);
}

TEST(TextureStreaming_DescValidation) {
    CHECK(ValidateStreamingTextureDesc(SquareTexture(1)));
    CHECK(ValidateStreamingTextureDesc(SquareTexture(MaxStreamingMips, MaxStreamingMips)));
    const auto rejected = [](auto&& change) noexcept {
        StreamingTextureDesc desc = SquareTexture(8, 3);
        change(desc);
        const auto valid = ValidateStreamingTextureDesc(desc);
        return !valid && valid.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(rejected([](StreamingTextureDesc& desc) { desc.mipCount = 0; }));
    CHECK(rejected([](StreamingTextureDesc& desc) { desc.mipCount = MaxStreamingMips + 1; }));
    CHECK(rejected([](StreamingTextureDesc& desc) { desc.residentTailMips = 0; }));
    CHECK(rejected([](StreamingTextureDesc& desc) { desc.residentTailMips = 9; }));
    CHECK(rejected([](StreamingTextureDesc& desc) { desc.optionalMips = 6; }));
    CHECK(!rejected([](StreamingTextureDesc& desc) { desc.optionalMips = 5; }));
    CHECK(rejected([](StreamingTextureDesc& desc) { desc.assetScale = 0.0f; }));
    CHECK(rejected([](StreamingTextureDesc& desc) { desc.assetScale = -1.0f; }));
    CHECK(rejected(
        [](StreamingTextureDesc& desc) { desc.assetScale = NumericLimits<float>::Max() * 2.0f; }));
    CHECK(rejected([](StreamingTextureDesc& desc) { desc.mipBytes[0] = 0; }));
    CHECK(rejected([](StreamingTextureDesc& desc) { desc.mipBytes[7] = desc.mipBytes[6] - 1; }));
    // 쓰지 않는 칸은 보지 않는다.
    CHECK(!rejected([](StreamingTextureDesc& desc) { desc.mipBytes[8] = 0; }));
}

TEST(TextureStreaming_SizeFollowsDistanceToBounds) {
    Fixture fixture;
    const auto texture = fixture.Add(SquareTexture(11));
    // 표면까지 거리 100, 계수 51200 → 512 texel → mip 10.
    const auto use = fixture.Use(texture, UseAt(150.0, 51200.0f, 50.0));
    CHECK(fixture.Ideal(texture) == 10);
    REQUIRE(fixture.planner.UpdateUse(use, UseAt(149.0, 51200.0f, 50.0)));
    CHECK(fixture.Ideal(texture) == 11);
    REQUIRE(fixture.planner.UpdateUse(use, UseAt(250.0, 51200.0f, 50.0)));
    CHECK(fixture.Ideal(texture) == 9);
    // 물체 안에 있으면 거리는 1로 본다.
    REQUIRE(fixture.planner.UpdateUse(use, UseAt(0.0, 16.0f, 50.0)));
    CHECK(fixture.Ideal(texture) == 5);
    // UV 밀도를 두 배로 하면 한 mip 는다.
    REQUIRE(fixture.planner.UpdateUse(use, UseAt(0.0, 32.0f, 50.0)));
    CHECK(fixture.Ideal(texture) == 6);
    // 세 축의 거리를 합친다: (3, 4, 12) → 13.
    TextureUseDesc corner = UseAt(0.0, 13.0f * 64.0f);
    corner.bounds = Box<double>(Vector3<double>(3.0, -9.0, 12.0), Vector3<double>(8.0, -4.0, 20.0));
    REQUIRE(fixture.planner.UpdateUse(use, corner));
    CHECK(fixture.Ideal(texture) == 7);
}

TEST(TextureStreaming_LargestDemandOfViewpointsAndUsesWins) {
    Fixture fixture;
    const auto texture = fixture.Add(SquareTexture(11));
    fixture.Use(texture, UseAt(1000.0, 64000.0f));
    CHECK(fixture.Ideal(texture) == 7);
    // 가까운 지점이 더해지면 그쪽이 이긴다. 순서는 상관없다.
    const StreamingViewpoint near[] = {ViewAt(0.0), ViewAt(750.0)};
    const StreamingViewpoint reversed[] = {ViewAt(750.0), ViewAt(0.0)};
    fixture.input.viewpoints = Span<const StreamingViewpoint>(near, 2);
    CHECK(fixture.Ideal(texture) == 9);
    fixture.input.viewpoints = Span<const StreamingViewpoint>(reversed, 2);
    CHECK(fixture.Ideal(texture) == 9);
    // 해상도를 두 배로 하면 한 mip 는다.
    const StreamingViewpoint wide[] = {ViewAt(750.0, 4.0f)};
    fixture.input.viewpoints = Span<const StreamingViewpoint>(wide, 1);
    CHECK(fixture.Ideal(texture) == 10);
    // 기록이 여럿이면 큰 요구가 이긴다.
    fixture.Use(texture, UseAt(850.0, 102400.0f));
    CHECK(fixture.Ideal(texture) == 11);
    // 관찰 지점이 없어지면 앞에서 잰 것을 지킨다.
    fixture.input.viewpoints = {};
    CHECK(fixture.Ideal(texture) == 11);
}

TEST(TextureStreaming_ScreenSizeCapAndBoost) {
    Fixture fixture;
    ResidencySettings settings;
    settings.maxEffectiveScreenSize = 1024.0f;
    fixture.Configure(settings);
    const auto texture = fixture.Add(SquareTexture(14));
    fixture.Use(texture, UseToward(Front, 1.0f));
    fixture.view = ViewAt(0.0, 8192.0f);
    CHECK(fixture.Ideal(texture) == 10);
    settings.maxEffectiveScreenSize = 0.0f;
    fixture.Configure(settings);
    CHECK(fixture.Ideal(texture) == 13);

    // boost 4 가운데 1.5까지만 숨은 것에 듣는다. 보이는 것은 4배 전부다.
    fixture.view = ViewAt(0.0, 256.0f, 4.0f);
    fixture.Look(Front);
    CHECK(fixture.Get(texture).visibleMips == 10);
    // 128 × 1.5 × 숨은 축소 0.5 = 96 → mip 8.
    CHECK(fixture.Get(texture).hiddenMips == 8);
    fixture.Look(Back, 31);
    CHECK(fixture.Get(texture).idealMips == 8);
}

TEST(TextureStreaming_VisibleWindowAndHiddenScale) {
    Fixture fixture;
    const auto texture = fixture.Add(SquareTexture(11));
    fixture.Use(texture, UseToward(Front, 256.0f));
    const auto looksAfter = [&](const Vector3<double>& direction, uint32 frames) noexcept {
        fixture.Look(direction, frames);
        return fixture.Get(texture).idealMips;
    };
    // 한 번도 보지 않았다. 처음부터 숨은 것이다.
    CHECK(looksAfter(Back, 0) == 8);
    CHECK(fixture.Get(texture).visibleMips == 1);
    CHECK(fixture.planner.Stats().expiringUses == 0);
    // 보면 바로 보이는 것이다.
    CHECK(looksAfter(Front, 5) == 9);
    CHECK(fixture.planner.Stats().expiringUses == 0);
    // 벗어나도 30프레임까지는 보이는 것으로 친다. 계산을 몇 번에 나눠 해도 같다.
    CHECK(looksAfter(Back, 5) == 9);
    CHECK(fixture.planner.Stats().expiringUses == 1);
    CHECK(looksAfter(Back, 25) == 9);
    CHECK(fixture.planner.Stats().expiringUses == 1);
    CHECK(looksAfter(Back, 0) == 9);
    CHECK(looksAfter(Back, 1) == 8);
    CHECK(fixture.Get(texture).visibleMips == 1);
    CHECK(fixture.planner.Stats().expiringUses == 0);
    CHECK(looksAfter(Front, 1000) == 9);
    // 한꺼번에 31프레임이 지나도 같다.
    CHECK(looksAfter(Back, 31) == 8);
    // 아주 오래 지나도 "보인 적이 없음"이 되거나 되돌아오지 않는다.
    CHECK(looksAfter(Back, NumericLimits<uint32>::Max()) == 8);
    CHECK(looksAfter(Back, NumericLimits<uint32>::Max()) == 8);
    CHECK(fixture.Get(texture).retentionPriority == 512 + 256 + 1);
    // 절두체가 없는 관찰 지점은 모든 것을 본다.
    fixture.view.frustum = {};
    CHECK(fixture.Ideal(texture) == 9);

    // 창이 0이면 벗어난 바로 다음 프레임에 숨는다.
    ResidencySettings settings;
    settings.visibleFrames = 0;
    fixture.Configure(settings);
    CHECK(looksAfter(Back, 0) == 9 && fixture.planner.Stats().expiringUses == 1);
    CHECK(looksAfter(Back, 1) == 8 && fixture.planner.Stats().expiringUses == 0);
}

TEST(TextureStreaming_FrustumTestsTheWholeBounds) {
    Fixture fixture;
    fixture.view = ViewAt(1000.0);
    const auto texture = fixture.Add(SquareTexture(11));
    const auto use = fixture.Use(texture, UseAt(1200.0, 25600.0f, 50.0));
    const auto isSeen = [&](const ConvexVolume<double>& frustum) noexcept {
        fixture.view.frustum = frustum;
        fixture.input.elapsedFrames = 1000;
        fixture.Run();
        return fixture.Get(texture).visibleMips > 1;
    };
    // 평면은 관찰 지점에서 본 상대 좌표다. 물체는 150에서 250까지다.
    CHECK(isSeen(LooksToward(Front, 249.0)));
    CHECK(!isSeen(LooksToward(Front, 251.0)));
    CHECK(isSeen(LooksToward(Back, -151.0)));
    CHECK(!isSeen(LooksToward(Back, -149.0)));
    // 비스듬한 평면은 가장 가까운 모서리로 잰다: (250 + 50) ÷ √2 = 212.1.
    const double slope = 0.70710678118654752;
    CHECK(isSeen(LooksToward(Vector3<double>(slope, slope, 0.0), 212.0)));
    CHECK(!isSeen(LooksToward(Vector3<double>(slope, slope, 0.0), 212.3)));
    CHECK(isSeen(LooksToward(Vector3<double>(slope, 0.0, -slope), 212.0)));
    CHECK(!isSeen(LooksToward(Vector3<double>(slope, 0.0, -slope), 212.3)));
    // 모든 평면의 안쪽이어야 한다.
    ConvexVolume<double> slab = LooksToward(Front, 100.0);
    slab.planes[1] = Plane<double>(Back, -300.0);
    slab.planeCount = 2;
    CHECK(isSeen(slab));
    slab.planes[1] = Plane<double>(Back, -120.0);
    CHECK(!isSeen(slab));
    slab.planes[1] = Plane<double>(Side, 60.0);
    CHECK(!isSeen(slab));
    // 여유만큼은 더 보인다. 요구 크기는 그대로다.
    TextureUseDesc wide = UseAt(1200.0, 25600.0f, 50.0);
    wide.boundsMargin = 11.0f;
    CHECK(isSeen(LooksToward(Front, 200.0)));
    const uint32 mips = fixture.Get(texture).visibleMips;
    REQUIRE(fixture.planner.UpdateUse(use, wide));
    CHECK(isSeen(slab) && fixture.Get(texture).visibleMips == mips);
    wide.boundsMargin = 9.0f;
    REQUIRE(fixture.planner.UpdateUse(use, wide));
    CHECK(!isSeen(slab));
}

TEST(TextureStreaming_AnyViewpointMakesAUseVisible) {
    Fixture fixture;
    const auto texture = fixture.Add(SquareTexture(11));
    fixture.Use(texture, UseAt(100.0, 25600.0f));
    // 가까운 지점은 등지고 있고, 먼 지점이 본다. 크기는 가까운 쪽이 정한다.
    StreamingViewpoint views[] = {ViewAt(0.0), ViewAt(-900.0)};
    views[0].frustum = LooksToward(Back);
    views[1].frustum = LooksToward(Front);
    fixture.input.viewpoints = Span<const StreamingViewpoint>(views, 2);
    CHECK(fixture.Ideal(texture) == 9);
    CHECK(fixture.Get(texture).visibleMips == 9);
    views[1].frustum = LooksToward(Back);
    fixture.input.elapsedFrames = 31;
    CHECK(fixture.Ideal(texture) == 8);
    CHECK(fixture.Get(texture).visibleMips == 1);
}

TEST(TextureStreaming_WorldsAreJudgedApart) {
    Fixture fixture;
    const auto shared = fixture.Add(SquareTexture(11));
    const auto level = fixture.Add(SquareTexture(11));
    TextureUseDesc levelUse = UseToward(Front, 256.0f);
    levelUse.world = 1;
    fixture.Use(level, levelUse);
    fixture.Use(shared, levelUse);
    TextureUseDesc previewUse = UseToward(Front, 16.0f);
    previewUse.world = 2;
    fixture.Use(shared, previewUse);

    // 레벨을 등지고 있는 지점과, 같은 자리에서 앞을 보는 미리보기의 지점이다.
    StreamingViewpoint views[] = {ViewAt(0.0), ViewAt(0.0)};
    views[0].world = 1;
    views[0].frustum = LooksToward(Back);
    views[1].world = 2;
    fixture.input.viewpoints = Span<const StreamingViewpoint>(views, 2);
    fixture.Run();
    CHECK(fixture.Get(level).visibleMips == 1 && fixture.Get(level).hiddenMips == 8);
    CHECK(fixture.Get(shared).visibleMips == 5 && fixture.Get(shared).hiddenMips == 8);

    // 레벨을 보다가 그 지점이 없어졌다. 미리보기만 남아도 레벨의 기록은 보이던 그대로다.
    views[0].frustum = {};
    fixture.Run();
    CHECK(fixture.Get(level).visibleMips == 9);
    fixture.input.viewpoints = Span<const StreamingViewpoint>(views + 1, 1);
    fixture.input.elapsedFrames = 100000;
    fixture.Run();
    CHECK(fixture.Get(level).visibleMips == 9 && !fixture.Get(level).sizeUnknown);
    CHECK(fixture.planner.Stats().expiringUses == 0);
    // 돌아왔는데 등지고 있으면 그때부터 센다.
    views[0].frustum = LooksToward(Back);
    fixture.input.viewpoints = Span<const StreamingViewpoint>(views, 2);
    fixture.input.elapsedFrames = 30;
    fixture.Run();
    CHECK(fixture.Get(level).visibleMips == 9 && fixture.planner.Stats().expiringUses == 2);
    fixture.input.elapsedFrames = 1;
    fixture.Run();
    CHECK(fixture.Get(level).visibleMips == 1 && fixture.planner.Stats().expiringUses == 0);
}

// 관찰 지점이 있은 적이 없는 World의 기록은 크기를 모른다. 지금 있는 mip을 지킨다.
TEST(TextureStreaming_UnmeasuredUseKeepsItsMips) {
    Fixture fixture;
    ResidencyPlanner& planner = fixture.planner;
    fixture.input.viewpoints = {};
    const auto loaded = fixture.Add(SquareTexture(11), 7);
    const auto rising = fixture.Add(SquareTexture(11), 1);
    const auto tail = fixture.Add(SquareTexture(11, 3), 3);
    REQUIRE(planner.SetResidency(rising, 1, 6));
    const TextureUseDesc desc = UseToward(Front, 256.0f);
    fixture.Use(loaded, desc);
    fixture.Use(rising, desc);
    fixture.Use(tail, desc);
    // 예산이 남아서 지키는 것과 구별되게 한다.
    ResidencySettings settings;
    settings.marginBytes = 0;
    settings.poolBytes = SquareTexture(11).BytesFor(7) + SquareTexture(11).BytesFor(6) +
                         SquareTexture(11, 3).BytesFor(3);
    fixture.Configure(settings);
    fixture.Run();
    CHECK(fixture.Get(loaded).idealMips == 7 && fixture.Get(loaded).sizeUnknown);
    CHECK(fixture.Get(rising).idealMips == 6 && fixture.Get(tail).idealMips == 3);
    CHECK(planner.StreamIns().Size() == 0 && planner.StreamOuts().Size() == 0 &&
          planner.Cancellations().Size() == 0);
    // 보이는 것과 같은 등급이다.
    CHECK(fixture.Get(loaded).retentionPriority == 1024 + 512 + 256);

    // 크기를 아는 큰 기록이 있으면 그만큼 올린다.
    fixture.Use(loaded, FixedUse(512.0f));
    fixture.Run();
    CHECK(fixture.Get(loaded).idealMips == 10 && fixture.Get(loaded).sizeUnknown);
    // 관찰 지점이 생기면 안다.
    fixture.input.viewpoints = Span<const StreamingViewpoint>(&fixture.view, 1);
    fixture.Run();
    CHECK(fixture.Get(rising).idealMips == 9 && !fixture.Get(rising).sizeUnknown);
}

// 자리를 다시 쓴 기록과 종류를 바꾼 기록은 앞의 값을 물려받지 않는다.
TEST(TextureStreaming_ReusedUseStartsOver) {
    Fixture fixture;
    ResidencyPlanner& planner = fixture.planner;
    const auto texture = fixture.Add(SquareTexture(11));
    const auto first = fixture.Use(texture, UseToward(Front, 256.0f));
    fixture.Look(Front);
    CHECK(fixture.Get(texture).visibleMips == 9);
    REQUIRE(planner.RemoveUse(first));
    const auto second = fixture.Use(texture, UseToward(Front, 256.0f));
    CHECK(second.slot.index == first.slot.index);
    // 앞 기록은 방금까지 보였지만, 새 기록은 본 적이 없다.
    fixture.Look(Back, 1);
    CHECK(fixture.Get(texture).visibleMips == 1 && planner.Stats().expiringUses == 0);

    // 같은 기록의 값만 바꾸면 보인 때가 남는다.
    fixture.Look(Front);
    REQUIRE(planner.UpdateUse(second, UseToward(Front, 512.0f)));
    fixture.Look(Back, 1);
    CHECK(fixture.Get(texture).visibleMips == 10 && planner.Stats().expiringUses == 1);

    // 종류가 바뀌면 크기는 모르는 것이 되고, 보인 때는 남는다.
    TextureUseDesc unsized = UseToward(Front, 0.0f);
    unsized.kind = StreamingUseKind::Unsized;
    fixture.Look(Front);
    REQUIRE(planner.UpdateUse(second, unsized));
    fixture.Look(Back, 1);
    CHECK(fixture.Get(texture).visibleMips == 11);
    fixture.input.viewpoints = {};
    REQUIRE(planner.UpdateUse(second, UseToward(Front, 512.0f)));
    fixture.Run();
    CHECK(fixture.Get(texture).idealMips == 1 && fixture.Get(texture).sizeUnknown);
    // 고정 크기였던 기록은 보이는 것으로 친다.
    REQUIRE(planner.UpdateUse(second, FixedUse(8.0f)));
    fixture.Run();
    CHECK(fixture.Get(texture).visibleMips == 4 && !fixture.Get(texture).sizeUnknown);
}

TEST(TextureStreaming_UseKinds) {
    Fixture fixture;
    const auto fixed = fixture.Add(SquareTexture(11));
    TextureUseDesc fixedDesc = FixedUse(128.0f);
    // 고정 크기는 자리와 World를 보지 않는다.
    fixedDesc.world = 9;
    fixture.Use(fixed, fixedDesc);
    const auto full = fixture.Add(SquareTexture(11));
    TextureUseDesc fullDesc = UseToward(Side, 0.0f);
    fullDesc.kind = StreamingUseKind::FullMips;
    fixture.Use(full, fullDesc);
    const auto loaded = fixture.Add(SquareTexture(11));
    TextureUseDesc loadDesc = UseToward(Front, 16.0f);
    loadDesc.loadFully = true;
    fixture.Use(loaded, loadDesc);

    fixture.Look(Front);
    CHECK(fixture.Get(fixed).visibleMips == 8);
    // 모든 mip: 숨었으면 숨은 요구만 최대다. 숨은 축소를 하지 않는다.
    CHECK(fixture.Get(full).visibleMips == 1 && fixture.Get(full).hiddenMips == 11);
    CHECK(!fixture.Get(full).looksLowResolution);
    // 보이는 요구는 화면 크기대로이고, 숨은 요구가 전부다.
    CHECK(fixture.Get(loaded).visibleMips == 5 && fixture.Get(loaded).hiddenMips == 11);
    fixture.Look(Side);
    CHECK(fixture.Get(full).visibleMips == 11);

    // 관찰 지점이 없어도 고정 크기와 모든 mip은 요구한다.
    fixture.input.viewpoints = {};
    const auto late = fixture.Add(SquareTexture(11));
    fixture.Use(late, fullDesc);
    fixture.Run();
    CHECK(fixture.Get(fixed).idealMips == 8 && !fixture.Get(fixed).sizeUnknown);
    CHECK(fixture.Get(full).visibleMips == 11);
    CHECK(fixture.Get(late).visibleMips == 1 && fixture.Get(late).idealMips == 11);
    CHECK(!fixture.Get(late).sizeUnknown);
    CHECK(fixture.Get(loaded).idealMips == 11);
}

TEST(TextureStreaming_UnsizedUsesDecideAlone) {
    Fixture fixture;
    ResidencyPlanner& planner = fixture.planner;
    const auto texture = fixture.Add(SquareTexture(11));
    TextureUseDesc desc = UseToward(Front, 0.0f);
    desc.kind = StreamingUseKind::Unsized;
    const auto use = fixture.Use(texture, desc);
    // 본 적이 없으면 최소다.
    fixture.Look(Back);
    CHECK(fixture.Get(texture).idealMips == 1 && !fixture.Get(texture).sizeUnknown);
    CHECK(fixture.Get(texture).retentionPriority == 1);
    fixture.Look(Front);
    CHECK(fixture.Get(texture).visibleMips == 11);
    fixture.Look(Back, 30);
    CHECK(fixture.Get(texture).visibleMips == 11 && planner.Stats().expiringUses == 1);
    // 숨은 뒤에는 한 mip 낮고, 오래 지나도 그대로다.
    fixture.Look(Back, 1);
    CHECK(fixture.Get(texture).visibleMips == 1 && fixture.Get(texture).hiddenMips == 10);
    fixture.Look(Back, 1000000);
    CHECK(fixture.Get(texture).idealMips == 10);

    // 다른 종류의 기록이 하나라도 있으면 그것만으로 정한다. 그것이 숨었어도 그렇다.
    const auto sized = fixture.Use(texture, UseToward(Side, 16.0f));
    fixture.Look(Front);
    CHECK(fixture.Get(texture).idealMips == 4 && fixture.Get(texture).visibleMips == 1);
    REQUIRE(planner.RemoveUse(sized));
    fixture.Look(Front);
    CHECK(fixture.Get(texture).visibleMips == 11);

    // 크기를 정하지 않는 것끼리는 하나라도 보이면 된다.
    TextureUseDesc other = desc;
    other.bounds = UseToward(Side, 0.0f).bounds;
    fixture.Use(texture, other);
    fixture.Look(Side, 31);
    CHECK(fixture.Get(texture).visibleMips == 11);
    // 기록이 없으면 아무도 쓰지 않는 것이다.
    REQUIRE(planner.RemoveUse(use));
    const auto unused = fixture.Add(SquareTexture(11));
    fixture.Look(Side);
    CHECK(fixture.Get(unused).idealMips == 1 && !fixture.Get(unused).sizeUnknown);

    // 관찰 지점이 있은 적이 없으면 지금 있는 mip을 지킨다. 크기를 아는 기록이 있으면 지키지 않는다.
    fixture.input.viewpoints = {};
    const auto kept = fixture.Add(SquareTexture(11), 6);
    fixture.Use(kept, desc);
    fixture.Run();
    CHECK(fixture.Get(kept).idealMips == 6 && fixture.Get(kept).sizeUnknown);
    fixture.Use(kept, FixedUse(4.0f));
    fixture.Run();
    CHECK(fixture.Get(kept).idealMips == 3 && !fixture.Get(kept).sizeUnknown);
}

// 자리를 모르는 사용자가 쓰는 텍스처는 늘 보이는 것이다.
TEST(TextureStreaming_UsedAnywhereIsAlwaysVisible) {
    Fixture fixture;
    StreamingTextureDesc desc = SquareTexture(11);
    desc.usedAnywhere = true;
    const auto texture = fixture.Add(desc);
    CHECK(fixture.Ideal(texture) == 11);
    CHECK(fixture.Get(texture).visibleMips == 11);
    fixture.Use(texture, UseToward(Front, 16.0f));
    fixture.Look(Back, 1000);
    CHECK(fixture.Get(texture).visibleMips == 11);
    CHECK(!fixture.Get(texture).looksLowResolution);
    fixture.input.viewpoints = {};
    CHECK(fixture.Ideal(texture) == 11);
    desc.usedAnywhere = false;
    REQUIRE(fixture.planner.UpdateTexture(texture, desc));
    CHECK(fixture.Ideal(texture) == 4);
}

TEST(TextureStreaming_AssetScaleAndLowResolution) {
    Fixture fixture;
    StreamingTextureDesc desc = SquareTexture(11);
    desc.assetScale = 0.71f;
    const auto texture = fixture.Add(desc);
    // 513 × 0.71 = 364 → mip 10. 계수가 없으면 11이다. 모든 것이 보이므로 숨은 축소는 없다.
    const auto use = fixture.Use(texture, UseToward(Front, 513.0f));
    CHECK(fixture.Ideal(texture) == 10);
    CHECK(!fixture.Get(texture).looksLowResolution);
    // 최대 1024의 1.42배가 문턱이다.
    REQUIRE(fixture.planner.UpdateUse(use, UseToward(Front, 1450.0f)));
    fixture.Run();
    CHECK(!fixture.Get(texture).looksLowResolution);
    REQUIRE(fixture.planner.UpdateUse(use, UseToward(Front, 1460.0f)));
    fixture.Run();
    CHECK(fixture.Get(texture).looksLowResolution);

    // 저해상도로 보이는 것은 숨어도 줄이지 않는다.
    StreamingTextureDesc small = SquareTexture(5);
    const auto lowered = fixture.Add(small);
    const auto loweredUse = fixture.Use(lowered, UseToward(Front, 16.0f));
    fixture.view.frustum = LooksToward(Back);
    CHECK(fixture.Ideal(lowered) == 4);
    REQUIRE(fixture.planner.UpdateUse(loweredUse, UseToward(Front, 32.0f)));
    CHECK(fixture.Ideal(lowered) == 5);
    CHECK(fixture.Get(lowered).looksLowResolution);
}

// 정해진 크기로 그리는 곳은 assetScale 없이 그 크기를 그대로 받는다. 거리로 잰 기록과는 큰 쪽이
// 듣는다. 화면에서 저해상도로 보이는지는 거리로 잰 기록만 정한다.
TEST(TextureStreaming_FixedSizeIsNotScaled) {
    Fixture fixture;
    StreamingTextureDesc desc = SquareTexture(11);
    desc.assetScale = 0.6f;
    const auto texture = fixture.Add(desc);
    const auto fixed = fixture.Use(texture, FixedUse(256.0f));
    CHECK(fixture.Ideal(texture) == 9);
    // 관찰 지점이 없어도, 다른 곳을 보아도 같다.
    fixture.Look(Back, 1000);
    CHECK(fixture.Get(texture).visibleMips == 9);

    fixture.view.frustum = {};
    const auto seen = fixture.Use(texture, UseToward(Front, 400.0f));
    CHECK(fixture.Ideal(texture) == 9);
    REQUIRE(fixture.planner.UpdateUse(seen, UseToward(Front, 800.0f)));
    CHECK(fixture.Ideal(texture) == 10);
    REQUIRE(fixture.planner.UpdateUse(fixed, FixedUse(NumericLimits<float>::Max())));
    CHECK(fixture.Ideal(texture) == 11);
    CHECK(!fixture.Get(texture).looksLowResolution);
    REQUIRE(fixture.planner.RemoveUse(seen));
    fixture.input.viewpoints = {};
    CHECK(fixture.Ideal(texture) == 11);
}

TEST(TextureStreaming_MipsForSizeOfATexture) {
    const StreamingTextureDesc desc = SquareTexture(11, 4);
    CHECK(desc.MipsForSize(512.0) == 10 && desc.MipsForSize(513.0) == 11);
    CHECK(desc.MipsForSize(4096.0) == 11 && desc.MipsForSize(1.0) == 4);
}

TEST(TextureStreaming_TerrainAndForcedAreNotScaledDown) {
    Fixture fixture;
    fixture.view.frustum = LooksToward(Back);
    StreamingTextureDesc terrain = SquareTexture(11);
    terrain.terrain = true;
    const auto terrainTexture = fixture.Add(terrain);
    fixture.Use(terrainTexture, UseToward(Front, 256.0f));
    CHECK(fixture.Ideal(terrainTexture) == 9);

    StreamingTextureDesc forced = SquareTexture(11);
    forced.forceResident = true;
    const auto forcedTexture = fixture.Add(forced);
    fixture.Run();
    // 쓰는 곳이 없어도 모두 올린다. 보이는 요구는 아니다.
    CHECK(fixture.Get(forcedTexture).idealMips == 11);
    CHECK(fixture.Get(forcedTexture).visibleMips == 1);
}

TEST(TextureStreaming_MaximumLimits) {
    Fixture fixture;
    const auto maximum = [&fixture](const StreamingTextureDesc& desc, uint32 resident) noexcept {
        const auto texture = fixture.Add(desc, resident);
        fixture.Run();
        const TextureResidency result = fixture.Get(texture);
        CHECK(fixture.planner.RemoveTexture(texture));
        return result;
    };

    StreamingTextureDesc desc = SquareTexture(11, 5);
    CHECK(maximum(desc, 5).maxMips == 11 && maximum(desc, 5).limits == MipLimitReason::None);

    desc.mipBias = 2;
    desc.cinematicMips = 1;
    CHECK(maximum(desc, 5).maxMips == 8 && maximum(desc, 5).limits == MipLimitReason::Bias);
    desc.useCinematicMips = true;
    CHECK(maximum(desc, 5).maxMips == 8);
    desc.forceResident = true;
    CHECK(maximum(desc, 5).maxMips == 9);
    desc.mipBias = NumericLimits<uint32>::Max();
    CHECK(maximum(desc, 5).maxMips == 5 && maximum(desc, 5).minMips == 5);

    // 시네마틱 mip과 등급의 bias는 그룹의 상한에 이미 들어 있고, 전역 값은 그 뒤에 더 뺀다.
    desc = SquareTexture(11, 5);
    desc.groupMaxMips = 9;
    CHECK(maximum(desc, 5).maxMips == 9 && maximum(desc, 5).limits == MipLimitReason::Bias);
    desc.cinematicMips = 1;
    desc.mipBias = 1;
    CHECK(maximum(desc, 5).maxMips == 9);
    desc.mipBias = 2;
    CHECK(maximum(desc, 5).maxMips == 8);
    desc.globalMipBias = 2;
    CHECK(maximum(desc, 5).maxMips == 6);
    desc.globalMipBias = NumericLimits<uint32>::Max();
    CHECK(maximum(desc, 5).maxMips == 5);
    desc = SquareTexture(11, 5);
    desc.globalMipBias = 1;
    CHECK(maximum(desc, 5).maxMips == 10 && maximum(desc, 5).limits == MipLimitReason::Bias);
    desc.globalMipBias = 0;
    desc.groupMaxMips = 2;
    CHECK(maximum(desc, 5).maxMips == 5);
    desc.groupMaxMips = 40;
    CHECK(maximum(desc, 5).maxMips == 11 && maximum(desc, 5).limits == MipLimitReason::None);

    desc = SquareTexture(11, 5);
    desc.optionalMips = 2;
    CHECK(maximum(desc, 9).maxMips == 9);
    CHECK(maximum(desc, 9).limits == MipLimitReason::OptionalMips);
    desc.optionalMipsAvailable = true;
    // 필수 mip이 다 상주해야 선택 mip을 요구한다.
    CHECK(maximum(desc, 8).maxMips == 9);
    CHECK(maximum(desc, 9).maxMips == 11);
    desc.mipBias = 3;
    CHECK(maximum(desc, 5).maxMips == 8 && maximum(desc, 5).limits == MipLimitReason::Bias);

    desc = SquareTexture(11, 5);
    desc.streamedMips = 3;
    CHECK(maximum(desc, 5).minMips == 8);
    desc.streamedMips = 100;
    CHECK(maximum(desc, 5).minMips == 5);
    desc.streamedMips = 0;
    CHECK(maximum(desc, 5).minMips == 5);
    desc.streamedMips = 1;
    desc.mipBias = 4;
    CHECK(maximum(desc, 5).minMips == 7 && maximum(desc, 5).maxMips == 7);
}

TEST(TextureStreaming_FixedDistanceReplacesTheDistance) {
    Fixture fixture;
    StreamingTextureDesc desc = SquareTexture(13, 1);
    desc.assetScale = 1.0f;
    const auto texture = fixture.Add(desc);
    // 폭 2048 texel이 덮는 길이가 1024 cm인 직교 view다. 멀리 있어도 크기가 같다.
    constexpr float OrthoWidth = 1024.0f;
    const auto use = fixture.Use(texture, UseAt(1000000.0, 512.0f));
    StreamingViewpoint view = ViewAt(0.0, 2048.0f);
    view.fixedDistance = OrthoWidth * 0.5f;
    fixture.input.viewpoints = Span<const StreamingViewpoint>(&view, 1);
    fixture.Run();
    // 필요한 크기 = 계수 512 × 2048 ÷ 1024 = 1024 texel이다.
    CHECK(fixture.Get(texture).idealMips == 11);

    REQUIRE(fixture.planner.UpdateUse(use, UseAt(1.0, 512.0f)));
    fixture.Run();
    CHECK(fixture.Get(texture).idealMips == 11);

    // 2 cm보다 좁은 view도 그 폭대로다. 거리의 하한(1 cm)은 bounds까지의 거리에만 쓴다.
    REQUIRE(fixture.planner.UpdateUse(use, UseAt(1.0, 0.25f)));
    view.fixedDistance = 0.25f;
    fixture.Run();
    // 필요한 크기 = 0.25 × 2048 ÷ 0.5 = 1024 texel이다.
    CHECK(fixture.Get(texture).idealMips == 11);

    view.fixedDistance = -1.0f;
    auto refused = fixture.planner.Begin(fixture.input);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
}

TEST(TextureStreaming_FailureLowersMaximumUntilCleared) {
    Fixture fixture;
    StreamingTextureDesc desc = UsedAnywhere(SquareTexture(11, 5));
    const auto texture = fixture.Add(desc, 7);
    REQUIRE(fixture.planner.ReportFailure(texture, 10));
    CHECK(fixture.Ideal(texture) == 9);
    CHECK(fixture.Get(texture).limits == MipLimitReason::Failure);
    // 더 큰 실패는 앞의 상한을 늦추지 않는다.
    REQUIRE(fixture.planner.ReportFailure(texture, 11));
    CHECK(fixture.Ideal(texture) == 9);
    REQUIRE(fixture.planner.SetResidency(texture, 5, 5));
    REQUIRE(fixture.planner.ReportFailure(texture, 6));
    CHECK(fixture.Ideal(texture) == 5);
    // 같은 판의 갱신은 풀지 않고, 새 판은 푼다.
    REQUIRE(fixture.planner.UpdateTexture(texture, desc));
    CHECK(fixture.Ideal(texture) == 5);
    desc.revision = 2;
    REQUIRE(fixture.planner.UpdateTexture(texture, desc));
    CHECK(fixture.Ideal(texture) == 11);

    REQUIRE(fixture.planner.ReportFailure(texture, 8));
    REQUIRE(fixture.planner.ClearFailures(texture));
    CHECK(fixture.Ideal(texture) == 11);
    REQUIRE(fixture.planner.ReportFailure(texture, 8));
    fixture.planner.ClearAllFailures();
    CHECK(fixture.Ideal(texture) == 11);
    for (const uint32 mips : {0u, 4u, 5u, 12u}) {
        auto reported = fixture.planner.ReportFailure(texture, mips);
        CHECK(!reported && reported.Error() == ErrorCode::InvalidArgument);
    }
}

} // namespace texture_streaming_mips_tests_file
