#include "../Private/HapticPreviewPlayer.h"
#include "FakeGamepadLink.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <InputActions/Haptics/HapticChannel.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>

// 진동 미리 재생 시험이다(Docs/Design/InputActions 9.8절 — IA6c6): 모터 값의 시간열, 끝남, 멈춤,
// 바꿔 틀기, 패드 고르기와 끊김, 진동 없는 플랫폼, 장치 오류, 할당 실패.
using namespace rocks;
using editor::HapticPreviewPlayer;
using input_edit_test::FakeGamepadLink;

namespace haptic_preview_player_tests_file {

namespace {

constexpr Guid FirstEffectId{0x48415031, 1};
constexpr Guid SecondEffectId{0x48415031, 2};
constexpr float EffectSeconds = 1.0f;
constexpr double QuarterSecond = 0.25;
constexpr uint32 MaxHapticAttempts = 256;
constexpr float MotorTolerance = 1e-5f;
constexpr double InfiniteSeconds = platform::PlatformMath::Infinity<double>();
constexpr double NotANumberSeconds = platform::PlatformMath::QuietNaN<double>();

bool NearMotor(float value, float expected) noexcept {
    return math::IsNearlyEqual(value, expected, MotorTolerance);
}

struct PreviewBench {
    SystemAllocator allocator;
    SharedPtr<FakeGamepadLink> link =
        SharedPtr<FakeGamepadLink>::TryMake(allocator, allocator).Value();
    HapticPreviewPlayer preview{allocator, link};

    explicit PreviewBench(uint32 connected = 0) noexcept {
        link->pads[connected].connected = true;
    }

    // 1초 동안 0에서 peak까지 오르는 효과다.
    input::HapticEffect Rising(const Guid& id, float peak) noexcept {
        input::HapticEffect effect(allocator);
        effect.id = id;
        input::HapticChannel channel(allocator);
        channel.affectsRightLarge = false;
        CHECK(channel.curve.TryAddKey(0.0f, 0.0f) && channel.curve.TryAddKey(EffectSeconds, peak) &&
              effect.channels.TryPushBack(Move(channel)));
        return effect;
    }

    const input::MotorValues& Last() const noexcept {
        return link->writes[link->writes.Size() - 1].values;
    }

