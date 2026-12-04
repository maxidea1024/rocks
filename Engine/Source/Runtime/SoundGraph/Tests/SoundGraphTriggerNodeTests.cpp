#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f5a trigger·값 노드 시험이다(Docs/Design/AudioSystem 3.57.24절 — UE 5.8 노드 의미): 입력을
// 입력 순서대로 처리하는 UE 규칙, 다음 블록으로 넘어가는 trigger(Delay·Pipe·Repeat), seed 규칙,
// TriggerBuffer 정렬 삽입·RemoveAfter·구간 처리.
namespace sound_graph_trigger_node_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr double Rate = static_cast<double>(audio::DefaultMixSampleRate);

double FramesToSeconds(uint32 frames) noexcept {
    return static_cast<double>(frames) / Rate;
}

SoundNodeSettings TypeSettings(SoundPinType type, int32 second = 0) noexcept {
    return Ints(static_cast<int32>(type), second);
}

} // namespace

// TriggerBuffer: 어느 순서로 더해도 오름차순·같은 frame 하나, RemoveAfter, 구간 처리(pre·on).
TEST(SoundGraph_TriggerBufferOrdering) {
    TriggerBuffer buffer;
    buffer.Add(50);
    buffer.Add(5);
    buffer.Add(20);
    buffer.Add(20);
    CHECK(SameFrames(buffer, {5, 20, 50}));
    uint32 segments = 0;
    uint32 covered = 0;
    buffer.ExecuteBlock(
        Block, [&](uint32 from, uint32 to) noexcept { covered += to - from; },
        [&](uint32 from, uint32 to) noexcept {
            ++segments;
            covered += to - from;
        });
    CHECK(segments == 3 && covered == Block);
    buffer.RemoveAfter(20);
    CHECK(SameFrames(buffer, {5, 20}));
    buffer.RemoveAfter(0);
    CHECK(buffer.count == 0);
}

// Any·Accumulate: 합집합, 모든 입력이 오면 한 번(자동 초기화 없으면 잠김, 있으면 다시).
TEST(SoundGraph_TriggerAnyAccumulate) {
    NodeHarness any("Sound.TriggerAny", Ints(2));
    any.TriggerIn(0).Add(10);
    any.TriggerIn(0).Add(50);
    any.TriggerIn(1).Add(5);
    any.TriggerIn(1).Add(50);
    any.Run();
    CHECK(SameFrames(any.TriggerOut(0), {5, 10, 50}));

    NodeHarness accumulate("Sound.TriggerAccumulate", Ints(2));
    accumulate.TriggerIn(0).Add(10);
    accumulate.TriggerIn(1).Add(20);
    accumulate.Run();
    CHECK(SameFrames(accumulate.TriggerOut(0), {20}));
    accumulate.TriggerIn(0).Add(1);
    accumulate.TriggerIn(1).Add(2);
    accumulate.Run();
    CHECK(accumulate.TriggerOut(0).count == 0);
    // 자동 초기화를 켜면 남아 있던 입력 표지로 첫 trigger(frame 1)에서 다시 낸다(UE와 같다 — 표지는
    // 잠긴 동안에도 남는다). 그 뒤 입력 1만 온 것은 모자라다.
    accumulate.SetBool(2, true);
    accumulate.TriggerIn(0).Add(1);
    accumulate.TriggerIn(1).Add(2);
    accumulate.Run();
    CHECK(SameFrames(accumulate.TriggerOut(0), {1}));
}

// Control·Once·Toggle: 입력 순서 규칙(같은 블록의 Open은 앞 frame의 Trigger In에도 적용, Once의
// Reset은 다음 블록부터, Toggle은 Off가 이긴다).
TEST(SoundGraph_TriggerGates) {
    NodeHarness control("Sound.TriggerControl", {});
    control.TriggerIn(1).Add(100);
    control.TriggerIn(0).Add(50);
    control.Run();
    CHECK(SameFrames(control.TriggerOut(0), {50}));
    control.TriggerIn(2).Add(0);
    control.TriggerIn(0).Add(10);
    control.Run();
    CHECK(control.TriggerOut(0).count == 0);

    NodeHarness once("Sound.TriggerOnce", {});
    once.TriggerIn(0).Add(5);
    once.TriggerIn(0).Add(9);
    once.TriggerIn(1).Add(7);
    once.Run();
    CHECK(SameFrames(once.TriggerOut(0), {5}));
    once.TriggerIn(0).Add(3);
    once.Run();
    CHECK(SameFrames(once.TriggerOut(0), {3}));

    NodeHarness toggle("Sound.TriggerToggle", {});
    toggle.TriggerIn(1).Add(4);
    toggle.TriggerIn(0).Add(8);
    toggle.Run();
    CHECK(SameFrames(toggle.TriggerOut(0), {4, 8}));
    CHECK(!toggle.BoolOut(1));
}

