#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f6f 시험이다(Docs/Design/AudioSystem 3.57.43절): ITD 이득·먼 귀 지연·지연 ease(UE는 바로 뜀),
// Mid-Side 식·Encode → Decode 항등·Side 따로 페이드(UE 건너뜀), MIDI To Frequency Int도 소수 Hz(UE
// 정수), Frequency To MIDI, Linear To Log Frequency 범위 핀 반영(UE 놓침), Note Quantizer 동점
// 규칙·범위 꼭대기(UE 늘 12), Scale to Note Array 표·화음음·범위 밖 자름.
namespace sound_graph_spatial_music_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
// 34 cm 머리, 옆(0°·180°)의 먼 귀 지연(frame) = (1.17 − 0.83)/343 · 48000이다.
constexpr float SideDelayFrames = static_cast<float>(0.34 / 343.0 * 48000.0);

void Impulse(NodeHarness& node) noexcept {
    for (uint32 frame = 0; frame < Block; ++frame) {
        node.AudioIn(0)[frame] = frame == 0 ? 1.0f : 0.0f;
    }
}

} // namespace

// 0°(오른쪽): 오른쪽 이득 1·지연 0, 왼쪽 이득 0·먼 귀. 180°는 반대. 90°(앞)은 둘 다 cos(π/4)·지연
// 0. Distance Factor 1은 두 이득 0.5다.
TEST(SoundGraph_ItdPannerGainsAndDelay) {
    NodeHarness right("Sound.ItdPanner", SoundNodeSettings{});
    right.SetFloat(1, 0.0f);
    Impulse(right);
    right.Run();
    CHECK(math::Abs(right.AudioOut(1)[0] - 1.0f) < 1.0e-6f);
    CHECK(math::Abs(right.AudioOut(0)[0]) < 1.0e-6f);

    NodeHarness left("Sound.ItdPanner", SoundNodeSettings{});
    left.SetFloat(1, 180.0f);
    Impulse(left);
    left.Run();
    CHECK(math::Abs(left.AudioOut(0)[0] - 1.0f) < 1.0e-6f);
    // 오른쪽은 이득이 0 근처라 지연을 왼쪽 이득 1인 Distance Factor로 본다.
    NodeHarness delayed("Sound.ItdPanner", SoundNodeSettings{});
    delayed.SetFloat(1, 180.0f);
    delayed.SetFloat(2, 1.0f);
    Impulse(delayed);
    delayed.Run();
    const auto whole = static_cast<uint32>(SideDelayFrames);
    const float fraction = SideDelayFrames - static_cast<float>(whole);
    CHECK(math::Abs(delayed.AudioOut(1)[whole] - 0.5f * (1.0f - fraction)) < 1.0e-4f);
    CHECK(math::Abs(delayed.AudioOut(1)[whole + 1] - 0.5f * fraction) < 1.0e-4f);
    CHECK(math::Abs(delayed.AudioOut(0)[0] - 0.5f) < 1.0e-6f);

    NodeHarness front("Sound.ItdPanner", SoundNodeSettings{});
    Impulse(front);
    front.Run();
    CHECK(math::Abs(front.AudioOut(0)[0] - 0.70710678f) < 1.0e-5f);
    CHECK(math::Abs(front.AudioOut(1)[0] - 0.70710678f) < 1.0e-5f);
}

// 각도가 바뀌면 지연이 τ 0.1 s로 다가간다: 경사 입력 출력에 계단이 없다(UE는 47 frame을 바로 뛴다).
TEST(SoundGraph_ItdPannerDelayEases) {
    constexpr float Scale = 1.0e-4f;
    NodeHarness node("Sound.ItdPanner", SoundNodeSettings{});
    node.SetFloat(2, 1.0f);
    float previous = 0.0f;
    float largest = 0.0f;
    for (uint32 block = 0; block < 12; ++block) {
        if (block == 4) {
            node.SetFloat(1, 180.0f);
        }

        for (uint32 frame = 0; frame < Block; ++frame) {
            node.AudioIn(0)[frame] = Scale * static_cast<float>(block * Block + frame);
        }

        node.Run();
        for (uint32 frame = 0; frame < Block; ++frame) {
            const float value = node.AudioOut(1)[frame];
            if (block >= 4) {
                const float step = math::Abs(value - previous);
                largest = step > largest ? step : largest;
            }

            previous = value;
        }
    }

    CHECK(largest < 0.6f * Scale);
}

