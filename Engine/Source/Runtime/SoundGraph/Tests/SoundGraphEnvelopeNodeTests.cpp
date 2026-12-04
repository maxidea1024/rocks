#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f5c1 envelope·Delay 노드 시험이다(Docs/Design/AudioSystem 3.57.27절 — UE 5.8 의미): AD·ADSR
// Audio(frame 정확·ease 끝 On Done)·Float(블록 값, 다시 trigger는 지금 값에서), Delay(쓰고 읽기 —
// 지연 0은 지금 입력, feedback은 섞은 출력, 최대 지연 자르기, Reset).
namespace sound_graph_envelope_node_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr double Rate = static_cast<double>(audio::DefaultMixSampleRate);
constexpr uint32 MaxSettleBlocks = 64;

double Seconds(double frames) noexcept {
    return frames / Rate;
}

SoundNodeSettings TypeOf(SoundPinType type) noexcept {
    return Ints(static_cast<int32>(type));
}

} // namespace

// AD Audio: trigger frame 앞은 0, attack 동안 오르고 decay 뒤 ease가 0에 닿으면 On Done이다.
TEST(SoundGraph_AdEnvelopeAudio) {
    NodeHarness ad("Sound.AdEnvelope", TypeOf(SoundPinType::Audio));
    ad.SetTime(1, Seconds(100.0));
    ad.SetTime(2, Seconds(100.0));
    ad.TriggerIn(0).Add(10);
    ad.Run();
    CHECK(SameFrames(ad.TriggerOut(0), {10}));
    CHECK(ad.AudioOut(2)[5] == 0.0f);
    CHECK(ad.AudioOut(2)[109] > ad.AudioOut(2)[20]);
    bool done = false;
    for (uint32 block = 0; block < MaxSettleBlocks && !done; ++block) {
        ad.Run();
        done = ad.TriggerOut(1).count != 0;
    }

    CHECK(done);
    ad.Run();
    CHECK(ad.AudioOut(2)[0] == 0.0f);
}

// AD Float: 블록마다 한 값(attack 2블록: 0, 0.5 → decay 2블록: 1, 0.5 → 끝 0과 다음 블록 frame 0의
// On Done), 다시 trigger는 지금 값에서 시작한다(UE 결함 고침).
TEST(SoundGraph_AdEnvelopeFloat) {
    NodeHarness ad("Sound.AdEnvelope", TypeOf(SoundPinType::Float));
    ad.SetTime(1, Seconds(Block * 2.0));
    ad.SetTime(2, Seconds(Block * 2.0));
    ad.TriggerIn(0).Add(0);
    ad.Run();
    CHECK(ad.FloatOut(2) == 0.0f);
    ad.Run();
    CHECK(math::Abs(ad.FloatOut(2) - 0.5f) < 1.0e-6f);
    ad.Run();
    CHECK(ad.FloatOut(2) == 1.0f);
    ad.Run();
    CHECK(math::Abs(ad.FloatOut(2) - 0.5f) < 1.0e-6f);
    ad.Run();
    CHECK(ad.FloatOut(2) == 0.0f);
    ad.Run();
    CHECK(SameFrames(ad.TriggerOut(1), {0}));

    ad.TriggerIn(0).Add(0);
    ad.Run();
    ad.Run();
    ad.Run();
    const float before = ad.FloatOut(2);
    ad.TriggerIn(0).Add(0);
    ad.Run();
    CHECK(ad.FloatOut(2) >= before);
}

// ADSR Audio: attack 끝 frame에 On Decay, sustain 근처에 머물고 release 뒤 0과 On Done. On
// Attack·On Release는 입력 trigger 그대로다.
TEST(SoundGraph_AdsrEnvelopeAudio) {
    NodeHarness adsr("Sound.AdsrEnvelope", TypeOf(SoundPinType::Audio));
    adsr.SetTime(2, Seconds(10.0));
    adsr.SetTime(3, Seconds(10.0));
    adsr.SetTime(5, Seconds(10.0));
    adsr.TriggerIn(0).Add(0);
    adsr.Run();
    CHECK(SameFrames(adsr.TriggerOut(0), {0}));
    CHECK(SameFrames(adsr.TriggerOut(1), {9}));
    CHECK(SameFrames(adsr.TriggerOut(2), {19}));
    CHECK(adsr.AudioOut(5)[9] == 1.0f);
    CHECK(math::Abs(adsr.AudioOut(5)[Block - 1] - 0.5f) < 0.01f);
    adsr.TriggerIn(1).Add(0);
    adsr.Run();
    CHECK(SameFrames(adsr.TriggerOut(3), {0}));
    bool done = adsr.TriggerOut(4).count != 0;
    for (uint32 block = 0; block < MaxSettleBlocks && !done; ++block) {
        adsr.Run();
        done = adsr.TriggerOut(4).count != 0;
    }

    CHECK(done);
}

// Delay: 지연 N frame 뒤 같은 값, 지연 0은 지금 입력, feedback은 섞은 출력을 되돌린다, Reset은
// 기다리던 표본을 없앤다, 최대 지연으로 자른다.
TEST(SoundGraph_DelayNode) {
    constexpr uint32 DelayFrames = 10;
    NodeHarness delay("Sound.Delay", TypeOf(SoundPinType::Time));
    delay.SetTime(1, Seconds(DelayFrames));
    delay.AudioIn(0)[0] = 1.0f;
    delay.Run();
    CHECK(delay.AudioOut(0)[DelayFrames] == 1.0f && delay.AudioOut(0)[0] == 0.0f);

    NodeHarness direct("Sound.Delay", TypeOf(SoundPinType::Time));
    direct.SetTime(1, 0.0);
    direct.AudioIn(0)[3] = 0.25f;
    direct.Run();
    CHECK(direct.AudioOut(0)[3] == 0.25f);

    NodeHarness echo("Sound.Delay", TypeOf(SoundPinType::Time));
    echo.SetTime(1, Seconds(DelayFrames));
    echo.SetFloat(4, 0.5f);
    echo.AudioIn(0)[0] = 1.0f;
    echo.Run();
    CHECK(echo.AudioOut(0)[DelayFrames] == 1.0f);
    // feedback은 직전 frame 출력을 다음 쓰기에 섞는다(UE) — 둘째 메아리는 2 × 지연 + 1 frame이다.
    CHECK(math::Abs(echo.AudioOut(0)[DelayFrames * 2 + 1] - 0.5f) < 1.0e-6f);

    NodeHarness reset("Sound.Delay", TypeOf(SoundPinType::Time));
    reset.SetTime(1, Seconds(DelayFrames));
    reset.AudioIn(0)[0] = 1.0f;
    reset.TriggerIn(5).Add(1);
    reset.Run();
    CHECK(reset.AudioOut(0)[DelayFrames] == 0.0f);

    SoundNodeSettings small = TypeOf(SoundPinType::Time);
    small.floats[0] = 0.001f;
    NodeHarness clamped("Sound.Delay", small);
    clamped.SetTime(1, 1.0);
    clamped.AudioIn(0)[0] = 1.0f;
    clamped.Run();
    // 최대 0.001 s = 48 frame이다.
    CHECK(clamped.AudioOut(0)[48] == 1.0f);
}

} // namespace sound_graph_envelope_node_tests_file