// Counter: 첫 trigger는 시작 값, 그 뒤 간격씩, 자동 초기화 수를 넘으면 시작 값과 On Reset.
TEST(SoundGraph_TriggerCounter) {
    NodeHarness counter("Sound.TriggerCounter", {});
    counter.SetFloat(2, 10.0f);
    counter.SetFloat(3, 2.0f);
    counter.TriggerIn(0).Add(1);
    counter.TriggerIn(0).Add(2);
    counter.TriggerIn(0).Add(3);
    counter.Run();
    CHECK(counter.IntOut(2) == 3);
    CHECK(counter.FloatOut(3) == 14.0f);
    counter.SetInt(4, 2);
    counter.TriggerIn(1).Add(0);
    counter.TriggerIn(0).Add(1);
    counter.TriggerIn(0).Add(2);
    counter.TriggerIn(0).Add(3);
    counter.Run();
    CHECK(SameFrames(counter.TriggerOut(1), {0, 3}));
    CHECK(counter.IntOut(2) == 1 && counter.FloatOut(3) == 10.0f);
}

// Delay: 블록을 넘는 지연은 다음 블록 frame으로, 새 trigger는 기다리던 것을 지운다(마지막 하나만).
// Pipe: trigger마다 따로 늦춘다.
TEST(SoundGraph_TriggerDelayPipe) {
    constexpr uint32 DelayFrames = 300;
    NodeHarness delay("Sound.TriggerDelay", {});
    delay.SetTime(2, FramesToSeconds(DelayFrames));
    delay.TriggerIn(0).Add(10);
    delay.Run();
    CHECK(delay.TriggerOut(0).count == 0);
    delay.Run();
    CHECK(SameFrames(delay.TriggerOut(0), {10 + DelayFrames - Block}));
    delay.TriggerIn(0).Add(10);
    delay.TriggerIn(0).Add(20);
    delay.Run();
    delay.Run();
    CHECK(SameFrames(delay.TriggerOut(0), {20 + DelayFrames - Block}));

    NodeHarness pipe("Sound.TriggerPipe", {});
    pipe.SetTime(2, FramesToSeconds(DelayFrames));
    pipe.TriggerIn(0).Add(10);
    pipe.TriggerIn(0).Add(20);
    pipe.Run();
    CHECK(pipe.TriggerOut(0).count == 0);
    pipe.Run();
    CHECK(SameFrames(pipe.TriggerOut(0), {10 + DelayFrames - Block, 20 + DelayFrames - Block}));
}

// Repeat: Start 블록 frame 0부터 주기마다, 블록을 넘는 위치는 다음 블록으로, 횟수를 채우면 멈춘다.
TEST(SoundGraph_TriggerRepeat) {
    constexpr uint32 PeriodFrames = 100;
    NodeHarness repeat("Sound.TriggerRepeat", {});
    repeat.SetTime(2, FramesToSeconds(PeriodFrames));
    repeat.SetInt(3, 4);
    repeat.TriggerIn(0).Add(30);
    repeat.Run();
    CHECK(SameFrames(repeat.TriggerOut(0), {0, 100, 200}));
    repeat.Run();
    CHECK(SameFrames(repeat.TriggerOut(0), {300 - Block}));
    repeat.Run();
    CHECK(repeat.TriggerOut(0).count == 0);
}

