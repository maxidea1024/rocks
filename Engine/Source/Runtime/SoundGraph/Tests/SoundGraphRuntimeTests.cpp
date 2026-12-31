#include <AudioAssets/SoundPcm.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AU10f2 SoundGraph 런타임 시험이다(Docs/Design/AudioSystem 3.57.3–3.57.6·3.57.13절): 빌더 오류
// (모르는 노드·타입·이중 연결·순환·출력 누락), 결정적 순서·Audio 칸 재사용, Clip Player(OnPlay·끝
// frame·pitch·loop), 생성기(임의 요청 크기·EndFrame·Reset), 파라미터(값 블록 시작·trigger), 기본
// 노드 값(변환·Mixer·Gain ramp).
using namespace rocks;
namespace sound_graph_runtime_tests_file {

using namespace rocks::soundgraph;

namespace {

constexpr float Tolerance = 1.0e-5f;
constexpr float RampStep = 1.0e-3f;
constexpr uint32 Block = SoundGraphBlockFrames;

bool Near(float actual, float expected, float tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

// frame × RampStep인 mono clip이다.
SharedPtr<const SoundPcm> RampClip(Allocator& allocator, uint32 frames,
                                   uint32 rate = audio::DefaultMixSampleRate) noexcept {
    auto made = SoundPcm::TryAllocate(allocator, 1, frames, rate);
    if (!made) {
        platform::Fatal("Sound graph test clip was not allocated");
    }

    Span<float> samples = made.Value()->MutableChannel(0);
    for (uint32 frame = 0; frame < frames; ++frame) {
        samples[frame] = static_cast<float>(frame) * RampStep;
    }

    return SharedPtr<const SoundPcm>(Move(made.Value()));
}

SoundNodeSettings Settings(int32 first = 0, int32 second = 0) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = first;
    settings.ints[1] = second;
    return settings;
}

// OnPlay → Clip Player(mono) → 출력, OnFinished 연결인 그래프다.
SharedPtr<const SoundGraphProgram> PlayerGraph(Allocator& allocator, SharedPtr<const SoundPcm> clip,
                                               float pitch = 0.0f, bool loop = false) noexcept {
    SoundGraphBuilder builder(allocator);
    const uint32 player = builder.AddNode("Sound.ClipPlayer", Settings(1)).Value();
    const uint32 clipIndex = builder.AddClip(Move(clip)).Value();
    SoundValue clipValue = SoundValue::Of(SoundPinType::Clip);
    clipValue.intValue = static_cast<int32>(clipIndex);
    bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player, 0).IsOk() &&
              builder.SetDefault(player, 2, clipValue).IsOk() &&
              builder.SetDefault(player, 4, SoundValue::Float(pitch)).IsOk() &&
              builder.SetDefault(player, 5, SoundValue::Bool(loop)).IsOk() &&
              builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
              builder.ConnectOutput(0, player, 10).IsOk() &&
              builder.ConnectFinished(player, 1).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph test program was not built");
    }

    return built.Value();
}

UniquePtr<SoundGraphInstance> MakeInstance(SharedPtr<const SoundGraphProgram> program,
                                           Allocator& allocator) noexcept {
    auto made = SoundGraphInstance::TryCreate(Move(program), SoundNodeEnvironment{}, allocator);
    if (!made) {
        platform::Fatal("Sound graph test instance was not created");
    }

    return Move(made.Value());
}

} // namespace