    bool Silent() const noexcept {
        return Last() == input::MotorValues{};
    }
};

} // namespace

TEST(HapticPreviewPlayer_WritesTheCurveUntilItEnds) {
    PreviewBench bench;
    REQUIRE(bench.preview.Play(bench.Rising(FirstEffectId, 1.0f)));
    CHECK(bench.preview.IsPlaying() && bench.preview.PlayingEffect() == FirstEffectId);
    CHECK(bench.link->open && bench.Silent());
    for (uint32 step = 1; step <= 3; ++step) {
        bench.preview.Update(QuarterSecond);
        const float expected = 0.25f * static_cast<float>(step);
        CHECK(bench.preview.IsPlaying());
        CHECK(NearMotor(bench.Last().leftLarge, expected));
        CHECK(NearMotor(bench.Last().leftSmall, expected));
        CHECK(NearMotor(bench.Last().rightSmall, expected));
        CHECK(bench.Last().rightLarge == 0.0f);
    }

    // 끝을 넘으면 끝난다(정확히 끝 시각이면 UE처럼 아직 재생 중이다).
    bench.preview.Update(QuarterSecond * 2);
    CHECK(!bench.preview.IsPlaying() && bench.preview.PlayingEffect() == Guid{});
    CHECK(bench.Silent() && !bench.link->open);
    const usize writes = bench.link->writes.Size();
    bench.preview.Update(QuarterSecond);
    CHECK(bench.link->writes.Size() == writes);
}

TEST(HapticPreviewPlayer_StopSilencesTheMotors) {
    PreviewBench bench;
    bench.preview.Stop();
    CHECK(bench.link->opens == 0 && bench.link->writes.IsEmpty());
    REQUIRE(bench.preview.Play(bench.Rising(FirstEffectId, 1.0f)));
    bench.preview.Update(QuarterSecond);
    CHECK(!bench.Silent());
    bench.preview.Stop();
    CHECK(bench.Silent() && !bench.link->open && !bench.preview.IsPlaying());
}

TEST(HapticPreviewPlayer_DestructionSilencesTheMotors) {
    PreviewBench bench;
    {
        HapticPreviewPlayer preview(bench.allocator, bench.link);
        REQUIRE(preview.Play(bench.Rising(FirstEffectId, 1.0f)));
        preview.Update(QuarterSecond);
        CHECK(!bench.Silent());
    }

    CHECK(bench.Silent() && !bench.link->open);
}

// 바꿔 틀면 앞 효과를 이어 합치지 않고, 같은 효과는 처음부터다.
TEST(HapticPreviewPlayer_PlayingAgainReplacesTheEffect) {
    PreviewBench bench;
    REQUIRE(bench.preview.Play(bench.Rising(FirstEffectId, 1.0f)));
    bench.preview.Update(QuarterSecond * 3);
    REQUIRE(bench.preview.Play(bench.Rising(SecondEffectId, 0.4f)));
    CHECK(bench.Silent() && bench.preview.PlayingEffect() == SecondEffectId);
    bench.preview.Update(QuarterSecond);
    CHECK(NearMotor(bench.Last().leftLarge, 0.1f));
    REQUIRE(bench.preview.Play(bench.Rising(SecondEffectId, 0.4f)));
    bench.preview.Update(QuarterSecond);
    CHECK(NearMotor(bench.Last().leftLarge, 0.1f));
    CHECK(bench.link->opens == 3 && bench.link->open);
}

// 시작할 때 고른 패드에만 쓴다. 앞 번호의 패드가 나중에 연결되어도 옮기지 않는다.
TEST(HapticPreviewPlayer_KeepsTheGamepadItStartedWith) {
    PreviewBench bench(2);
    bench.link->pads[3].connected = true;
    REQUIRE(bench.preview.Play(bench.Rising(FirstEffectId, 1.0f)));
    bench.link->pads[0].connected = true;
    bench.preview.Update(QuarterSecond);
    bench.preview.Stop();
    CHECK(bench.link->writes.Size() == 3);
    for (const FakeGamepadLink::MotorWrite& write : bench.link->writes) {
        CHECK(write.index == 2);
    }
}

TEST(HapticPreviewPlayer_DisconnectingStops) {
    PreviewBench bench;
    REQUIRE(bench.preview.Play(bench.Rising(FirstEffectId, 1.0f)));
    bench.link->pads[0].connected = false;
    bench.link->pads[1].connected = true;
    bench.preview.Update(QuarterSecond);
    CHECK(!bench.preview.IsPlaying() && !bench.link->open);
}

TEST(HapticPreviewPlayer_ReportsWhyItCannotPlay) {
    PreviewBench bench;
    const input::HapticEffect effect = bench.Rising(FirstEffectId, 1.0f);
    const auto fails = [&bench](const input::HapticEffect& played, ErrorCode expected) noexcept {
        auto playing = bench.preview.Play(played);
        return !playing && playing.Error() == expected && !bench.preview.IsPlaying() &&
               !bench.link->open;
    };

    // 연결된 패드가 없다.
    bench.link->pads[0].connected = false;
    CHECK(fails(effect, ErrorCode::NotFound));
    bench.link->pads[0].connected = true;

    // 패드를 읽지 못하는 플랫폼과 진동이 없는 플랫폼이다.
    for (const ErrorCode error : {ErrorCode::Unsupported, ErrorCode::DependencyFailed}) {
        bench.link->openError = error;
        CHECK(fails(effect, error));
    }

    bench.link->openError.Reset();
    bench.link->motorError = ErrorCode::Unsupported;
    CHECK(fails(effect, ErrorCode::Unsupported));
    bench.link->motorError.Reset();

    // 잘못된 효과는 패드를 열지 않는다.
    const uint32 opens = bench.link->opens;
    CHECK(fails(bench.Rising(Guid{}, 1.0f), ErrorCode::InvalidArgument));
    input::HapticEffect unresolved = bench.Rising(FirstEffectId, 1.0f);
    unresolved.channels[0].curveAsset = 0;
    CHECK(fails(unresolved, ErrorCode::InvalidArgument) && bench.link->opens == opens);

    // 다른 곳이 연 접점은 건드리지 않는다.
    REQUIRE(bench.link->Open());
    CHECK(bench.preview.Play(effect).Error() == ErrorCode::Busy && bench.link->open);
    bench.link->Close();

    HapticPreviewPlayer withoutLink(bench.allocator, {});
    CHECK(withoutLink.Play(effect).Error() == ErrorCode::Unsupported);
    withoutLink.Update(QuarterSecond);

    REQUIRE(bench.preview.Play(effect));
    // 실패한 재생도 앞의 것을 멈춘다.
    CHECK(fails(unresolved, ErrorCode::InvalidArgument) && bench.Silent());
}

TEST(HapticPreviewPlayer_DeviceErrorStops) {
    PreviewBench bench;
    REQUIRE(bench.preview.Play(bench.Rising(FirstEffectId, 1.0f)));
    bench.link->motorError = ErrorCode::IoError;
    bench.preview.Update(QuarterSecond);
    CHECK(!bench.preview.IsPlaying() && !bench.link->open);
}

TEST(HapticPreviewPlayer_BadTimeStepsDoNotAdvance) {
    PreviewBench bench;
    REQUIRE(bench.preview.Play(bench.Rising(FirstEffectId, 1.0f)));
    bench.preview.Update(QuarterSecond);
    for (const double seconds : {-1.0, 0.0, InfiniteSeconds, NotANumberSeconds}) {
        bench.preview.Update(seconds);
        CHECK(bench.preview.IsPlaying());
        CHECK(NearMotor(bench.Last().leftLarge, 0.25f));
    }
}

// 채널이 없는 효과는 첫 갱신에서 끝난다.
TEST(HapticPreviewPlayer_EmptyEffectEndsAtOnce) {
    PreviewBench bench;
    input::HapticEffect empty(bench.allocator);
    empty.id = FirstEffectId;
    REQUIRE(bench.preview.Play(empty));
    bench.preview.Update(QuarterSecond);
    CHECK(!bench.preview.IsPlaying() && !bench.link->open);
}

TEST(HapticPreviewPlayer_ReportsAllocationFailure) {
    PreviewBench bench;
    const input::HapticEffect effect = bench.Rising(FirstEffectId, 1.0f);
    bool done = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxHapticAttempts && !done; ++attempt) {
        test::NFailAllocator failing(bench.allocator);
        HapticPreviewPlayer preview(failing, bench.link);
        failing.FailOnAttempt(attempt);
        auto playing = preview.Play(effect);
        done = playing.IsOk();
        failures += done ? 0 : 1;
        CHECK(done || (playing.Error() == ErrorCode::OutOfMemory && !bench.link->open));
    }

    CHECK(done && failures > 0);
}

} // namespace haptic_preview_player_tests_file