// Select·Sequence·Route.
TEST(SoundGraph_TriggerRouting) {
    NodeHarness select("Sound.TriggerSelect", Ints(3));
    select.SetInt(1, 2);
    select.TriggerIn(0).Add(7);
    select.Run();
    CHECK(SameFrames(select.TriggerOut(2), {7}) && select.TriggerOut(1).count == 0);
    select.SetInt(1, 5);
    select.TriggerIn(0).Add(7);
    select.Run();
    CHECK(select.TriggerOut(0).count == 0 && select.TriggerOut(2).count == 0);

    NodeHarness sequence("Sound.TriggerSequence", Ints(2));
    sequence.TriggerIn(0).Add(1);
    sequence.TriggerIn(0).Add(2);
    sequence.TriggerIn(0).Add(3);
    sequence.Run();
    CHECK(SameFrames(sequence.TriggerOut(0), {1, 3}) && SameFrames(sequence.TriggerOut(1), {2}));

    NodeHarness route("Sound.TriggerRoute", TypeSettings(SoundPinType::Float, 2));
    route.SetFloat(1, 0.25f);
    route.SetFloat(3, 0.75f);
    route.Run();
    CHECK(route.FloatOut(1) == 0.25f);
    route.TriggerIn(2).Add(9);
    route.Run();
    CHECK(SameFrames(route.TriggerOut(0), {9}) && route.FloatOut(1) == 0.75f);
}

// Compare·On Threshold(Audio 오름 — 엄격 비교, 블록 사이 이전 표본)·On Value Change·On NaN.
TEST(SoundGraph_TriggerConditions) {
    NodeHarness compare("Sound.TriggerCompare", TypeSettings(SoundPinType::Int));
    compare.SetInt(1, 3);
    compare.SetInt(2, 5);
    compare.SetInt(3, 2);
    compare.TriggerIn(0).Add(4);
    compare.Run();
    CHECK(SameFrames(compare.TriggerOut(0), {4}) && compare.TriggerOut(1).count == 0);

    NodeHarness threshold("Sound.TriggerOnThreshold", TypeSettings(SoundPinType::Audio));
    threshold.SetFloat(1, 0.5f);
    float* samples = threshold.AudioIn(0);
    for (uint32 frame = 0; frame < Block; ++frame) {
        samples[frame] = frame >= 100 && frame < 200 ? 0.8f : (frame == 220 ? 0.5f : 0.0f);
    }

    threshold.Run();
    CHECK(SameFrames(threshold.TriggerOut(0), {100}));
    samples[0] = 0.9f;
    threshold.Run();
    CHECK(SameFrames(threshold.TriggerOut(0), {0, 100}));

    NodeHarness change("Sound.TriggerOnValueChange", TypeSettings(SoundPinType::Float));
    change.Run();
    CHECK(change.TriggerOut(0).count == 0);
    change.SetFloat(0, 2.0f);
    change.Run();
    CHECK(SameFrames(change.TriggerOut(0), {0}));
    change.Run();
    CHECK(change.TriggerOut(0).count == 0);

    NodeHarness nan("Sound.TriggerOnNan", {});
    float* audio = nan.AudioIn(0);
    constexpr uint32 QuietNanBits = 0x7fc00000u;
    float quiet = 0.0f;
    platform::MemoryCopy(&quiet, &QuietNanBits, sizeof(quiet));
    audio[3] = quiet;
    audio[9] = quiet;
    nan.SetBool(1, true);
    nan.Run();
    CHECK(SameFrames(nan.TriggerOut(0), {3}));
}

// Value: Reset 뒤 Set(둘 다면 Set 값), 출력 trigger는 입력 frame 그대로.
TEST(SoundGraph_ValueNode) {
    NodeHarness value("Sound.Value", TypeSettings(SoundPinType::Int));
    value.SetInt(2, 1);
    value.SetInt(3, 9);
    value.Run();
    CHECK(value.IntOut(2) == 1);
    value.TriggerIn(0).Add(5);
    value.TriggerIn(1).Add(50);
    value.Run();
    CHECK(value.IntOut(2) == 9);
    CHECK(SameFrames(value.TriggerOut(0), {5}) && SameFrames(value.TriggerOut(1), {50}));
}

