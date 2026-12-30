#include "../Private/AudioModulationRouting.h"
#include "AudioEngineTestSupport.h"

#include <AudioAssets/MixBusData.h>
#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

// AU10b4 모듈레이션 대상 시험이다(Docs/Design/AudioSystem 3.53.4·3.53.5절): routing 표 열 줄(순수
// 함수), 볼륨 대상(출력이 버스 값만큼, 바뀔 때 계단 없이 묶음 간격 ramp), pitch 대상(Bipolar 버스
// +12 반음 → one-shot이 절반 길이), 출력 버스 출력 볼륨 모듈레이터, 재생 중 routing 바꾸기(Set·
// Remove). Inline 제어 + Manual 렌더 + Null Manual.
using namespace rocks;
namespace audio_modulation_target_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float Tolerance = 1e-3f;
constexpr uint32 CaptureBlocks = 48;
constexpr uint32 OneShotFrames = 4 * PumpFrames;

// 키·종류·매개변수만 둔 버스 스냅숏이다(에셋 없이 시험이 바로 만든다).
ControlModulatorRef
MakeBus(Allocator& allocator, uint64 key,
        audio::ControlParameterKind kind = audio::ControlParameterKind::Linear) noexcept {
    auto made = SharedPtr<ControlModulatorData>::TryMake(allocator);
    if (!made) {
        return {};
    }

    ControlModulatorData& data = *made.Value().Get();
    data.key = key;
    data.serial = NextControlModulationSerial();
    data.kind = ControlModulatorKind::Bus;
    data.parameter = audio::DefaultControlParameter(kind);
    return made.Value();
}

SoundModulationDestinationValue Layer(float value, ModulationRouting routing,
                                      const ControlModulatorRef& modulator) noexcept {
    SoundModulationDestinationValue layer;
    layer.value = value;
    layer.routing = routing;
    if (modulator) {
        (void)layer.modulators.AddUnique(modulator);
    }

    return layer;
}

bool Has(const engine_audio_detail::ModulationRoutingResult& result, uint64 key) noexcept {
    return result.modulators.Contains(key);
}

// 출력 캡처의 마지막 블록 왼쪽 표본 절댓값이다.
float LastLevel(const Array<float>& capture, usize framesWritten) noexcept {
    return framesWritten == 0 ? 0.0f : math::Abs(capture[(framesWritten - 1) * 2]);
}

uint64 EventFrame(const EventLog& log, PlaybackEventKind kind) noexcept {
    for (const PlaybackEvent& event : log.events) {
        if (event.kind == kind) {
            return event.mixFrame;
        }
    }

    return audio::UnsetMixFrame;
}

} // namespace