// 빌더 오류: 모르는 노드 NotFound, 타입이 다른 연결·이중 연결·예약 이름 InvalidArgument, 순환과
// 출력 형식 누락은 Build가 거부한다.
TEST(SoundGraph_BuilderErrors) {
    SystemAllocator allocator;
    {
        SoundGraphBuilder builder(allocator);
        CHECK(builder.AddNode("Sound.Nothing", {}).Error() == ErrorCode::NotFound);
        SoundGraphBuildError error;
        CHECK(!builder.Build(allocator, error));
        CHECK(error.code == SoundGraphBuildCode::UnknownNodeType);
    }

    {
        SoundGraphBuilder builder(allocator);
        const uint32 gain = builder.AddNode("Sound.Gain", {}).Value();
        SoundNodeSettings floatValue;
        floatValue.ints[0] = static_cast<int32>(SoundPinType::Float);
        const uint32 value = builder.AddNode("Sound.Value", floatValue).Value();
        CHECK(builder.Connect(value, 2, gain, 0).Error() == ErrorCode::InvalidArgument);
        CHECK(builder.FirstError().code == SoundGraphBuildCode::TypeMismatch);
    }

    {
        SoundGraphBuilder builder(allocator);
        const uint32 first = builder.AddNode("Sound.Gain", {}).Value();
        const uint32 second = builder.AddNode("Sound.Gain", {}).Value();
        REQUIRE(builder.Connect(first, 0, second, 0));
        CHECK(builder.Connect(first, 0, second, 0).Error() == ErrorCode::InvalidArgument);
        const SoundGraphBuildCode connected = builder.FirstError().code;
        CHECK(builder.LastError().code == connected);
        CHECK(builder.AddInput("OnPlay", SoundPinType::Float, SoundValue::Float(0.0f)).Error() ==
              ErrorCode::InvalidArgument);
        // 첫 오류는 남고, 마지막 오류는 방금 실패한 호출의 것이다.
        CHECK(builder.FirstError().code == connected);
        CHECK(builder.LastError().code == SoundGraphBuildCode::ReservedInputName);
    }

    {
        SoundGraphBuilder builder(allocator);
        const uint32 first = builder.AddNode("Sound.Gain", {}).Value();
        const uint32 second = builder.AddNode("Sound.Gain", {}).Value();
        REQUIRE(builder.Connect(first, 0, second, 0));
        REQUIRE(builder.Connect(second, 0, first, 0));
        REQUIRE(builder.SetOutputFormat(audio::ChannelLayout::Mono));
        REQUIRE(builder.ConnectOutput(0, second, 0));
        SoundGraphBuildError error;
        CHECK(!builder.Build(allocator, error));
        CHECK(error.code == SoundGraphBuildCode::Cycle);
    }

    {
        SoundGraphBuilder builder(allocator);
        (void)builder.AddNode("Sound.Gain", {}).Value();
        SoundGraphBuildError error;
        CHECK(!builder.Build(allocator, error));
        CHECK(error.code == SoundGraphBuildCode::MissingOutput);
    }
}

// 연결하지 않은 출력 채널은 무음이고 다른 채널과 끝은 그대로다.
TEST(SoundGraph_UnconnectedOutputIsSilent) {
    SystemAllocator allocator;
    constexpr uint32 Frames = 100;
    SoundGraphBuilder builder(allocator);
    const uint32 player = builder.AddNode("Sound.ClipPlayer", Settings(1)).Value();
    SoundValue clip = SoundValue::Of(SoundPinType::Clip);
    clip.intValue = static_cast<int32>(builder.AddClip(RampClip(allocator, Frames)).Value());
    REQUIRE(builder.ConnectInput(SoundGraphOnPlayInput, player, 0));
    REQUIRE(builder.SetDefault(player, 2, clip));
    REQUIRE(builder.SetOutputFormat(audio::ChannelLayout::Stereo));
    REQUIRE(builder.ConnectOutput(0, player, 10));
    REQUIRE(builder.ConnectFinished(player, 1));
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    REQUIRE(built);
    CHECK(error.code == SoundGraphBuildCode::None);
    CHECK(built.Value()->OutputSlot(0) != built.Value()->OutputSlot(1));
    UniquePtr<SoundGraphInstance> instance = MakeInstance(built.Value(), allocator);
    instance->RenderBlock();
    bool heard = true;
    bool silent = true;
    for (uint32 frame = 0; frame < Block; ++frame) {
        const float ramp = frame < Frames ? static_cast<float>(frame) * RampStep : 0.0f;
        heard = heard && Near(instance->Output(0)[frame], ramp);
        silent = silent && instance->Output(1)[frame] == 0.0f;
    }

    CHECK(heard && silent);
    CHECK(instance->FinishedFrame() == Frames);
}