// Random·Chance: seed −1은 인스턴스 seed와 노드 번호(같은 seed·노드면 같은 수열, 노드가 다르면
// 다른 수열), 명시 seed는 노드와 상관없이 같은 수열, Int min > max는 min, 확률 1·0.
TEST(SoundGraph_RandomNodes) {
    constexpr uint64 InstanceSeed = 42;
    constexpr int32 Draws = 8;
    const auto sequence = [&](uint32 node, int32 seed, float (&out)[Draws]) noexcept {
        NodeHarness random("Sound.Random", TypeSettings(SoundPinType::Float), InstanceSeed, node);
        random.SetInt(2, seed);
        for (float& value : out) {
            random.TriggerIn(0).Add(0);
            random.Run();
            value = random.FloatOut(2);
        }
    };

    float first[Draws] = {};
    float again[Draws] = {};
    float other[Draws] = {};
    sequence(1, -1, first);
    sequence(1, -1, again);
    sequence(2, -1, other);
    bool same = true;
    bool differs = false;
    for (int32 index = 0; index < Draws; ++index) {
        same = same && first[index] == again[index];
        differs = differs || first[index] != other[index];
        CHECK(first[index] >= 0.0f && first[index] < 1.0f);
    }

    CHECK(same && differs);
    float seededA[Draws] = {};
    float seededB[Draws] = {};
    sequence(1, 7, seededA);
    sequence(2, 7, seededB);
    bool seededSame = true;
    for (int32 index = 0; index < Draws; ++index) {
        seededSame = seededSame && seededA[index] == seededB[index];
    }

    CHECK(seededSame);
    NodeHarness integer("Sound.Random", TypeSettings(SoundPinType::Int), InstanceSeed);
    integer.SetInt(3, 9);
    integer.SetInt(4, 2);
    integer.TriggerIn(0).Add(0);
    integer.Run();
    CHECK(integer.IntOut(2) == 9);

    NodeHarness chance("Sound.TriggerChance", {}, InstanceSeed);
    for (uint32 frame = 0; frame < Block; frame += 16) {
        chance.TriggerIn(0).Add(frame);
    }

    chance.Run();
    CHECK(chance.TriggerOut(0).count == Block / 16 && chance.TriggerOut(1).count == 0);
    chance.SetFloat(3, 0.0f);
    chance.TriggerIn(0).Add(3);
    chance.Run();
    CHECK(chance.TriggerOut(0).count == 0 && SameFrames(chance.TriggerOut(1), {3}));
}

// Interp To: 목표가 바뀌면 블록마다 선형으로 가고 시간 뒤 목표다. Sample And Hold: trigger frame
// 표본을 다음 trigger까지.
TEST(SoundGraph_InterpAndHold) {
    NodeHarness interp("Sound.InterpTo", {});
    interp.Run();
    CHECK(interp.FloatOut(0) == 1.0f);
    // 4블록 시간에 0으로 간다. UE 걸음은 (목표 − 값) × dt ÷ (시간 − 지난 시간)이고 지난 시간을 먼저
    // 더하므로 1/3·1/2·1 걸음으로 세 블록 만에 닿는다.
    interp.SetTime(0, FramesToSeconds(Block * 4));
    interp.SetFloat(1, 0.0f);
    interp.Run();
    CHECK(math::Abs(interp.FloatOut(0) - 2.0f / 3.0f) < 1.0e-5f);
    interp.Run();
    CHECK(math::Abs(interp.FloatOut(0) - 1.0f / 3.0f) < 1.0e-5f);
    interp.Run();
    CHECK(interp.FloatOut(0) == 0.0f);

    NodeHarness hold("Sound.SampleAndHold", {});
    float* input = hold.AudioIn(1);
    for (uint32 frame = 0; frame < Block; ++frame) {
        input[frame] = static_cast<float>(frame);
    }

    hold.TriggerIn(0).Add(10);
    hold.TriggerIn(0).Add(100);
    hold.Run();
    CHECK(hold.AudioOut(1)[5] == 0.0f && hold.AudioOut(1)[50] == 10.0f &&
          hold.AudioOut(1)[200] == 100.0f);
    CHECK(SameFrames(hold.TriggerOut(0), {10, 100}));
}

} // namespace sound_graph_trigger_node_tests_file