// spread 0.5: Mid = L + R, Side = L − R, Decode는 그 반 — Encode → Decode가 항등이다. Equal Power
// spread 0은 Mid √2·Side 0, 아니면 Mid 1이다.
TEST(SoundGraph_MidSideEncodeDecode) {
    NodeHarness encode("Sound.MidSideEncode", SoundNodeSettings{});
    NodeHarness decode("Sound.MidSideDecode", SoundNodeSettings{});
    for (uint32 frame = 0; frame < Block; ++frame) {
        encode.AudioIn(0)[frame] = 0.3f;
        encode.AudioIn(1)[frame] = 0.1f;
    }

    encode.Run();
    CHECK(math::Abs(encode.AudioOut(0)[7] - 0.4f) < 1.0e-6f);
    CHECK(math::Abs(encode.AudioOut(1)[7] - 0.2f) < 1.0e-6f);
    for (uint32 frame = 0; frame < Block; ++frame) {
        decode.AudioIn(0)[frame] = encode.AudioOut(0)[frame];
        decode.AudioIn(1)[frame] = encode.AudioOut(1)[frame];
    }

    decode.Run();
    CHECK(math::Abs(decode.AudioOut(0)[7] - 0.3f) < 1.0e-6f);
    CHECK(math::Abs(decode.AudioOut(1)[7] - 0.1f) < 1.0e-6f);

    NodeHarness power("Sound.MidSideEncode", SoundNodeSettings{});
    power.SetFloat(2, 0.0f);
    power.SetBool(3, true);
    NodeHarness clamped("Sound.MidSideEncode", SoundNodeSettings{});
    clamped.SetFloat(2, 0.0f);
    for (uint32 frame = 0; frame < Block; ++frame) {
        power.AudioIn(0)[frame] = 0.3f;
        power.AudioIn(1)[frame] = 0.1f;
        clamped.AudioIn(0)[frame] = 0.3f;
        clamped.AudioIn(1)[frame] = 0.1f;
    }

    power.Run();
    clamped.Run();
    CHECK(math::Abs(power.AudioOut(0)[0] - 0.4f * 1.41421356f) < 1.0e-5f);
    CHECK(math::Abs(power.AudioOut(1)[0]) < 1.0e-6f);
    CHECK(math::Abs(clamped.AudioOut(0)[0] - 0.4f) < 1.0e-6f);
}

// Equal Power 끔·spread 0.5 → 0.25: Mid는 1로 남고 Side만 √2·sin(π/8)로 블록 안 선형(UE는 Side를
// 바로 바꾸고 앞 값이 묵는다).
TEST(SoundGraph_MidSideSideFades) {
    NodeHarness encode("Sound.MidSideEncode", SoundNodeSettings{});
    for (uint32 frame = 0; frame < Block; ++frame) {
        encode.AudioIn(0)[frame] = 0.3f;
        encode.AudioIn(1)[frame] = 0.1f;
    }

    encode.Run();
    encode.SetFloat(2, 0.25f);
    encode.Run();
    const float target = static_cast<float>(1.41421356 * math::Sin(3.14159265358979 / 8.0));
    const float half = 1.0f + (target - 1.0f) * 128.0f / static_cast<float>(Block);
    CHECK(math::Abs(encode.AudioOut(1)[128] - 0.2f * half) < 1.0e-5f);
    CHECK(math::Abs(encode.AudioOut(0)[128] - 0.4f) < 1.0e-6f);
}

