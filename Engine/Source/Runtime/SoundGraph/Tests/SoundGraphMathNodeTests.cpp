#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f5b 수학·혼합 노드 시험이다(Docs/Design/AudioSystem 3.57.24·3.57.26절 — UE 5.8 의미): 0 나눔·
// 나머지 부호·로그 밑, Abs·Min·Max·Clamp(min > max), Map Range(0 나눔·Int 버림·Audio clamped),
// Float ↔ Audio 변환, Crossfade, Switch And Ramp, Stereo Panner(Rocks가 고친 Linear 방향).
namespace sound_graph_math_node_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr float MathTolerance = 1.0e-5f;

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= MathTolerance;
}

SoundNodeSettings MathSettings(int32 operation, SoundPinType left, SoundPinType right) noexcept {
    SoundNodeSettings settings = Ints(operation, static_cast<int32>(left));
    settings.ints[2] = static_cast<int32>(right);
    return settings;
}

SoundNodeSettings TypeOf(SoundPinType type, int32 second = 0) noexcept {
    return Ints(static_cast<int32>(type), second);
}

constexpr int32 OperationDivide = 3;
constexpr int32 OperationModulo = 4;
constexpr int32 OperationPower = 5;
constexpr int32 OperationLog = 6;
constexpr int32 OperationAdd = 0;
constexpr int32 OperationSubtract = 1;

} // namespace

// 수학: Int 나눔은 버림·0 나눔은 왼쪽 그대로, 나머지는 나뉘는 수의 부호, 로그는 왼쪽이 밑,
// 거듭제곱, Audio + Float는 블록 상수, Audio − Audio는 표본마다. UE 등록 밖 변형은 설명이 거부한다.
TEST(SoundGraph_MathNodes) {
    NodeHarness divide("Sound.Math",
                       MathSettings(OperationDivide, SoundPinType::Int, SoundPinType::Int));
    divide.SetInt(0, 7);
    divide.SetInt(1, 2);
    divide.Run();
    CHECK(divide.IntOut(0) == 3);
    divide.SetInt(1, 0);
    divide.Run();
    CHECK(divide.IntOut(0) == 7);

    NodeHarness modulo("Sound.Math",
                       MathSettings(OperationModulo, SoundPinType::Int, SoundPinType::Int));
    modulo.SetInt(0, -5);
    modulo.SetInt(1, 3);
    modulo.Run();
    CHECK(modulo.IntOut(0) == -2);

    NodeHarness log("Sound.Math",
                    MathSettings(OperationLog, SoundPinType::Float, SoundPinType::Float));
    log.SetFloat(0, 2.0f);
    log.SetFloat(1, 8.0f);
    log.Run();
    CHECK(Near(log.FloatOut(0), 3.0f));

    NodeHarness power("Sound.Math",
                      MathSettings(OperationPower, SoundPinType::Float, SoundPinType::Float));
    power.SetFloat(0, 2.0f);
    power.SetFloat(1, 3.0f);
    power.Run();
    CHECK(Near(power.FloatOut(0), 8.0f));

    NodeHarness offset("Sound.Math",
                       MathSettings(OperationAdd, SoundPinType::Audio, SoundPinType::Float));
    offset.SetFloat(1, 0.5f);
    offset.AudioIn(0)[3] = 0.25f;
    offset.Run();
    CHECK(offset.AudioOut(0)[0] == 0.5f && offset.AudioOut(0)[3] == 0.75f);

    NodeHarness subtract("Sound.Math",
                         MathSettings(OperationSubtract, SoundPinType::Audio, SoundPinType::Audio));
    subtract.AudioIn(0)[1] = 1.0f;
    subtract.AudioIn(1)[1] = 0.25f;
    subtract.Run();
    CHECK(subtract.AudioOut(0)[1] == 0.75f);

    // UE에 없는 변형(Modulo Float)은 거부한다.
    const SoundNodeType* math = FindSoundNodeType("Sound.Math");
    SoundNodeLayout layout;
    CHECK(!math->describe(MathSettings(OperationModulo, SoundPinType::Float, SoundPinType::Float),
                          layout));
}

// Abs·Min·Max·Clamp: Time 절댓값, Audio 표본마다, Clamp min > max는 바꾸지 않는다(x < min → min, 그
// 밖 max).
TEST(SoundGraph_RangeNodes) {
    NodeHarness abs("Sound.Abs", TypeOf(SoundPinType::Time));
    abs.SetTime(0, -1.5);
    abs.Run();
    CHECK(abs.TimeOut(0) == 1.5);

    NodeHarness minimum("Sound.Min", TypeOf(SoundPinType::Audio));
    minimum.AudioIn(0)[0] = 0.5f;
    minimum.AudioIn(1)[0] = -0.5f;
    minimum.Run();
    CHECK(minimum.AudioOut(0)[0] == -0.5f);

    NodeHarness clamp("Sound.Clamp", TypeOf(SoundPinType::Float));
    clamp.SetFloat(1, 5.0f);
    clamp.SetFloat(2, 1.0f);
    clamp.SetFloat(0, 3.0f);
    clamp.Run();
    CHECK(clamp.FloatOut(0) == 5.0f);
    clamp.SetFloat(0, 7.0f);
    clamp.Run();
    CHECK(clamp.FloatOut(0) == 1.0f);
}