// 실행 순서는 깊이·노드 번호 순이고, 사슬의 Audio 칸은 다 쓴 뒤 재사용한다(10개 사슬이 칸 둘로).
TEST(SoundGraph_OrderAndSlotReuse) {
    SystemAllocator allocator;
    SoundGraphBuilder builder(allocator);
    constexpr uint32 Chain = 10;
    uint32 nodes[Chain] = {};
    for (uint32 index = 0; index < Chain; ++index) {
        nodes[index] = builder.AddNode("Sound.Gain", {}).Value();
        if (index > 0) {
            REQUIRE(builder.Connect(nodes[index - 1], 0, nodes[index], 0));
        }
    }

    REQUIRE(builder.SetOutputFormat(audio::ChannelLayout::Mono));
    REQUIRE(builder.ConnectOutput(0, nodes[Chain - 1], 0));
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    REQUIRE(built);
    const SoundGraphProgram& program = *built.Value();
    uint32 audioSlots = 0;
    for (const SoundGraphSlot& slot : program.Slots()) {
        audioSlots += slot.type == SoundPinType::Audio ? 1u : 0u;
    }

    // 무음 입력 칸 하나 + 사슬 출력 칸 둘(번갈아)이다.
    CHECK(audioSlots == 3);
    bool ordered = true;
    for (uint32 index = 0; index < Chain; ++index) {
        ordered = ordered && program.Nodes()[index].sourceNode == index;
    }

    CHECK(ordered);
}

// Clip Player: OnPlay(frame 0)에 clip을 내고, 끝 frame에 OnFinished(그 frame부터 0)다. pitch 12는
// 2배속, loop는 끝에서 처음으로 돌아가며 OnLooped다.
TEST(SoundGraph_ClipPlayer) {
    SystemAllocator allocator;
    constexpr uint32 Frames = 100;
    UniquePtr<SoundGraphInstance> instance =
        MakeInstance(PlayerGraph(allocator, RampClip(allocator, Frames)), allocator);
    instance->RenderBlock();
    bool ramp = true;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        ramp = ramp && Near(instance->Output(0)[frame], static_cast<float>(frame) * RampStep);
    }

    CHECK(ramp);
    CHECK(instance->Output(0)[Frames] == 0.0f);
    CHECK(instance->FinishedFrame() == Frames);
    instance->RenderBlock();
    CHECK(instance->FinishedFrame() == NoSoundSlot);

    UniquePtr<SoundGraphInstance> fast =
        MakeInstance(PlayerGraph(allocator, RampClip(allocator, Frames), 12.0f), allocator);
    fast->RenderBlock();
    CHECK(Near(fast->Output(0)[10], 20.0f * RampStep));
    CHECK(fast->FinishedFrame() == Frames / 2);

    UniquePtr<SoundGraphInstance> looped =
        MakeInstance(PlayerGraph(allocator, RampClip(allocator, Frames), 0.0f, true), allocator);
    looped->RenderBlock();
    CHECK(Near(looped->Output(0)[Frames + 5], 5.0f * RampStep));
    CHECK(looped->FinishedFrame() == NoSoundSlot);
}

// 생성기: 요청 크기와 상관없이 같은 frame 열이고, 끝(EndFrame)은 OnFinished frame이다. Reset 뒤
// 처음부터다.
TEST(SoundGraph_Generator) {
    SystemAllocator allocator;
    constexpr uint32 Frames = 700;
    SoundGraphGenerator generator(
        MakeInstance(PlayerGraph(allocator, RampClip(allocator, Frames)), allocator));
    CHECK(generator.Channels() == 1);
    CHECK(generator.SampleRate() == audio::DefaultMixSampleRate);
    float buffer[100] = {};
    audio::PlanarView view;
    view.channelCount = 1;
    view.channels[0] = buffer;
    bool same = true;
    uint64 at = 0;
    for (uint32 call = 0; call < 9; ++call) {
        view.frameCount = 77 + call;
        generator.Generate(view);
        for (uint32 frame = 0; frame < view.frameCount; ++frame, ++at) {
            const float expected = at < Frames ? static_cast<float>(at) * RampStep : 0.0f;
            same = same && Near(buffer[frame], expected);
        }
    }

    CHECK(same);
    CHECK(generator.EndFrame() == Frames);
    generator.Reset();
    CHECK(generator.EndFrame() == audio::NoGeneratorEndFrame);
    view.frameCount = 10;
    generator.Generate(view);
    CHECK(Near(buffer[5], 5.0f * RampStep));
}

