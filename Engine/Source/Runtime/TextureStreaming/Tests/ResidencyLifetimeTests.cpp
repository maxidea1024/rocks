#include "ResidencyTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
// 상주 계획의 등록·삭제·오류 시험이다(Docs/Design/TextureStreaming 4.8·4.10절).
namespace texture_streaming_lifetime_tests_file {

using namespace rocks::streaming;
using namespace rocks::streaming::residency_test;

namespace {

template <class T>
bool FailsWith(const Result<T>& result, ErrorCode expected) noexcept {
    return !result && result.Error() == expected;
}

} // namespace

TEST(TextureStreaming_StaleHandlesAreRejected) {
    Fixture fixture;
    const auto texture = fixture.Add(SquareTexture(5));
    const auto use = fixture.Use(texture, UseAt(1.0, 8.0f));
    REQUIRE(fixture.planner.RemoveTexture(texture));
    ResidencyPlanner& planner = fixture.planner;
    CHECK(FailsWith(planner.RemoveTexture(texture), ErrorCode::StaleHandle));
    CHECK(FailsWith(planner.UpdateTexture(texture, SquareTexture(5)), ErrorCode::StaleHandle));
    CHECK(FailsWith(planner.SetResidency(texture, 1, 1), ErrorCode::StaleHandle));
    CHECK(FailsWith(planner.ReportFailure(texture, 1), ErrorCode::StaleHandle));
    CHECK(FailsWith(planner.ClearFailures(texture), ErrorCode::StaleHandle));
    CHECK(FailsWith(planner.AddUse(texture, UseAt(1.0, 8.0f)), ErrorCode::StaleHandle));
    CHECK(FailsWith(planner.FindResidency(texture), ErrorCode::StaleHandle));

    // 같은 자리에 들어온 새 텍스처는 옛 기록의 영향을 받지 않는다.
    const auto replacement = fixture.Add(SquareTexture(5));
    CHECK(replacement.slot.index == texture.slot.index);
    const auto fixed = fixture.Use(replacement, FixedUse(2.0f));
    CHECK(fixture.Ideal(replacement) == 2);
    REQUIRE(planner.RemoveUse(use));
    CHECK(FailsWith(planner.RemoveUse(use), ErrorCode::StaleHandle));
    CHECK(FailsWith(planner.UpdateUse(use, UseAt(1.0, 8.0f)), ErrorCode::StaleHandle));
    CHECK(fixture.Ideal(replacement) == 2);
    REQUIRE(planner.RemoveUse(fixed));
}

TEST(TextureStreaming_InvalidInputsAreRejected) {
    Fixture fixture;
    ResidencyPlanner& planner = fixture.planner;
    const auto texture = fixture.Add(SquareTexture(8, 3));
    CHECK(FailsWith(planner.AddTexture(StreamingTextureDesc{}, 1), ErrorCode::InvalidArgument));
    CHECK(FailsWith(planner.AddTexture(SquareTexture(8, 3), 2), ErrorCode::InvalidArgument));
    CHECK(FailsWith(planner.AddTexture(SquareTexture(8, 3), 9), ErrorCode::InvalidArgument));
    CHECK(FailsWith(planner.SetResidency(texture, 2, 3), ErrorCode::InvalidArgument));
    CHECK(FailsWith(planner.SetResidency(texture, 3, 2), ErrorCode::InvalidArgument));
    CHECK(FailsWith(planner.SetResidency(texture, 9, 8), ErrorCode::InvalidArgument));
    CHECK(FailsWith(planner.SetResidency(texture, 8, 9), ErrorCode::InvalidArgument));
    REQUIRE(planner.SetResidency(texture, 3, 7));
    CHECK(
        FailsWith(planner.UpdateTexture(texture, SquareTexture(8, 4)), ErrorCode::InvalidArgument));
    CHECK(
        FailsWith(planner.UpdateTexture(texture, SquareTexture(6, 3)), ErrorCode::InvalidArgument));

    TextureUseDesc use = UseAt(1.0, -1.0f);
    CHECK(FailsWith(planner.AddUse(texture, use), ErrorCode::InvalidArgument));
    use.texelFactor = NumericLimits<float>::Max() * 2.0f;
    CHECK(FailsWith(planner.AddUse(texture, use), ErrorCode::InvalidArgument));
    use = UseAt(1.0, 1.0f);
    use.bounds = Box<double>::Empty();
    CHECK(FailsWith(planner.AddUse(texture, use), ErrorCode::InvalidArgument));
    for (const StreamingUseKind kind : {StreamingUseKind::FullMips, StreamingUseKind::Unsized}) {
        use.kind = kind;
        CHECK(FailsWith(planner.AddUse(texture, use), ErrorCode::InvalidArgument));
    }

    use = UseAt(1.0, 1.0f);
    use.boundsMargin = -1.0f;
    CHECK(FailsWith(planner.AddUse(texture, use), ErrorCode::InvalidArgument));
    use.boundsMargin = NumericLimits<float>::Max() * 2.0f;
    CHECK(FailsWith(planner.AddUse(texture, use), ErrorCode::InvalidArgument));
    // 고정 크기는 자리를 읽지 않는다.
    use.bounds = Box<double>::Empty();
    use.kind = StreamingUseKind::FixedSize;
    const auto fixed = fixture.Use(texture, use);
    use.kind = static_cast<StreamingUseKind>(17);
    CHECK(FailsWith(planner.UpdateUse(fixed, use), ErrorCode::InvalidArgument));

    const auto rejectsView = [&fixture](StreamingViewpoint view) noexcept {
        fixture.input.viewpoints = Span<const StreamingViewpoint>(&view, 1);
        return FailsWith(fixture.planner.Begin(fixture.input), ErrorCode::InvalidArgument) &&
               !fixture.planner.IsRunning();
    };
    CHECK(rejectsView(ViewAt(0.0, 0.0f)));
    CHECK(rejectsView(ViewAt(0.0, 1.0f, 0.0f)));
    CHECK(rejectsView(ViewAt(NumericLimits<double>::Max() * 2.0)));
    StreamingViewpoint bent = ViewAt(0.0);
    bent.frustum = LooksToward(Vector3<double>(2.0, 0.0, 0.0));
    CHECK(rejectsView(bent));
    bent.frustum = LooksToward(Front, NumericLimits<double>::Max() * 2.0);
    CHECK(rejectsView(bent));
    bent.frustum = LooksToward(Front);
    bent.frustum.planeCount = ConvexVolumeMaxPlanes + 1;
    CHECK(rejectsView(bent));

    const auto rejectsSettings = [&planner](auto&& change) noexcept {
        ResidencySettings settings;
        change(settings);
        return FailsWith(planner.SetSettings(settings), ErrorCode::InvalidArgument);
    };
    CHECK(rejectsSettings([](ResidencySettings& settings) { settings.framesPerUpdate = 0; }));
    CHECK(rejectsSettings([](ResidencySettings& settings) { settings.temporaryBytes = 0; }));
    CHECK(rejectsSettings([](ResidencySettings& settings) { settings.hiddenScale = 0.0f; }));
    CHECK(rejectsSettings([](ResidencySettings& settings) { settings.hiddenScale = 1.5f; }));
    CHECK(rejectsSettings([](ResidencySettings& settings) { settings.maxHiddenBoost = 0.0f; }));
    CHECK(rejectsSettings(
        [](ResidencySettings& settings) { settings.maxEffectiveScreenSize = -1.0f; }));
    CHECK(rejectsSettings([](ResidencySettings& settings) { settings.priorityDecayFrames = 0; }));
}

TEST(TextureStreaming_CycleStepsAndRestart) {
    Fixture fixture;
    ResidencyPlanner& planner = fixture.planner;
    CHECK(FailsWith(planner.Advance(), ErrorCode::WrongContext));
    ResidencySettings settings;
    settings.framesPerUpdate = 3;
    fixture.Configure(settings);
    const auto texture = fixture.Add(SquareTexture(11));
    fixture.Use(texture, FixedUse(64.0f));
    CHECK(FailsWith(planner.FindResidency(texture), ErrorCode::NotFound));
    REQUIRE(planner.Begin(fixture.input));
    // 진행 중에 바꾼 설정은 이번 계산의 조각 수를 바꾸지 않는다.
    settings.framesPerUpdate = 1;
    fixture.Configure(settings);
    auto step = planner.Advance();
    CHECK(step && !step.Value());
    // 다시 시작하면 처음부터다.
    REQUIRE(planner.Begin(fixture.input));
    step = planner.Advance();
    CHECK(step && step.Value() && !planner.IsRunning());
    CHECK(planner.StreamIns().Size() == 1);
    CHECK(FailsWith(planner.Advance(), ErrorCode::WrongContext));
    REQUIRE(planner.Begin(fixture.input));
    CHECK(planner.StreamIns().Size() == 0);
}

TEST(TextureStreaming_ChangesDuringACycle) {
    Fixture fixture;
    ResidencyPlanner& planner = fixture.planner;
    const auto kept = fixture.Add(SquareTexture(11));
    const auto removed = fixture.Add(SquareTexture(11));
    const auto small = fixture.Use(kept, FixedUse(4.0f));
    const auto large = fixture.Use(kept, FixedUse(256.0f));
    fixture.Use(removed, FixedUse(256.0f));
    REQUIRE(planner.Begin(fixture.input));
    REQUIRE(planner.Advance());
    // 추가와 갱신은 다음 계산부터, 삭제는 바로다.
    REQUIRE(planner.UpdateUse(small, FixedUse(1024.0f)));
    REQUIRE(planner.RemoveUse(large));
    REQUIRE(planner.RemoveTexture(removed));
    const auto added = fixture.Add(SquareTexture(11));
    CHECK(added.slot.index == removed.slot.index);
    fixture.Use(added, FixedUse(128.0f));
    for (;;) {
        auto done = planner.Advance();
        REQUIRE(done);
        if (done.Value()) {
            break;
        }
    }

    CHECK(fixture.Get(kept).idealMips == 3);
    CHECK(FailsWith(planner.FindResidency(added), ErrorCode::NotFound));
    CHECK(planner.Stats().textureCount == 1 && planner.Stats().useCount == 1);
    REQUIRE(planner.StreamIns().Size() == 1);
    CHECK(planner.StreamIns()[0].texture == kept);

    fixture.Run();
    CHECK(fixture.Get(kept).idealMips == 11);
    CHECK(fixture.Get(added).idealMips == 8);
}

TEST(TextureStreaming_ReplacedUseKeepsResidentMips) {
    // 컴포넌트를 다시 등록하면 계산 도중에 기록이 바뀐다. 새 기록의 크기를 모르는 동안 내리거나 다
    // 올리지 않는다.
    for (const bool addsFirst : {false, true}) {
        for (const uint32 stepsBefore : {0u, 4u}) {
            Fixture fixture;
            // 상주 mip이 예산만으로는 남지 않게, 풀을 요구보다 작게 두지는 않되 유지분은 없앤다.
            ResidencySettings settings;
            settings.marginBytes = 0;
            settings.poolBytes = SquareTexture(11).BytesFor(5);
            fixture.Configure(settings);
            ResidencyPlanner& planner = fixture.planner;
            const auto texture = fixture.Add(SquareTexture(11), 5);
            const auto old = fixture.Use(texture, FixedUse(16.0f));
            REQUIRE(planner.Begin(fixture.input));
            for (uint32 step = 0; step < stepsBefore; ++step) {
                REQUIRE(planner.Advance());
            }

            if (addsFirst) {
                fixture.Use(texture, FixedUse(16.0f));
                REQUIRE(planner.RemoveUse(old));
            } else {
                REQUIRE(planner.RemoveUse(old));
                fixture.Use(texture, FixedUse(16.0f));
            }

            fixture.Finish();
            CHECK(fixture.Get(texture).idealMips == 5);
            CHECK(fixture.Get(texture).sizeUnknown);
            CHECK(planner.StreamIns().Size() == 0 && planner.StreamOuts().Size() == 0);
            CHECK(fixture.Ideal(texture) == 5 && planner.Stats().useCount == 1);
            CHECK(!fixture.Get(texture).sizeUnknown);
        }
    }
}

TEST(TextureStreaming_UseAddedToAPendingTextureKeepsItsTarget) {
    Fixture fixture;
    ResidencyPlanner& planner = fixture.planner;
    const auto texture = fixture.Add(SquareTexture(11));
    REQUIRE(planner.SetResidency(texture, 1, 7));
    const auto small = fixture.Use(texture, FixedUse(2.0f));
    REQUIRE(planner.Begin(fixture.input));
    fixture.Use(texture, FixedUse(64.0f));
    fixture.Finish();
    // 앞 기록만으로는 2지만, 올리던 7을 취소하지 않는다.
    CHECK(fixture.Get(texture).idealMips == 7 && planner.Cancellations().Size() == 0);
    REQUIRE(planner.RemoveUse(small));
    CHECK(fixture.Ideal(texture) == 7);
}

TEST(TextureStreaming_RemovedUseIsGatheredAgain) {
    // 이미 모은 기록을 지워도 남은 기록의 최댓값이 맞아야 한다. 지우는 자리를 바꿔 가며 목록의
    // 이음도 본다.
    constexpr uint32 Uses = 5;
    for (uint32 removed = 0; removed < Uses; ++removed) {
        for (uint32 steps = 0; steps <= Uses; ++steps) {
            Fixture fixture;
            ResidencyPlanner& planner = fixture.planner;
            ResidencySettings settings;
            settings.framesPerUpdate = Uses + 1;
            fixture.Configure(settings);
            const auto texture = fixture.Add(SquareTexture(11));
            TextureUseHandle uses[Uses];
            for (uint32 index = 0; index < Uses; ++index) {
                uses[index] = fixture.Use(texture, FixedUse(static_cast<float>(2u << index)));
            }

            REQUIRE(planner.Begin(fixture.input));
            for (uint32 step = 0; step < steps; ++step) {
                REQUIRE(planner.Advance());
            }

            // 고른 것보다 큰 것을 모두 지운다.
            for (uint32 index = Uses; index-- > removed;) {
                REQUIRE(planner.RemoveUse(uses[index]));
            }

            fixture.Finish();
            CHECK(planner.Stats().useCount == removed);
            CHECK(fixture.Get(texture).idealMips == removed + 1);
        }
    }
}

TEST(TextureStreaming_UsesOfARemovedTextureUnlinkSafely) {
    Fixture fixture;
    ResidencyPlanner& planner = fixture.planner;
    const auto first = fixture.Add(SquareTexture(11));
    TextureUseHandle uses[4];
    for (TextureUseHandle& use : uses) {
        use = fixture.Use(first, FixedUse(64.0f));
    }

    REQUIRE(planner.RemoveTexture(first));
    const auto second = fixture.Add(SquareTexture(11));
    CHECK(second.slot.index == first.slot.index);
    // 옛 기록의 자리를 새 텍스처의 기록이 다시 쓴다.
    REQUIRE(planner.RemoveUse(uses[1]));
    const auto reused = fixture.Use(second, FixedUse(8.0f));
    CHECK(reused.slot.index == uses[1].slot.index);
    REQUIRE(planner.RemoveUse(uses[2]));
    REQUIRE(planner.RemoveUse(uses[0]));
    const auto other = fixture.Use(second, FixedUse(16.0f));
    REQUIRE(planner.RemoveUse(uses[3]));
    CHECK(fixture.Ideal(second) == 5 && planner.Stats().useCount == 2);
    REQUIRE(planner.Begin(fixture.input));
    for (uint32 step = 0; step < 4; ++step) {
        REQUIRE(planner.Advance());
    }

    REQUIRE(planner.RemoveUse(other));
    fixture.Finish();
    CHECK(fixture.Get(second).idealMips == 4 && planner.Stats().useCount == 1);
}

TEST(TextureStreaming_ResidencyChangedDuringACycleMakesNoRequest) {
    const StreamingTextureDesc desc = UsedAnywhere(SquareTexture(9, 1));
    Fixture fixture;
    ResidencyPlanner& planner = fixture.planner;
    StreamingTextureDesc biased = desc;
    biased.mipBias = 2;
    // 취소해야 할 전송이 계산 도중에 끝난다.
    const auto finished = fixture.Add(biased, 5);
    REQUIRE(planner.SetResidency(finished, 5, 9));
    // 올려야 할 텍스처의 전송을 계산 도중에 시작한다.
    const auto started = fixture.Add(desc);
    // 계산 도중에 판이 바뀐다.
    const auto revised = fixture.Add(desc);
    const auto steady = fixture.Add(desc);
    REQUIRE(planner.Begin(fixture.input));
    REQUIRE(planner.SetResidency(finished, 9, 9));
    REQUIRE(planner.SetResidency(started, 1, 9));
    StreamingTextureDesc next = UsedAnywhere(SquareTexture(7, 1));
    next.revision = 3;
    REQUIRE(planner.UpdateTexture(revised, next));
    fixture.Finish();
    CHECK(planner.Cancellations().Size() == 0 && planner.StreamOuts().Size() == 0);
    REQUIRE(planner.StreamIns().Size() == 1);
    CHECK(planner.StreamIns()[0].texture == steady);
    // 도중에 시작한 전송도 임시 상한에서 뺀다.
    ResidencySettings settings;
    settings.temporaryBytes = desc.BytesFor(9);
    fixture.Configure(settings);
    REQUIRE(planner.SetResidency(started, 1, 1));
    REQUIRE(planner.Begin(fixture.input));
    REQUIRE(planner.SetResidency(started, 1, 9));
    fixture.Finish();
    CHECK(planner.StreamIns().Size() == 0);

    fixture.Run();
    REQUIRE(planner.StreamOuts().Size() == 0);
    REQUIRE(planner.SetResidency(started, 9, 9));
    fixture.Run();
    REQUIRE(planner.StreamOuts().Size() == 1);
    CHECK(planner.StreamOuts()[0].texture == finished);
}

TEST(TextureStreaming_ReplaceTextureKeepsUses) {
    Fixture fixture;
    ResidencyPlanner& planner = fixture.planner;
    const auto texture = fixture.Add(SquareTexture(11, 3), 9);
    fixture.Use(texture, FixedUse(1024.0f));
    REQUIRE(planner.ReportFailure(texture, 10));
    StreamingTextureDesc next = SquareTexture(7, 2);
    CHECK(FailsWith(planner.ReplaceTexture(texture, next, 2), ErrorCode::InvalidArgument));
    next.revision = 1;
    CHECK(FailsWith(planner.UpdateTexture(texture, next), ErrorCode::InvalidArgument));
    CHECK(FailsWith(planner.ReplaceTexture(texture, next, 1), ErrorCode::InvalidArgument));
    CHECK(FailsWith(planner.ReplaceTexture(texture, next, 8), ErrorCode::InvalidArgument));
    REQUIRE(planner.ReplaceTexture(texture, next, 2));
    CHECK(fixture.Ideal(texture) == 7);
    CHECK(fixture.Get(texture).residentMips == 2 && fixture.Get(texture).requestedMips == 2);
    REQUIRE(planner.StreamIns().Size() == 1);
    CHECK(planner.StreamIns()[0].revision == 1 && planner.StreamIns()[0].targetMips == 7);
    // 커진 텍스처는 앞의 실패를 잊는다.
    StreamingTextureDesc large = SquareTexture(12, 2);
    large.revision = 2;
    REQUIRE(planner.ReplaceTexture(texture, large, 2));
    CHECK(fixture.Ideal(texture) == 11);
    REQUIRE(planner.RemoveTexture(texture));
    CHECK(FailsWith(planner.ReplaceTexture(texture, next, 2), ErrorCode::StaleHandle));
}

TEST(TextureStreaming_FailedBeginKeepsTheRunningCycle) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    ResidencyPlanner planner(allocator);
    const StreamingViewpoint view = ViewAt(0.0);
    ResidencyInput input;
    input.viewpoints = Span<const StreamingViewpoint>(&view, 1);
    const auto add = [&planner]() noexcept {
        auto texture = planner.AddTexture(SquareTexture(5), 1);
        REQUIRE(texture && planner.AddUse(texture.Value(), FixedUse(16.0f)));
    };
    const auto finish = [&planner]() noexcept {
        while (planner.IsRunning()) {
            REQUIRE(planner.Advance());
        }
    };
    add();
    REQUIRE(planner.Begin(input));
    finish();
    REQUIRE(planner.StreamIns().Size() == 1);