// Map Range: 비율·clamped, 입력 범위 폭이 0이면 v ≥ B ? 1 : 0, Int는 버림, Audio는 Clamped 핀대로.
TEST(SoundGraph_MapRange) {
    NodeHarness map("Sound.MapRange", TypeOf(SoundPinType::Float));
    map.SetFloat(0, 0.25f);
    map.SetFloat(4, 10.0f);
    map.Run();
    CHECK(Near(map.FloatOut(0), 2.5f));
    map.SetFloat(0, 2.0f);
    map.Run();
    CHECK(Near(map.FloatOut(0), 10.0f));
    map.SetBool(5, false);
    map.Run();
    CHECK(Near(map.FloatOut(0), 20.0f));
    map.SetFloat(1, 1.0f);
    map.SetFloat(2, 1.0f);
    map.SetFloat(0, 0.5f);
    map.Run();
    CHECK(map.FloatOut(0) == 0.0f);

    NodeHarness integer("Sound.MapRange", TypeOf(SoundPinType::Int));
    integer.SetInt(0, 33);
    integer.SetInt(4, 10);
    integer.Run();
    CHECK(integer.IntOut(0) == 3);

    NodeHarness audio("Sound.MapRange", TypeOf(SoundPinType::Audio));
    audio.AudioIn(0)[0] = 2.0f;
    audio.SetBool(5, false);
    audio.Run();
    CHECK(audio.AudioOut(0)[0] == 2.0f);
}

// Float ↔ Audio: 모든 표본을 값으로, 블록 평균.
TEST(SoundGraph_AudioConversions) {
    NodeHarness toAudio("Sound.Convert", Ints(static_cast<int32>(SoundPinType::Float),
                                              static_cast<int32>(SoundPinType::Audio)));
    toAudio.SetFloat(0, 0.3f);
    toAudio.Run();
    CHECK(toAudio.AudioOut(0)[0] == 0.3f && toAudio.AudioOut(0)[Block - 1] == 0.3f);

    NodeHarness toFloat("Sound.Convert", Ints(static_cast<int32>(SoundPinType::Audio),
                                              static_cast<int32>(SoundPinType::Float)));
    for (uint32 frame = 0; frame < Block / 2; ++frame) {
        toFloat.AudioIn(0)[frame] = 1.0f;
    }

    toFloat.Run();
    CHECK(Near(toFloat.FloatOut(0), 0.5f));
}

// Crossfade: Float는 이웃 두 입력 선형 보간, Audio 첫 블록은 0에서 이득을 올린다.
TEST(SoundGraph_Crossfade) {
    NodeHarness value("Sound.Crossfade", TypeOf(SoundPinType::Float, 3));
    value.SetFloat(1, 0.0f);
    value.SetFloat(2, 1.0f);
    value.SetFloat(3, 3.0f);
    value.SetFloat(0, 1.5f);
    value.Run();
    CHECK(Near(value.FloatOut(0), 2.0f));
    value.SetFloat(0, 9.0f);
    value.Run();
    CHECK(Near(value.FloatOut(0), 3.0f));

    NodeHarness audio("Sound.Crossfade", TypeOf(SoundPinType::Audio, 2));
    for (uint32 frame = 0; frame < Block; ++frame) {
        audio.AudioIn(1)[frame] = 1.0f;
    }

    audio.Run();
    CHECK(audio.AudioOut(0)[0] == 0.0f && audio.AudioOut(0)[Block - 1] > 0.9f);
    audio.Run();
    CHECK(audio.AudioOut(0)[0] == 1.0f);
}

// Switch And Ramp: trigger frame의 불연속(직전 출력 − 새 입력)을 시간 동안 선형으로 줄인다.
TEST(SoundGraph_SwitchAndRamp) {
    constexpr uint32 RampFrames = 100;
    NodeHarness ramp("Sound.SwitchAndRamp", {});
    ramp.SetTime(2, static_cast<double>(RampFrames) / audio::DefaultMixSampleRate);
    for (uint32 frame = 0; frame < Block; ++frame) {
        ramp.AudioIn(1)[frame] = 1.0f;
    }

    ramp.Run();
    for (uint32 frame = 0; frame < Block; ++frame) {
        ramp.AudioIn(1)[frame] = 0.0f;
    }

    ramp.TriggerIn(0).Add(0);
    ramp.Run();
    CHECK(Near(ramp.AudioOut(0)[0], 1.0f));
    CHECK(Near(ramp.AudioOut(0)[RampFrames / 2], 0.5f));
    CHECK(ramp.AudioOut(0)[RampFrames + 1] == 0.0f);
}

// Stereo Panner: Equal Power 가운데 0.7071, Linear pan −1은 왼쪽만(Rocks — UE는 뒤집힘), 법칙만
// 바꿔도 새 이득으로 옮긴다.
TEST(SoundGraph_StereoPanner) {
    NodeHarness panner("Sound.StereoPanner", {});
    for (uint32 frame = 0; frame < Block; ++frame) {
        panner.AudioIn(0)[frame] = 1.0f;
    }

    panner.Run();
    CHECK(Near(panner.AudioOut(0)[0], 0.70710678f) && Near(panner.AudioOut(1)[0], 0.70710678f));
    panner.SetFloat(1, -1.0f);
    panner.SetInt(2, 1);
    panner.Run();
    panner.Run();
    CHECK(Near(panner.AudioOut(0)[0], 1.0f) && Near(panner.AudioOut(1)[0], 0.0f));
    panner.SetInt(2, 0);
    panner.Run();
    panner.Run();
    CHECK(Near(panner.AudioOut(0)[0], 1.0f) && Near(panner.AudioOut(1)[0], 0.0f));
}

} // namespace sound_graph_math_node_tests_file