// routing 표(3.53.4절): 재생·사운드 routing 조합마다 모듈레이터 집합과 기본값.
TEST(EngineAudio_ModulationRoutingTable) {
    SystemAllocator allocator;
    const ControlModulatorRef p = MakeBus(allocator, 11);
    const ControlModulatorRef s = MakeBus(allocator, 22);
    const ControlModulatorRef c = MakeBus(allocator, 33);
    REQUIRE(p && s && c);
    const SoundModulationDestinationValue category = Layer(-3.0f, ModulationRouting::Inherit, c);
    const audio::ControlDestination volume = audio::ControlDestination::Volume;
    struct Row {
        ModulationRouting playback;
        ModulationRouting sound;
        bool hasP;
        bool hasS;
        bool hasC;
        float base;
    };

    const Row rows[] = {
        {ModulationRouting::Union, ModulationRouting::Union, true, true, true, -1.0f},
        {ModulationRouting::Union, ModulationRouting::Inherit, true, false, true, -1.0f},
        {ModulationRouting::Union, ModulationRouting::Override, true, true, false, -1.0f},
        {ModulationRouting::Union, ModulationRouting::Disable, true, false, false, -1.0f},
        {ModulationRouting::Inherit, ModulationRouting::Union, false, true, true, -2.0f},
        {ModulationRouting::Inherit, ModulationRouting::Inherit, false, false, true, -3.0f},
        {ModulationRouting::Inherit, ModulationRouting::Override, false, true, false, -2.0f},
        {ModulationRouting::Inherit, ModulationRouting::Disable, false, false, false, 0.0f},
        {ModulationRouting::Override, ModulationRouting::Union, true, false, false, -1.0f},
        {ModulationRouting::Disable, ModulationRouting::Union, false, false, false, 0.0f},
    };
    for (const Row& row : rows) {
        const SoundModulationDestinationValue playback = Layer(-1.0f, row.playback, p);
        const SoundModulationDestinationValue sound = Layer(-2.0f, row.sound, s);
        const engine_audio_detail::ModulationRoutingResult result =
            engine_audio_detail::ResolveModulationRouting(&playback, sound, &category, volume);
        CHECK(Has(result, 11) == row.hasP);
        CHECK(Has(result, 22) == row.hasS);
        CHECK(Has(result, 33) == row.hasC);
        CHECK(result.baseUnit == row.base);
    }

    // 재생 층 없음 = Inherit, 분류 없음 = 매개변수 기본(HighPass 20 Hz), 같은 키는 한 번.
    const SoundModulationDestinationValue sound = Layer(-2.0f, ModulationRouting::Inherit, s);
    const engine_audio_detail::ModulationRoutingResult none =
        engine_audio_detail::ResolveModulationRouting(nullptr, sound, nullptr,
                                                      audio::ControlDestination::HighPass);
    CHECK(none.modulators.count == 0 && none.baseUnit == 20.0f);
    const SoundModulationDestinationValue same = Layer(-1.0f, ModulationRouting::Union, s);
    const SoundModulationDestinationValue soundUnion = Layer(-2.0f, ModulationRouting::Override, s);
    const engine_audio_detail::ModulationRoutingResult merged =
        engine_audio_detail::ResolveModulationRouting(&same, soundUnion, &category, volume);
    CHECK(merged.modulators.count == 1);
}

// 볼륨 대상: 출력이 버스 값만큼 줄고, 바뀌는 구간은 한 블록이 아니라 묶음 간격 ramp라 중간 표본이
// 여럿이다(계단 없음). 재생 중 routing Set·Remove도 같은 경로다.
TEST(EngineAudio_ModulationVolumeDestination) {
    SystemAllocator allocator;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    Array<float> capture(fixture.allocator);
    REQUIRE(capture.TryResize(static_cast<usize>(CaptureBlocks) * PumpFrames * 2));
    fixture.audio->Device()->NullOutput()->CaptureTo(Span<float>(capture.Data(), capture.Size()));
    const ControlModulatorRef bus = MakeBus(allocator, 41);
    REQUIRE(bus);
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, 0.25f, TestRate);
    playable.looping = true;
    playable.modulation[audio::ControlDestination::Volume] =
        Layer(0.0f, ModulationRouting::Override, bus);
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(sound);
    auto handle = fixture.audio->Play2D(sound.Value());
    REQUIRE(handle);
    REQUIRE(fixture.Frames(6));
    usize written = 6 * PumpFrames;
    const float full = LastLevel(capture, written);
    CHECK(full > 0.01f);
    CHECK(fixture.audio->ControlStats().controlModulators == 1);
    REQUIRE(fixture.audio->SetGlobalControlBusValue(bus, 0.5f, 0.0f));
    const usize before = written;
    REQUIRE(fixture.Frames(6));
    written += 6 * PumpFrames;
    CHECK(math::Abs(LastLevel(capture, written) / full - 0.5f) < Tolerance);
    // 바뀌는 구간: 0.5·full과 full 사이 표본이 한 블록(256 frame 기본 ramp)보다 많다.
    uint32 between = 0;
    for (usize frame = before; frame < written; ++frame) {
        const float level = math::Abs(capture[frame * 2]);
        between += level > 0.5f * full + Tolerance && level < full - Tolerance ? 1u : 0u;
    }

    CHECK(between > audio::DefaultParamRampFrames);

    // 재생 중 routing: 값 0인 버스로 Set(Override)하면 소리가 사라지고, Remove하면 돌아온다.
    const ControlModulatorRef mute = MakeBus(allocator, 42);
    REQUIRE(mute);
    REQUIRE(fixture.audio->SetGlobalControlBusValue(mute, 0.0f, 0.0f));
    REQUIRE(fixture.audio->SetModulationRouting(handle.Value(), audio::ControlDestination::Volume,
                                                Span<const ControlModulatorRef>(&mute, 1),
                                                ModulationRouting::Override));
    REQUIRE(fixture.Frames(6));
    written += 6 * PumpFrames;
    CHECK(LastLevel(capture, written) < Tolerance);
    REQUIRE(fixture.audio->RemoveModulationRouting(handle.Value(),
                                                   audio::ControlDestination::Volume,
                                                   Span<const ControlModulatorRef>(&mute, 1)));
    REQUIRE(fixture.Frames(6));
    written += 6 * PumpFrames;
    CHECK(math::Abs(LastLevel(capture, written) - full) < Tolerance);
    REQUIRE(fixture.audio->Stop(handle.Value()));
}

