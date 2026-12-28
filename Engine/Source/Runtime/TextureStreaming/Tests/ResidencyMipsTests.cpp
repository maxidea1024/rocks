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

TEST(TextureStreaming_FramesAndHiddenPriority) {
    using rocks::streaming::detail::FramesSince;
    using rocks::streaming::detail::HiddenPriority;
    CHECK(FramesSince(NeverDrawnFrame, 100) == NumericLimits<uint64>::Max());
    CHECK(FramesSince(40, 100) == 60);
    CHECK(FramesSince(100, 100) == 0);
    CHECK(FramesSince(120, 100) == 0);
    CHECK(HiddenPriority(0, 60) == 255);
    CHECK(HiddenPriority(59, 60) == 255);
    CHECK(HiddenPriority(60, 60) == 254);
    CHECK(HiddenPriority(253 * 60, 60) == 2);
    CHECK(HiddenPriority(254 * 60, 60) == 1);
    CHECK(HiddenPriority(NumericLimits<uint64>::Max(), 60) == 1);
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
    // 관찰 지점이 없으면 요구도 없다.
    fixture.input.viewpoints = {};
    CHECK(fixture.Ideal(texture) == 1);
}

TEST(TextureStreaming_ScreenSizeCapAndBoost) {
    Fixture fixture;
    ResidencySettings settings;
    settings.maxEffectiveScreenSize = 1024.0f;
    fixture.Configure(settings);
    const auto texture = fixture.Add(SquareTexture(14));
    const auto use = fixture.Use(texture, UseAt(1.0, 1.0f));
    fixture.view = ViewAt(0.0, 8192.0f);
    CHECK(fixture.Ideal(texture) == 10);
    settings.maxEffectiveScreenSize = 0.0f;
    fixture.Configure(settings);
    CHECK(fixture.Ideal(texture) == 13);

    // boost 4 가운데 1.5까지만 숨은 것에 듣는다. 보이는 것은 4배 전부다.
    fixture.view = ViewAt(0.0, 256.0f, 4.0f);
    fixture.input.drawnFramesKnown = true;
    fixture.input.confirmedFrame = 1000;
    REQUIRE(fixture.planner.ReportUseDrawn(use, 1000));
    fixture.Run();
    CHECK(fixture.Get(texture).visibleMips == 10);
    // 128 × 1.5 × 숨은 축소 0.5 = 96 → mip 8.
    CHECK(fixture.Get(texture).hiddenMips == 8);
    fixture.input.confirmedFrame = 2000;
    CHECK(fixture.Ideal(texture) == 8);
}

TEST(TextureStreaming_VisibleWindowAndHiddenScale) {
    Fixture fixture;
    fixture.input.drawnFramesKnown = true;
    const auto texture = fixture.Add(SquareTexture(11));
    const auto use = fixture.Use(texture, UseAt(1.0, 256.0f));
    // 한 번도 그리지 않았다.
    fixture.input.confirmedFrame = 1000;
    CHECK(fixture.Ideal(texture) == 8);
    CHECK(fixture.Get(texture).visibleMips == 1);
    REQUIRE(fixture.planner.ReportUseDrawn(use, 1000));
    CHECK(fixture.Ideal(texture) == 9);
    fixture.input.confirmedFrame = 1030;
    CHECK(fixture.Ideal(texture) == 9);
    fixture.input.confirmedFrame = 1031;
    CHECK(fixture.Ideal(texture) == 8);
    // 옛 프레임 신호는 새 신호를 되돌리지 않는다.
    REQUIRE(fixture.planner.ReportUseDrawn(use, 1025));
    REQUIRE(fixture.planner.ReportUseDrawn(use, 3));
    CHECK(fixture.Ideal(texture) == 9);
    // 그린 신호를 모르는 렌더러에서는 모두 보인다.
    fixture.input.confirmedFrame = 9000;
    fixture.input.drawnFramesKnown = false;
    CHECK(fixture.Ideal(texture) == 9);
}