// 파라미터: 값은 다음 블록 시작에 적용된다(Gain ramp — 첫 블록은 지금 값), trigger 파라미터는 다음
// 블록 frame 0, 1, …이다. 타입이 다른 값은 InvalidArgument다.
TEST(SoundGraph_Parameters) {
    SystemAllocator allocator;
    SoundGraphBuilder builder(allocator);
    const uint32 player = builder.AddNode("Sound.ClipPlayer", Settings(1)).Value();
    const uint32 gain = builder.AddNode("Sound.Gain", {}).Value();
    const uint32 clipIndex = builder.AddClip(RampClip(allocator, 2 * Block)).Value();
    SoundValue clipValue = SoundValue::Of(SoundPinType::Clip);
    clipValue.intValue = static_cast<int32>(clipIndex);
    const uint32 fire = builder.AddInput("Fire", SoundPinType::Trigger, {}).Value();
    const uint32 volume =
        builder.AddInput("Volume", SoundPinType::Float, SoundValue::Float(1.0f)).Value();
    REQUIRE(builder.ConnectInput(fire, player, 0));
    REQUIRE(builder.SetDefault(player, 2, clipValue));
    REQUIRE(builder.Connect(player, 10, gain, 0));
    REQUIRE(builder.ConnectInput(volume, gain, 1));
    REQUIRE(builder.SetOutputFormat(audio::ChannelLayout::Mono));
    REQUIRE(builder.ConnectOutput(0, gain, 0));
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    REQUIRE(built);
    CHECK(built.Value()->FindInput("Volume") == volume);
    UniquePtr<SoundGraphInstance> instance = MakeInstance(built.Value(), allocator);
    instance->RenderBlock();
    CHECK(instance->Output(0)[50] == 0.0f);
    REQUIRE(instance->Trigger(fire));
    REQUIRE(instance->SetValue(volume, SoundValue::Float(0.5f)));
    CHECK(instance->SetValue(volume, SoundValue::Int(1)).Error() == ErrorCode::InvalidArgument);
    CHECK(instance->Trigger(volume).Error() == ErrorCode::InvalidArgument);
    instance->RenderBlock();
    // 블록 1: Play는 frame 0, gain은 1 → 0.5 ramp.
    CHECK(Near(instance->Output(0)[0], 0.0f));
    const float expected = 10.0f * RampStep * (1.0f - 0.5f * (10.0f / Block));
    CHECK(Near(instance->Output(0)[10], expected));
    instance->RenderBlock();
    CHECK(Near(instance->Output(0)[10], (Block + 10.0f) * RampStep * 0.5f));
}