// 도는 버스를 bypass로 고치면 버스 값은 그대로여도 볼륨 대상이 바로 다시 계산된다(3.60c.4절).
TEST(EngineAudio_ModulationUpdateReachesDestination) {
    SystemAllocator allocator;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    Array<float> capture(fixture.allocator);
    REQUIRE(capture.TryResize(static_cast<usize>(CaptureBlocks) * PumpFrames * 2));
    fixture.audio->Device()->NullOutput()->CaptureTo(Span<float>(capture.Data(), capture.Size()));
    const ControlModulatorRef bus = MakeBus(allocator, 51);
    REQUIRE(bus);
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, 0.25f, TestRate);
    playable.looping = true;
    playable.modulation[audio::ControlDestination::Volume] =
        Layer(0.0f, ModulationRouting::Override, bus);
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(sound);
    auto handle = fixture.audio->Play2D(sound.Value());
    REQUIRE(handle);
    REQUIRE(fixture.audio->SetGlobalControlBusValue(bus, 0.5f, 0.0f));
    REQUIRE(fixture.Frames(6));
    usize written = 6 * PumpFrames;
    const float half = LastLevel(capture, written);
    REQUIRE(half > 0.01f);

    auto bypassed = SharedPtr<ControlModulatorData>::TryMake(allocator, *bus);
    REQUIRE(bypassed);
    bypassed.Value()->serial = NextControlModulationSerial();
    bypassed.Value()->bypass = true;
    REQUIRE(fixture.audio->UpdateControlModulator(ControlModulatorRef(Move(bypassed.Value()))));
    REQUIRE(fixture.Frames(6));
    written += 6 * PumpFrames;
    CHECK(math::Abs(LastLevel(capture, written) / half - 2.0f) < 2.0f * Tolerance);
    const Optional<float> value = fixture.audio->ControlValue(51);
    CHECK(value && value.Value() == 0.5f);
    REQUIRE(fixture.audio->Stop(handle.Value()));
}

// pitch 대상: Bipolar 버스 값 1 → +12 반음 → one-shot이 절반 길이로 끝난다.
TEST(EngineAudio_ModulationPitchDestination) {
    SystemAllocator allocator;
    uint64 lengths[2] = {};
    for (uint32 run = 0; run < 2; ++run) {
        AudioEngine fixture(DeterministicOptions(true));
        REQUIRE(fixture.initialized);
        const ControlModulatorRef bus =
            MakeBus(allocator, 51, audio::ControlParameterKind::Bipolar);
        REQUIRE(bus);
        if (run == 1) {
            REQUIRE(fixture.audio->SetGlobalControlBusValue(bus, 1.0f, 0.0f));
            REQUIRE(fixture.Frames(2));
        }

        SoundPlayable playable;
        playable.pcm = MakeConstantPcm(fixture.allocator, 0.25f, OneShotFrames);
        playable.modulation[audio::ControlDestination::Pitch] =
            Layer(0.0f, ModulationRouting::Override, bus);
        auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
        REQUIRE(sound);
        EventLog log(fixture.allocator);
        PlayOptions options;
        options.onEvent = log.Callback(fixture.allocator);
        REQUIRE(fixture.audio->Play2D(sound.Value(), Move(options)));
        for (uint32 frame = 0; frame < MaxTestFrames && log.Count(PlaybackEventKind::Ended) == 0;
             ++frame) {
            REQUIRE(fixture.Frame());
        }

        REQUIRE(log.Count(PlaybackEventKind::Ended) == 1);
        lengths[run] =
            EventFrame(log, PlaybackEventKind::Ended) - EventFrame(log, PlaybackEventKind::Started);
    }

    CHECK(lengths[0] >= OneShotFrames);
    CHECK(math::Abs(static_cast<double>(lengths[1]) - static_cast<double>(lengths[0]) / 2.0) <=
          static_cast<double>(audio::DefaultMixBlockFrames));
}