TEST(TextureStreaming_UseKinds) {
    Fixture fixture;
    fixture.input.drawnFramesKnown = true;
    fixture.input.confirmedFrame = 1000;
    const auto fixed = fixture.Add(SquareTexture(11));
    fixture.Use(fixed, FixedUse(128.0f));
    const auto full = fixture.Add(SquareTexture(11));
    TextureUseDesc fullDesc;
    fullDesc.kind = StreamingUseKind::FullMips;
    const auto fullUse = fixture.Use(full, fullDesc);
    const auto loaded = fixture.Add(SquareTexture(11));
    TextureUseDesc loadDesc = UseAt(1.0, 16.0f);
    loadDesc.loadFully = true;
    const auto loadedUse = fixture.Use(loaded, loadDesc);
    REQUIRE(fixture.planner.ReportUseDrawn(loadedUse, 1000));

    fixture.Run();
    // 고정 크기는 그린 신호와 관찰 지점에 상관없이 보이는 요구다.
    CHECK(fixture.Get(fixed).visibleMips == 8);
    // 모든 mip: 숨었으면 숨은 요구만 최대다. 숨은 축소를 하지 않는다.
    CHECK(fixture.Get(full).visibleMips == 1 && fixture.Get(full).hiddenMips == 11);
    // 보이는 요구는 화면 크기대로이고, 숨은 요구가 전부다.
    CHECK(fixture.Get(loaded).visibleMips == 5 && fixture.Get(loaded).hiddenMips == 11);

    REQUIRE(fixture.planner.ReportUseDrawn(fullUse, 1000));
    fixture.Run();
    CHECK(fixture.Get(full).visibleMips == 11);

    // 관찰 지점이 없으면 최근에 그린 것만 지킨다. 고정 크기는 그대로다.
    fixture.input.viewpoints = {};
    fixture.Run();
    CHECK(fixture.Get(fixed).idealMips == 8 && !fixture.Get(fixed).unknownUse);
    CHECK(fixture.Get(full).idealMips == 11 && fixture.Get(full).unknownUse);
    CHECK(fixture.Get(loaded).idealMips == 11);
    // 숨은 것의 창이 지나면 한 mip 낮추고, 긴 창이 지나면 놓는다.
    fixture.input.confirmedFrame = 1301;
    fixture.Run();
    CHECK(fixture.Get(full).idealMips == 10 && fixture.Get(full).visibleMips == 1);
    fixture.input.confirmedFrame = 6401;
    fixture.Run();
    CHECK(fixture.Get(full).idealMips == 1 && fixture.Get(loaded).idealMips == 1);
    // 그린 신호가 없으면 기록이 있는 텍스처는 관찰 지점이 생길 때까지 올리지 않는다.
    fixture.input.drawnFramesKnown = false;
    fixture.Run();
    CHECK(fixture.Get(full).idealMips == 1 && !fixture.Get(full).unknownUse);
}

TEST(TextureStreaming_AssetScaleAndLowResolution) {
    Fixture fixture;
    fixture.input.drawnFramesKnown = true;
    fixture.input.confirmedFrame = 1000;
    StreamingTextureDesc desc = SquareTexture(11);
    desc.assetScale = 0.71f;
    const auto texture = fixture.Add(desc);
    // 513 × 0.71 = 364 → mip 10. 계수가 없으면 11이다. 숨은 축소를 막으려고 고정 크기를 쓴다.
    const auto use = fixture.Use(texture, FixedUse(513.0f));
    CHECK(fixture.Ideal(texture) == 10);
    CHECK(!fixture.Get(texture).looksLowResolution);
    // 최대 1024의 1.42배가 문턱이다.
    REQUIRE(fixture.planner.UpdateUse(use, FixedUse(1450.0f)));
    fixture.Run();
    CHECK(!fixture.Get(texture).looksLowResolution);
    REQUIRE(fixture.planner.UpdateUse(use, FixedUse(1460.0f)));
    fixture.Run();
    CHECK(fixture.Get(texture).looksLowResolution);

    // 저해상도로 보이는 것은 숨어도 줄이지 않는다.
    StreamingTextureDesc small = SquareTexture(5);
    const auto lowered = fixture.Add(small);
    const auto loweredUse = fixture.Use(lowered, UseAt(1.0, 16.0f));
    CHECK(fixture.Ideal(lowered) == 4);
    REQUIRE(fixture.planner.UpdateUse(loweredUse, UseAt(1.0, 32.0f)));
    CHECK(fixture.Ideal(lowered) == 5);
    CHECK(fixture.Get(lowered).looksLowResolution);
}