    // 목록이 모자라도록 텍스처를 늘린 뒤 시작에 실패하면 앞 결과가 남는다.
    for (uint32 index = 0; index < 200; ++index) {
        add();
    }

    allocator.FailFromAttempt(1);
    CHECK(FailsWith(planner.Begin(input), ErrorCode::OutOfMemory));
    CHECK(!planner.IsRunning() && planner.StreamIns().Size() == 1);
    allocator.DisableFailure();
    REQUIRE(planner.Begin(input));
    REQUIRE(planner.Advance());
    for (uint32 index = 0; index < 1000; ++index) {
        add();
    }

    // 진행 중인 계산도 그대로 이어진다.
    allocator.FailFromAttempt(1);
    CHECK(FailsWith(planner.Begin(input), ErrorCode::OutOfMemory));
    CHECK(planner.IsRunning());
    finish();
    allocator.DisableFailure();
    CHECK(planner.Stats().textureCount == 201 && planner.StreamIns().Size() == 201);
    REQUIRE(planner.Begin(input));
    finish();
    CHECK(planner.Stats().textureCount == 1201);
}

TEST(TextureStreaming_RemovedTextureLeavesTheRequestLists) {
    Fixture fixture;
    ResidencyPlanner& planner = fixture.planner;
    const StreamingTextureDesc desc = UsedAnywhere(SquareTexture(9));
    StreamingTextureDesc biased = desc;
    biased.mipBias = 2;
    const auto rises = fixture.Add(desc);
    const auto falls = fixture.Add(biased, 9);
    const auto cancelled = fixture.Add(biased, 9);
    const auto other = fixture.Add(desc);
    REQUIRE(planner.SetResidency(cancelled, 5, 9));
    fixture.Run();
    REQUIRE(planner.StreamIns().Size() == 2 && planner.StreamOuts().Size() == 1 &&
            planner.Cancellations().Size() == 1);
    REQUIRE(planner.RemoveTexture(rises));
    REQUIRE(planner.RemoveTexture(falls));
    REQUIRE(planner.RemoveTexture(cancelled));
    REQUIRE(planner.StreamIns().Size() == 1);
    CHECK(planner.StreamIns()[0].texture == other);
    CHECK(planner.StreamOuts().Size() == 0 && planner.Cancellations().Size() == 0);
}