// 기본 노드 값(실행 함수를 직접 부른다): dB −6 → 0.501, MIDI 69 → 440 Hz, 반음 12 → 2배,
// BPM 120·4분음표 → 0.5 s, stereo Mixer는 입력마다 이득을 곱해 더한다(첫 블록은 ramp 없음).
TEST(SoundGraph_BasicNodes) {
    const auto unary = [](StringView id, float input) noexcept {
        const SoundNodeType* type = FindSoundNodeType(id);
        float in = input;
        float out = 0.0f;
        void* inputs[] = {&in};
        void* outputs[] = {&out};
        SoundNodeSettings settings;
        SoundNodeEnvironment environment;
        SoundNodeContext context;
        context.inputs = inputs;
        context.outputs = outputs;
        context.settings = &settings;
        context.environment = &environment;
        type->execute(nullptr, context);
        return out;
    };

    CHECK(Near(unary("Sound.DecibelsToLinear", -6.0f), 0.501187f, 1.0e-4f));
    CHECK(Near(unary("Sound.LinearToDecibels", 0.5f), -6.0206f, 1.0e-3f));
    CHECK(Near(unary("Sound.MidiToFrequency", 69.0f), 440.0f, 1.0e-3f));
    CHECK(Near(unary("Sound.FrequencyToMidi", 880.0f), 81.0f, 1.0e-3f));
    CHECK(Near(unary("Sound.SemitoneToRatio", 12.0f), 2.0f));
    CHECK(Near(unary("Sound.RatioToSemitone", 0.5f), -12.0f, 1.0e-4f));

    const SoundNodeType* bpm = FindSoundNodeType("Sound.BpmToSeconds");
    REQUIRE(bpm != nullptr);
    float tempo = 120.0f;
    float multiplier = 1.0f;
    float divisions = 4.0f;
    double seconds = 0.0;
    void* bpmInputs[] = {&tempo, &multiplier, &divisions};
    void* bpmOutputs[] = {&seconds};
    SoundNodeSettings none;
    SoundNodeEnvironment environment;
    SoundNodeContext context;
    context.inputs = bpmInputs;
    context.outputs = bpmOutputs;
    context.settings = &none;
    context.environment = &environment;
    bpm->execute(nullptr, context);
    CHECK(seconds == 0.5);

    const SoundNodeType* mixer = FindSoundNodeType("Sound.Mixer");
    REQUIRE(mixer != nullptr);
    const SoundNodeSettings stereo = Settings(2, 2);
    SoundNodeLayout layout;
    REQUIRE(mixer->describe(stereo, layout));
    CHECK(layout.inputCount == 6 && layout.outputCount == 2);
    float a[Block] = {};
    float b[Block] = {};
    float left[Block] = {};
    float right[Block] = {};
    for (uint32 frame = 0; frame < Block; ++frame) {
        a[frame] = 1.0f;
        b[frame] = 0.25f;
    }

    float gainA = 0.5f;
    float gainB = 2.0f;
    void* mixInputs[] = {a, b, &gainA, b, a, &gainB};
    void* mixOutputs[] = {left, right};
    alignas(16) uint8 state[256] = {};
    REQUIRE(mixer->stateBytes(stereo, environment) <= sizeof(state));
    mixer->init(state, stereo, environment);
    context.inputs = mixInputs;
    context.outputs = mixOutputs;
    context.settings = &stereo;
    mixer->execute(state, context);
    CHECK(Near(left[7], 1.0f * 0.5f + 0.25f * 2.0f));
    CHECK(Near(right[7], 0.25f * 0.5f + 1.0f * 2.0f));
}

// 실시간 계약: 인스턴스는 생성 때만 할당하고 블록 실행·파라미터·Reset·생성기는 할당하지 않는다.
TEST(SoundGraph_RenderDoesNotAllocate) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    SoundGraphGenerator generator(
        MakeInstance(PlayerGraph(allocator, RampClip(allocator, 3 * Block)), allocator));
    const uint64 created = allocator.Attempts();
    float buffer[Block] = {};
    audio::PlanarView view;
    view.channelCount = 1;
    view.frameCount = 100;
    view.channels[0] = buffer;
    for (uint32 call = 0; call < 10; ++call) {
        generator.Generate(view);
    }

    generator.Reset();
    generator.Generate(view);
    CHECK(allocator.Attempts() == created);
}