TEST(TextureStreaming_TerrainAndForcedAreNotScaledDown) {
    Fixture fixture;
    fixture.input.drawnFramesKnown = true;
    fixture.input.confirmedFrame = 1000;
    StreamingTextureDesc terrain = SquareTexture(11);
    terrain.terrain = true;
    const auto terrainTexture = fixture.Add(terrain);
    fixture.Use(terrainTexture, UseAt(1.0, 256.0f));
    CHECK(fixture.Ideal(terrainTexture) == 9);

    StreamingTextureDesc forced = SquareTexture(11);
    forced.forceResident = true;
    const auto forcedTexture = fixture.Add(forced);
    fixture.Run();
    // 쓰는 곳이 없어도 모두 올린다. 보이는 요구는 아니다.
    CHECK(fixture.Get(forcedTexture).idealMips == 11);
    CHECK(fixture.Get(forcedTexture).visibleMips == 1);
}

TEST(TextureStreaming_UnknownUseWindows) {
    Fixture fixture;
    fixture.input.confirmedFrame = 10000;
    const auto texture = fixture.Add(SquareTexture(11));
    // 신호가 없는 렌더러: 기록 없는 텍스처는 모두 보이는 것으로 본다.
    CHECK(fixture.Ideal(texture) == 11);
    CHECK(fixture.Get(texture).unknownUse && fixture.Get(texture).visibleMips == 11);

    fixture.input.drawnFramesKnown = true;
    CHECK(fixture.Ideal(texture) == 1);
    CHECK(!fixture.Get(texture).unknownUse);
    REQUIRE(fixture.planner.ReportTextureDrawn(texture, 10000));
    CHECK(fixture.Ideal(texture) == 11);
    fixture.input.confirmedFrame = 10300;
    CHECK(fixture.Ideal(texture) == 11);
    // 짧은 창이 지나면 숨은 요구만 남는다(한 mip 낮다).
    fixture.input.confirmedFrame = 10301;
    CHECK(fixture.Ideal(texture) == 10);
    CHECK(fixture.Get(texture).visibleMips == 1);
    fixture.input.confirmedFrame = 15400;
    CHECK(fixture.Ideal(texture) == 10);
    fixture.input.confirmedFrame = 15401;
    CHECK(fixture.Ideal(texture) == 1);
}

// 쓰는 곳을 빠짐없이 적는 텍스처는 기록이 없으면 아무도 쓰지 않는 것이다. 강제 상주는 그대로
// 듣는다.
TEST(TextureStreaming_CompleteUsesAreNeverUnknown) {
    Fixture fixture;
    StreamingTextureDesc desc = SquareTexture(11);
    desc.usesComplete = true;
    const auto texture = fixture.Add(desc);
    for (const bool known : {false, true}) {
        fixture.input.drawnFramesKnown = known;
        fixture.input.confirmedFrame = 1000;
        REQUIRE(fixture.planner.ReportTextureDrawn(texture, 1000));
        CHECK(fixture.Ideal(texture) == 1 && !fixture.Get(texture).unknownUse);
    }

    fixture.input.drawnFramesKnown = false;
    const auto use = fixture.Use(texture, UseAt(1.0, 16.0f));
    CHECK(fixture.Ideal(texture) == 5);
    REQUIRE(fixture.planner.RemoveUse(use));
    CHECK(fixture.Ideal(texture) == 1);
    desc.forceResident = true;
    REQUIRE(fixture.planner.UpdateTexture(texture, desc));
    CHECK(fixture.Ideal(texture) == 11);
}