// MIDI 60 → 261.6256 Hz(Int 변형도 — UE는 261), 69 → 440, 200은 127로 자른다. 880 Hz → 81.
TEST(SoundGraph_MidiFrequencyConversions) {
    SoundNodeSettings intInput{};
    intInput.ints[0] = 1;
    NodeHarness integer("Sound.MidiToFrequency", intInput);
    integer.Run();
    CHECK(math::Abs(integer.FloatOut(0) - 261.6256f) < 1.0e-3f);
    NodeHarness real("Sound.MidiToFrequency", SoundNodeSettings{});
    real.SetFloat(0, 69.0f);
    real.Run();
    CHECK(math::Abs(real.FloatOut(0) - 440.0f) < 1.0e-3f);
    real.SetFloat(0, 200.0f);
    real.Run();
    CHECK(math::Abs(real.FloatOut(0) - 12543.854f) < 1.0e-1f);

    NodeHarness midi("Sound.FrequencyToMidi", SoundNodeSettings{});
    midi.SetFloat(0, 880.0f);
    midi.Run();
    CHECK(math::Abs(midi.FloatOut(0) - 81.0f) < 1.0e-4f);
}

// Linear To Log Frequency: 0.5는 √(20·20000), 범위 핀만 바꿔도 다시 계산한다, 끝은 범위 끝.
TEST(SoundGraph_LinearToLogFrequency) {
    NodeHarness node("Sound.LinearToLogFrequency", SoundNodeSettings{});
    node.SetFloat(0, 0.5f);
    node.Run();
    CHECK(math::Abs(node.FloatOut(0) - 632.4555f) < 1.0e-2f);
    node.SetFloat(4, 2000.0f);
    node.Run();
    CHECK(math::Abs(node.FloatOut(0) - 200.0f) < 1.0e-2f);
    node.SetFloat(0, 2.0f);
    node.Run();
    CHECK(node.FloatOut(0) == 2000.0f);
}

// Note Quantizer: 동점은 작은 degree(61 → 60, 66 → 65), 꼭대기(다음 뿌리)가 더 가까우면 그것(71.6 →
// 72), 범위 7에선 꼭대기가 7(UE는 12 — 4로 감), 빈 배열은 그대로.
TEST(SoundGraph_MidiNoteQuantizer) {
    const float major[] = {11, 0, 2, 4, 5, 7, 9};
    NodeHarness node("Sound.MidiNoteQuantizer", SoundNodeSettings{});
    node.SetArray(3, SoundArrayView{major, 7});
    const float notes[] = {61.0f, 66.0f, 71.6f, 48.0f};
    const float expected[] = {60.0f, 65.0f, 72.0f, 48.0f};
    for (uint32 index = 0; index < 4; ++index) {
        node.SetFloat(0, notes[index]);
        node.Run();
        CHECK(math::Abs(node.FloatOut(0) - expected[index]) < 1.0e-5f);
    }

    const float triad[] = {0, 2, 4};
    NodeHarness ranged("Sound.MidiNoteQuantizer", SoundNodeSettings{});
    ranged.SetArray(3, SoundArrayView{triad, 3});
    ranged.SetFloat(2, 7.0f);
    ranged.SetFloat(0, 6.4f);
    ranged.Run();
    CHECK(math::Abs(ranged.FloatOut(0) - 7.0f) < 1.0e-5f);

    NodeHarness empty("Sound.MidiNoteQuantizer", SoundNodeSettings{});
    empty.SetFloat(0, 61.3f);
    empty.Run();
    CHECK(empty.FloatOut(0) == 61.3f);
}

// Scale to Note Array: Major 일곱(0 … 11), 화음음 {0, 4, 7, 11}, 범위 밖은 마지막(Hindu)으로
// 자른다.
TEST(SoundGraph_ScaleToNoteArray) {
    NodeHarness node("Sound.ScaleToNoteArray", SoundNodeSettings{});
    node.Run();
    SoundArrayView scale = node.ArrayOut(0);
    CHECK(scale.count == 7);
    CHECK(scale.Elements<float>()[0] == 0.0f);
    CHECK(scale.Elements<float>()[6] == 11.0f);
    node.SetBool(1, true);
    node.Run();
    scale = node.ArrayOut(0);
    CHECK(scale.count == 4);
    CHECK(scale.Elements<float>()[1] == 4.0f);
    node.SetBool(1, false);
    node.SetInt(0, 99);
    node.Run();
    scale = node.ArrayOut(0);
    CHECK(scale.count == 7);
    CHECK(scale.Elements<float>()[5] == 8.0f);
}

} // namespace sound_graph_spatial_music_tests_file