// 자동 변환(AU10f3 — 3.57.17절): Float·Time → Int는 0 쪽 버림·int32 범위 clamp·NaN 0, → Bool은 0
// 아님, Bool → 수는 1·0. 같은 타입·스칼라 밖 타입 설정은 거부한다.
TEST(SoundGraph_ConvertNode) {
    const SoundNodeType* convert = FindSoundNodeType("Sound.Convert");
    REQUIRE(convert != nullptr);
    SoundNodeLayout layout;
    CHECK(!convert->describe(
        Settings(static_cast<int32>(SoundPinType::Float), static_cast<int32>(SoundPinType::Float)),
        layout));
    CHECK(!convert->describe(
        Settings(static_cast<int32>(SoundPinType::Audio), static_cast<int32>(SoundPinType::Int)),
        layout));
    const auto run = [&](SoundPinType from, SoundPinType to, const void* input,
                         void* output) noexcept {
        const SoundNodeSettings settings =
            Settings(static_cast<int32>(from), static_cast<int32>(to));
        void* inputs[] = {const_cast<void*>(input)};
        void* outputs[] = {output};
        SoundNodeContext context;
        context.inputs = inputs;
        context.outputs = outputs;
        context.settings = &settings;
        convert->execute(nullptr, context);
    };

    const auto floatToInt = [&](float value) noexcept {
        int32 result = 7;
        run(SoundPinType::Float, SoundPinType::Int, &value, &result);
        return result;
    };

    constexpr float Large = 1.0e20f;
    // quiet NaN 비트다.
    constexpr uint32 QuietNanBits = 0x7fc00000u;
    float nan = 0.0f;
    platform::MemoryCopy(&nan, &QuietNanBits, sizeof(nan));
    CHECK(floatToInt(2.7f) == 2);
    CHECK(floatToInt(-2.7f) == -2);
    CHECK(floatToInt(Large) == NumericLimits<int32>::Max());
    CHECK(floatToInt(-Large) == NumericLimits<int32>::Min());
    CHECK(floatToInt(nan) == 0);
    float zero = 0.0f;
    float half = 0.5f;
    bool flag = true;
    run(SoundPinType::Float, SoundPinType::Bool, &zero, &flag);
    CHECK(!flag);
    run(SoundPinType::Float, SoundPinType::Bool, &half, &flag);
    CHECK(flag);
    float fromBool = 0.0f;
    run(SoundPinType::Bool, SoundPinType::Float, &flag, &fromBool);
    CHECK(fromBool == 1.0f);
    const double seconds = 1.5;
    float fromTime = 0.0f;
    run(SoundPinType::Time, SoundPinType::Float, &seconds, &fromTime);
    CHECK(fromTime == 1.5f);
    const int32 three = 3;
    double toTime = 0.0;
    run(SoundPinType::Int, SoundPinType::Time, &three, &toTime);
    CHECK(toTime == 3.0);
}

// clip 없음(AU10f3에서 고친 f2 결함): 연결도 기본값도 없는 Clip 입력은 clip 테이블 0번이 아니라
// clip 없음이라 무음이다. SetDefault는 NoSoundClip을 받는다.
TEST(SoundGraph_UnsetClipIsSilent) {
    SystemAllocator allocator;
    SoundGraphBuilder builder(allocator);
    const uint32 player = builder.AddNode("Sound.ClipPlayer", Settings(1)).Value();
    REQUIRE(builder.AddClip(RampClip(allocator, Block)));
    REQUIRE(builder.ConnectInput(SoundGraphOnPlayInput, player, 0));
    REQUIRE(builder.SetDefault(player, 2, SoundValue::Of(SoundPinType::Clip)));
    REQUIRE(builder.SetOutputFormat(audio::ChannelLayout::Mono));
    REQUIRE(builder.ConnectOutput(0, player, 10));
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    REQUIRE(built);
    UniquePtr<SoundGraphInstance> instance = MakeInstance(built.Value(), allocator);
    instance->RenderBlock();
    instance->RenderBlock();
    bool silent = true;
    for (uint32 frame = 0; frame < Block; ++frame) {
        silent = silent && instance->Output(0)[frame] == 0.0f;
    }

    CHECK(silent);
    SoundValue outOfTable = SoundValue::Of(SoundPinType::Clip);
    outOfTable.intValue = 1;
    SoundGraphBuilder other(allocator);
    const uint32 second = other.AddNode("Sound.ClipPlayer", Settings(1)).Value();
    CHECK(other.SetDefault(second, 2, outOfTable).Error() == ErrorCode::InvalidArgument);
}

} // namespace sound_graph_runtime_tests_file