TEST(TextureStreaming_RemovedUseDoesNotLookUnknown) {
    Fixture fixture;
    fixture.input.drawnFramesKnown = true;
    fixture.input.confirmedFrame = 1000;
    const auto texture = fixture.Add(SquareTexture(11));
    const auto use = fixture.Use(texture, UseAt(1.0, 16.0f));
    REQUIRE(fixture.planner.ReportTextureDrawn(texture, 1000));
    CHECK(fixture.Ideal(texture) == 4);
    // 마지막 기록을 지운 직후의 그린 신호는 그 기록의 것이다.
    REQUIRE(fixture.planner.RemoveUse(use));
    CHECK(fixture.Ideal(texture) == 1);
    fixture.input.confirmedFrame = 1300;
    REQUIRE(fixture.planner.ReportTextureDrawn(texture, 1300));
    CHECK(fixture.Ideal(texture) == 1);
    // 창이 지난 뒤에도 그려지면 기록을 만들지 않는 쓰임이다.
    fixture.input.confirmedFrame = 1301;
    REQUIRE(fixture.planner.ReportTextureDrawn(texture, 1301));
    CHECK(fixture.Ideal(texture) == 11);
    // 계산 도중에 지워도 같다.
    const auto again = fixture.Use(texture, UseAt(1.0, 16.0f));
    REQUIRE(fixture.planner.Begin(fixture.input));
    REQUIRE(fixture.planner.RemoveUse(again));
    for (uint32 step = 0; step < 5; ++step) {
        REQUIRE(fixture.planner.Advance());
    }
    CHECK(fixture.Get(texture).idealMips == 1);
}

TEST(TextureStreaming_RemovalTimeFollowsTheLastDraw) {
    // 계획이 쉬는 동안 그린 신호가 쌓였다가 기록을 지우면, 옛 확정 프레임이 아니라 마지막으로 그린
    // 프레임을 지운 때로 본다.
    for (const bool reportsTexture : {false, true}) {
        Fixture fixture;
        fixture.input.drawnFramesKnown = true;
        fixture.input.confirmedFrame = 1000;
        const auto texture = fixture.Add(SquareTexture(11));
        const auto use = fixture.Use(texture, UseAt(1.0, 16.0f));
        fixture.Run();
        REQUIRE(fixture.planner.ReportUseDrawn(use, 2000));
        if (reportsTexture) {
            REQUIRE(fixture.planner.ReportTextureDrawn(texture, 2000));
        }

        REQUIRE(fixture.planner.RemoveUse(use));
        REQUIRE(fixture.planner.ReportTextureDrawn(texture, 2000));
        fixture.input.confirmedFrame = 2000;
        CHECK(fixture.Ideal(texture) == 1);
        REQUIRE(fixture.planner.ReportTextureDrawn(texture, 2301));
        fixture.input.confirmedFrame = 2301;
        CHECK(fixture.Ideal(texture) == 11);
    }
}

TEST(TextureStreaming_UnconfirmedDrawsAreRejected) {
    Fixture fixture;
    fixture.input.drawnFramesKnown = true;
    fixture.input.confirmedFrame = 1000;
    const auto texture = fixture.Add(SquareTexture(11));
    const auto use = fixture.Use(texture, UseAt(1.0, 16.0f));
    REQUIRE(fixture.planner.ReportUseDrawn(use, 1005));
    auto begun = fixture.planner.Begin(fixture.input);
    CHECK(!begun && begun.Error() == ErrorCode::InvalidArgument && !fixture.planner.IsRunning());
    fixture.input.confirmedFrame = 1005;
    CHECK(fixture.Ideal(texture) == 5);
    REQUIRE(fixture.planner.ReportTextureDrawn(texture, 1006));
    begun = fixture.planner.Begin(fixture.input);
    CHECK(!begun && begun.Error() == ErrorCode::InvalidArgument);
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
    StreamingTextureDesc desc = SquareTexture(11, 5);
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