// 출력 버스 출력 볼륨 모듈레이터: 버스 값 0.5면 그 버스로 간 소리가 절반이다.
TEST(EngineAudio_ModulationMixBusDestination) {
    SystemAllocator allocator;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    Array<float> capture(fixture.allocator);
    REQUIRE(capture.TryResize(static_cast<usize>(CaptureBlocks) * PumpFrames * 2));
    fixture.audio->Device()->NullOutput()->CaptureTo(Span<float>(capture.Data(), capture.Size()));
    const ControlModulatorRef control = MakeBus(allocator, 61);
    REQUIRE(control);
    auto chain = SharedPtr<MixBusChain>::TryMake(allocator);
    REQUIRE(chain);
    MixBusLinkValue& link = chain.Value()->links[chain.Value()->depth++];
    link.key = 0x6d6f6462757331ull;
    REQUIRE(link.outputVolumeModulators.AddUnique(control));
    chain.Value()->serial = NextMixBusSerial();
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, 0.25f, TestRate);
    playable.looping = true;
    playable.bus = chain.Value();
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(sound);
    auto handle = fixture.audio->Play2D(sound.Value());
    REQUIRE(handle);
    REQUIRE(fixture.Frames(6));
    usize written = 6 * PumpFrames;
    const float full = LastLevel(capture, written);
    CHECK(full > 0.01f);
    REQUIRE(fixture.audio->SetGlobalControlBusValue(control, 0.5f, 0.0f));
    REQUIRE(fixture.Frames(6));
    written += 6 * PumpFrames;
    CHECK(math::Abs(LastLevel(capture, written) / full - 0.5f) < Tolerance);
    REQUIRE(fixture.audio->Stop(handle.Value()));
}

// 리뷰 반영: AddModulationRouting은 재생 층을 Union으로 바꿔 사운드 모듈레이터와 곱한다. 재생이
// 끝나고 전역 값을 지우면 모듈레이터 칸이 모두 빠진다(기록 해제 경로).
TEST(EngineAudio_ModulationAddRoutingAndLifetime) {
    SystemAllocator allocator;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    Array<float> capture(fixture.allocator);
    REQUIRE(capture.TryResize(static_cast<usize>(CaptureBlocks) * PumpFrames * 2));
    fixture.audio->Device()->NullOutput()->CaptureTo(Span<float>(capture.Data(), capture.Size()));
    const ControlModulatorRef soundBus = MakeBus(allocator, 71);
    const ControlModulatorRef playBus = MakeBus(allocator, 72);
    REQUIRE(soundBus && playBus);
    REQUIRE(fixture.audio->SetGlobalControlBusValue(soundBus, 0.5f, 0.0f));
    REQUIRE(fixture.audio->SetGlobalControlBusValue(playBus, 0.5f, 0.0f));
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, 0.25f, TestRate);
    playable.looping = true;
    playable.modulation[audio::ControlDestination::Volume] =
        Layer(0.0f, ModulationRouting::Override, soundBus);
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(sound);
    auto handle = fixture.audio->Play2D(sound.Value());
    REQUIRE(handle);
    REQUIRE(fixture.Frames(6));
    usize written = 6 * PumpFrames;
    const float half = LastLevel(capture, written);
    REQUIRE(half > 0.01f);
    REQUIRE(fixture.audio->AddModulationRouting(handle.Value(), audio::ControlDestination::Volume,
                                                Span<const ControlModulatorRef>(&playBus, 1)));
    REQUIRE(fixture.Frames(6));
    written += 6 * PumpFrames;
    CHECK(math::Abs(LastLevel(capture, written) / half - 0.5f) < Tolerance);

    REQUIRE(fixture.audio->Stop(handle.Value(), 0));
    REQUIRE(fixture.audio->ClearAllGlobalControlBusValues(0.0f));
    for (uint32 frame = 0;
         frame < MaxTestFrames && fixture.audio->ControlStats().controlModulators != 0; ++frame) {
        REQUIRE(fixture.Frame());
    }

    CHECK(fixture.audio->ControlStats().controlModulators == 0);
}

} // namespace audio_modulation_target_tests_file