TEST(TextureStreaming_AllocationFailureKeepsState) {
    // 등록부터 첫 계산까지 할당을 하나씩 실패시킨다. 실패한 호출은 다시 부르면 된다.
    SystemAllocator system;
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        test::NFailAllocator allocator(system);
        ResidencyPlanner planner(allocator);
        allocator.FailOnAttempt(attempt);
        bool failed = false;
        const auto retry = [&](auto&& call) noexcept {
            auto result = call();
            if (!result) {
                CHECK(result.Error() == ErrorCode::OutOfMemory);
                CHECK(!failed);
                failed = true;
                result = call();
            }

            CHECK(result);
            return result;
        };

        StreamingTextureHandle textures[20];
        for (StreamingTextureHandle& texture : textures) {
            texture =
                retry([&]() noexcept { return planner.AddTexture(SquareTexture(11), 1); }).Value();
            (void)retry([&]() noexcept { return planner.AddUse(texture, FixedUse(256.0f)); });
        }

        const StreamingViewpoint view = ViewAt(0.0);
        ResidencyInput input;
        input.viewpoints = Span<const StreamingViewpoint>(&view, 1);
        (void)retry([&]() noexcept { return planner.Begin(input); });
        // 시작한 뒤에는 할당하지 않는다.
        allocator.FailFromAttempt(1);
        while (planner.IsRunning()) {
            REQUIRE(planner.Advance());
        }

        CHECK(allocator.Attempts() == 0);
        CHECK(planner.StreamIns().Size() == 20 && planner.Stats().useCount == 20);
        for (const StreamingTextureHandle texture : textures) {
            auto found = planner.FindResidency(texture);
            CHECK(found && found.Value().idealMips == 9);
        }

        if (!failed) {
            break;
        }

        ++failures;
    }

    CHECK(failures > 10);
}

} // namespace texture_streaming_lifetime_tests_file
