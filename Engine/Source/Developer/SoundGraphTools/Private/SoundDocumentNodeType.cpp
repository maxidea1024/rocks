#include <SoundGraphTools/SoundDocumentNodeType.h>

// SoundGraph 문서 노드 종류 표다(Docs/Design/AudioSystem 3.57.17절).
namespace rocks::soundgraph {

namespace {

constexpr StringView CategoryGraph = "Graph";
constexpr StringView CategoryInputs = "Inputs";
constexpr StringView CategoryOutputs = "Outputs";
constexpr StringView CategoryConstants = "Constants";
constexpr StringView CategoryMath = "Math";
constexpr StringView CategoryMix = "Mix";
constexpr StringView CategoryConversions = "Conversions";
constexpr StringView CategoryGenerators = "Generators";
constexpr StringView CategoryTriggers = "Triggers";
constexpr StringView CategoryValues = "Values";
constexpr StringView CategoryFilters = "Filters";
constexpr StringView CategorySpatial = "Spatialization";
constexpr StringView CategoryEnvelopes = "Envelopes";
constexpr StringView CategoryDelays = "Delays";
constexpr StringView CategoryDynamics = "Dynamics";
constexpr StringView CategoryReverbs = "Reverbs";
constexpr StringView CategoryMusic = "Music";
constexpr StringView CategoryVariables = "Variables";
constexpr StringView CategoryArrays = "Array";
constexpr StringView CategoryDebug = "Debug";
constexpr StringView CategoryTransmission = "Transmission";
constexpr StringView CategoryModulation = "Modulation";
constexpr StringView CategoryWaveTables = "WaveTables";
// 모듈레이션 노드 칸 번호의 "없음"이다(3.57.44절 f7c).
constexpr int32 NoModulationSlot = -1;
constexpr StringView CategoryExternalIo = "External IO";

// Mixer 설정의 채널 수(mono 1, stereo 2)다.
constexpr int32 MixerMono = 1;
constexpr int32 MixerStereo = 2;

constexpr SoundNodeSettings DocumentSettings(int32 first, int32 second) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = first;
    settings.ints[1] = second;
    return settings;
}

constexpr SoundNodeSettings DocumentSettings3(int32 first, int32 second, int32 third) noexcept {
    SoundNodeSettings settings = DocumentSettings(first, second);
    settings.ints[2] = third;
    return settings;
}

constexpr SoundDocumentNodeType RuntimeType(StringView type, StringView runtimeId,
                                            SoundNodeSettings settings, StringView displayName,
                                            StringView category) noexcept {
    SoundDocumentNodeType result;
    result.type = type;
    result.role = SoundDocumentRole::Runtime;
    result.runtimeId = runtimeId;
    result.settings = settings;
    result.displayName = displayName;
    result.category = category;
    return result;
}

// 신호 버스 Read·Write 변형이다(3.57.44절 f7d — ints[0] 채널, ints[1] 버스 칸, Write는 sink).
constexpr SoundDocumentNodeType SignalBusType(StringView type, StringView runtimeId, int32 channels,
                                              StringView displayName) noexcept {
    SoundDocumentNodeType result =
        RuntimeType(type, runtimeId, DocumentSettings(channels, NoModulationSlot), displayName,
                    CategoryExternalIo);
    result.properties = SoundDocumentProperties::SignalBus;
    result.sink = runtimeId == "Sound.SignalBusWrite";
    return result;
}

// Send·Receive 변형이다(3.57.44절 f7b — 런타임 Sound.Send·Sound.Receive, ints[0] 형식, 속성 주소).
constexpr SoundDocumentNodeType TransmitType(StringView type, StringView runtimeId,
                                             SoundPinType valueType,
                                             StringView displayName) noexcept {
    SoundDocumentNodeType result =
        RuntimeType(type, runtimeId, DocumentSettings(static_cast<int32>(valueType), 0),
                    displayName, CategoryTransmission);
    result.properties = SoundDocumentProperties::Transmit;
    result.sink = runtimeId == "Sound.Send";
    return result;
}

// 에디터 전용 Debug Log 변형이다(3.57.44절 f7a2 — 런타임 Sound.DebugLog, ints[0] 형식).
constexpr SoundDocumentNodeType DebugLogType(StringView type, SoundPinType valueType,
                                             StringView displayName) noexcept {
    SoundDocumentNodeType result =
        RuntimeType(type, "Sound.DebugLog", DocumentSettings(static_cast<int32>(valueType), 0),
                    displayName, CategoryDebug);
    result.editorOnly = true;
    result.sink = true;
    return result;
}

// 에디터 전용 Wave Writer 변형이다(3.57.44절 f7f — 런타임 Sound.WaveWriter, ints[0] 채널, sink).
constexpr SoundDocumentNodeType WaveWriterType(StringView type, int32 channels,
                                               StringView displayName) noexcept {
    SoundDocumentNodeType result =
        RuntimeType(type, "Sound.WaveWriter", DocumentSettings(channels, NoModulationSlot),
                    displayName, CategoryExternalIo);
    result.editorOnly = true;
    result.sink = true;
    return result;
}

constexpr SoundDocumentNodeType RoleType(StringView type, SoundDocumentRole role,
                                         SoundPinType valueType, StringView displayName,
                                         StringView category) noexcept {
    SoundDocumentNodeType result;
    result.type = type;
    result.role = role;
    result.valueType = valueType;
    result.displayName = displayName;
    result.category = category;
    return result;
}

// 상수다(런타임 노드 없음 — 받는 핀 기본값, 3.57.29절).
constexpr SoundDocumentNodeType ConstantType(StringView type, SoundPinType valueType,
                                             StringView displayName) noexcept {
    return RoleType(type, SoundDocumentRole::Constant, valueType, displayName, CategoryConstants);
}

constexpr SoundDocumentNodeType OutputType(StringView type, audio::ChannelLayout format,
                                           StringView displayName) noexcept {
    SoundDocumentNodeType result = RoleType(type, SoundDocumentRole::Output, SoundPinType::Audio,
                                            displayName, CategoryOutputs);
    result.format = format;
    return result;
}

// Patch 전용 interface 노드다(3.57.46절).
constexpr SoundDocumentNodeType PatchOnlyType(StringView type, SoundDocumentRole role,
                                              SoundPinType valueType, StringView displayName,
                                              StringView category) noexcept {
    SoundDocumentNodeType result = RoleType(type, role, valueType, displayName, category);
    result.patchOnly = true;
    return result;
}

constexpr SoundDocumentNodeType InputFormatType(StringView type, audio::ChannelLayout format,
                                                StringView displayName) noexcept {
    SoundDocumentNodeType result = PatchOnlyType(type, SoundDocumentRole::InputFormat,
                                                 SoundPinType::Audio, displayName, CategoryInputs);
    result.format = format;
    return result;
}

constexpr SoundDocumentNodeType ConvertType(StringView type, SoundPinType from, SoundPinType to,
                                            StringView displayName) noexcept {
    return RuntimeType(type, SoundConvertRuntimeId,
                       DocumentSettings(static_cast<int32>(from), static_cast<int32>(to)),
                       displayName, CategoryConversions);
}

constexpr SoundDocumentNodeType MixerType(StringView type, int32 inputs, int32 channels,
                                          StringView displayName) noexcept {
    return RuntimeType(type, "Sound.Mixer", DocumentSettings(inputs, channels), displayName,
                       CategoryMix);
}

// Clip Player다(설정 ints[0] = 채널 수, ints[1] = 속성의 Maintain Audio Sync — 기본 0).
constexpr SoundDocumentNodeType PlayerType(StringView type, audio::ChannelLayout format,
                                           StringView displayName) noexcept {
    SoundDocumentNodeType result =
        RuntimeType(type, "Sound.ClipPlayer",
                    DocumentSettings(static_cast<int32>(audio::ChannelCount(format)), 0),
                    displayName, CategoryGenerators);
    result.properties = SoundDocumentProperties::ClipPlayer;
    return result;
}

constexpr SoundNodeSettings NoSettings{};

// Random Get 노드다(설정 ints[0] = 배열 타입, ints[1] = 속성의 공유 범위 — 기본
// SameNodeInComposition).
constexpr SoundDocumentNodeType ArrayRandomType(StringView type, SoundPinType arrayType,
                                                StringView displayName) noexcept {
    SoundDocumentNodeType result =
        RuntimeType(type, "Sound.ArrayRandomGet",
                    DocumentSettings(static_cast<int32>(arrayType), 1), displayName, "Array");
    result.properties = SoundDocumentProperties::ArrayRandom;
    return result;
}

// Super Oscillator 노드다(설정 ints[0] voice 수·ints[1] 모양은 속성, ints[2] stereo).
constexpr SoundDocumentNodeType SuperOscillatorType(StringView type, int32 stereo,
                                                    StringView displayName) noexcept {
    SoundDocumentNodeType result = RuntimeType(
        type, "Sound.SuperOscillator", DocumentSettings3(3, 0, stereo), displayName, "Generators");
    result.properties = SoundDocumentProperties::SuperOscillator;
    return result;
}

// Delay 노드다(설정 ints[0] = Delay Time 타입, floats[0] = 속성의 최대 지연).
constexpr SoundDocumentNodeType DelayType(StringView type, SoundPinType timeType,
                                          StringView displayName) noexcept {
    SoundDocumentNodeType result =
        RuntimeType(type, "Sound.Delay", DocumentSettings(static_cast<int32>(timeType), 0),
                    displayName, CategoryDelays);
    result.properties = SoundDocumentProperties::Delay;
    return result;
}

// 속성 struct가 있는 Runtime 종류다(3.57.40절 — Stereo Delay·Grain Delay 최대 지연).
constexpr SoundDocumentNodeType WithProperties(SoundDocumentNodeType type,
                                               SoundDocumentProperties properties) noexcept {
    type.properties = properties;
    return type;
}

// 자동 변환 14쌍이다(UE TAutoConverterNode — bool·int32·float와 Time 사이, Float ↔ Audio).
constexpr SoundDocumentNodeType ConvertTypes[] = {
    ConvertType("Sound.Convert.FloatToInt", SoundPinType::Float, SoundPinType::Int, "Float To Int"),
    ConvertType("Sound.Convert.FloatToBool", SoundPinType::Float, SoundPinType::Bool,
                "Float To Bool"),
    ConvertType("Sound.Convert.FloatToTime", SoundPinType::Float, SoundPinType::Time,
                "Float To Time"),
    ConvertType("Sound.Convert.IntToFloat", SoundPinType::Int, SoundPinType::Float, "Int To Float"),
    ConvertType("Sound.Convert.IntToBool", SoundPinType::Int, SoundPinType::Bool, "Int To Bool"),
    ConvertType("Sound.Convert.IntToTime", SoundPinType::Int, SoundPinType::Time, "Int To Time"),
    ConvertType("Sound.Convert.BoolToFloat", SoundPinType::Bool, SoundPinType::Float,
                "Bool To Float"),
    ConvertType("Sound.Convert.BoolToInt", SoundPinType::Bool, SoundPinType::Int, "Bool To Int"),
    ConvertType("Sound.Convert.BoolToTime", SoundPinType::Bool, SoundPinType::Time, "Bool To Time"),
    ConvertType("Sound.Convert.TimeToFloat", SoundPinType::Time, SoundPinType::Float,
                "Time To Float"),
    ConvertType("Sound.Convert.TimeToInt", SoundPinType::Time, SoundPinType::Int, "Time To Int"),
    ConvertType("Sound.Convert.TimeToBool", SoundPinType::Time, SoundPinType::Bool, "Time To Bool"),
    ConvertType("Sound.Convert.FloatToAudio", SoundPinType::Float, SoundPinType::Audio,
                "Float To Audio"),
    ConvertType("Sound.Convert.AudioToFloat", SoundPinType::Audio, SoundPinType::Float,
                "Audio To Float"),
};

constexpr SoundDocumentNodeType DocumentTypes[] = {
    // 그래프 인터페이스
    RoleType("Sound.OnPlay", SoundDocumentRole::OnPlay, SoundPinType::Trigger, "On Play",
             CategoryGraph),
    RoleType("Sound.StartTime", SoundDocumentRole::StartTime, SoundPinType::Time, "Start Time",
             CategoryGraph),
    RoleType("Sound.Input.Float", SoundDocumentRole::Input, SoundPinType::Float, "Float Input",
             CategoryInputs),
    // 이름 붙은 값 출력(3.57.44절 f7a1)
    RoleType("Sound.ValueOutput.Float", SoundDocumentRole::ValueOutput, SoundPinType::Float,
             "Float Output", CategoryOutputs),
    RoleType("Sound.ValueOutput.Int", SoundDocumentRole::ValueOutput, SoundPinType::Int,
             "Int Output", CategoryOutputs),
    RoleType("Sound.ValueOutput.Bool", SoundDocumentRole::ValueOutput, SoundPinType::Bool,
             "Bool Output", CategoryOutputs),
    RoleType("Sound.ValueOutput.Time", SoundDocumentRole::ValueOutput, SoundPinType::Time,
             "Time Output", CategoryOutputs),
    RoleType("Sound.ValueOutput.Trigger", SoundDocumentRole::ValueOutput, SoundPinType::Trigger,
             "Trigger Output", CategoryOutputs),
    RoleType("Sound.ValueOutput.String", SoundDocumentRole::ValueOutput, SoundPinType::String,
             "String Output", CategoryOutputs),
    RoleType("Sound.Input.Int", SoundDocumentRole::Input, SoundPinType::Int, "Int Input",
             CategoryInputs),
    RoleType("Sound.Input.Bool", SoundDocumentRole::Input, SoundPinType::Bool, "Bool Input",
             CategoryInputs),
    RoleType("Sound.Input.Time", SoundDocumentRole::Input, SoundPinType::Time, "Time Input",
             CategoryInputs),
    RoleType("Sound.Input.Trigger", SoundDocumentRole::Input, SoundPinType::Trigger,
             "Trigger Input", CategoryInputs),
    RoleType("Sound.Input.Clip", SoundDocumentRole::Input, SoundPinType::Clip, "Clip Input",
             CategoryInputs),
    RoleType("Sound.Input.String", SoundDocumentRole::Input, SoundPinType::String, "String Input",
             CategoryInputs),
    RoleType("Sound.Input.FloatArray", SoundDocumentRole::Input, SoundPinType::FloatArray,
             "Float Array Input", CategoryInputs),
    RoleType("Sound.Input.IntArray", SoundDocumentRole::Input, SoundPinType::IntArray,
             "Int Array Input", CategoryInputs),
    RoleType("Sound.Input.BoolArray", SoundDocumentRole::Input, SoundPinType::BoolArray,
             "Bool Array Input", CategoryInputs),
    RoleType("Sound.Input.TimeArray", SoundDocumentRole::Input, SoundPinType::TimeArray,
             "Time Array Input", CategoryInputs),
    RoleType("Sound.Input.ClipArray", SoundDocumentRole::Input, SoundPinType::ClipArray,
             "Clip Array Input", CategoryInputs),
    RoleType("Sound.Input.StringArray", SoundDocumentRole::Input, SoundPinType::StringArray,
             "String Array Input", CategoryInputs),
    RoleType("Sound.Input.WaveTable", SoundDocumentRole::Input, SoundPinType::WaveTable,
             "WaveTable Input", CategoryInputs),
    RoleType("Sound.Input.WaveTableBank", SoundDocumentRole::Input, SoundPinType::WaveTableBank,
             "WaveTable Bank Input", CategoryInputs),
    RoleType("Sound.Input.WaveTableBankArray", SoundDocumentRole::Input,
             SoundPinType::WaveTableBankArray, "WaveTable Bank Array Input", CategoryInputs),
    OutputType("Sound.Output.Mono", audio::ChannelLayout::Mono, "Mono Output"),
    OutputType("Sound.Output.Stereo", audio::ChannelLayout::Stereo, "Stereo Output"),
    OutputType("Sound.Output.Quad", audio::ChannelLayout::Quad, "Quad Output"),
    OutputType("Sound.Output.Surround51", audio::ChannelLayout::Surround51, "5.1 Output"),
    OutputType("Sound.Output.Surround71", audio::ChannelLayout::Surround71, "7.1 Output"),
    // Patch(하위 그래프 — 3.57.46절)
    RoleType(SoundPatchNodeTypeName, SoundDocumentRole::Patch, SoundPinType::Audio, "Patch",
             CategoryGraph),
    PatchOnlyType("Sound.Input.Audio", SoundDocumentRole::Input, SoundPinType::Audio, "Audio Input",
                  CategoryInputs),
    InputFormatType("Sound.InputFormat.Mono", audio::ChannelLayout::Mono, "Mono Input Format"),
    InputFormatType("Sound.InputFormat.Stereo", audio::ChannelLayout::Stereo,
                    "Stereo Input Format"),
    InputFormatType("Sound.InputFormat.Quad", audio::ChannelLayout::Quad, "Quad Input Format"),
    InputFormatType("Sound.InputFormat.Surround51", audio::ChannelLayout::Surround51,
                    "5.1 Input Format"),
    InputFormatType("Sound.InputFormat.Surround71", audio::ChannelLayout::Surround71,
                    "7.1 Input Format"),
    PatchOnlyType("Sound.ValueOutput.Audio", SoundDocumentRole::ValueOutput, SoundPinType::Audio,
                  "Audio Output", CategoryOutputs),
    PatchOnlyType("Sound.ValueOutput.Clip", SoundDocumentRole::ValueOutput, SoundPinType::Clip,
                  "Clip Output", CategoryOutputs),
    PatchOnlyType("Sound.ValueOutput.FloatArray", SoundDocumentRole::ValueOutput,
                  SoundPinType::FloatArray, "Float Array Output", CategoryOutputs),
    PatchOnlyType("Sound.ValueOutput.IntArray", SoundDocumentRole::ValueOutput,
                  SoundPinType::IntArray, "Int Array Output", CategoryOutputs),
    PatchOnlyType("Sound.ValueOutput.BoolArray", SoundDocumentRole::ValueOutput,
                  SoundPinType::BoolArray, "Bool Array Output", CategoryOutputs),
    PatchOnlyType("Sound.ValueOutput.TimeArray", SoundDocumentRole::ValueOutput,
                  SoundPinType::TimeArray, "Time Array Output", CategoryOutputs),
    PatchOnlyType("Sound.ValueOutput.ClipArray", SoundDocumentRole::ValueOutput,
                  SoundPinType::ClipArray, "Clip Array Output", CategoryOutputs),
    PatchOnlyType("Sound.ValueOutput.StringArray", SoundDocumentRole::ValueOutput,
                  SoundPinType::StringArray, "String Array Output", CategoryOutputs),
    PatchOnlyType("Sound.ValueOutput.WaveTable", SoundDocumentRole::ValueOutput,
                  SoundPinType::WaveTable, "WaveTable Output", CategoryOutputs),
    PatchOnlyType("Sound.ValueOutput.WaveTableBank", SoundDocumentRole::ValueOutput,
                  SoundPinType::WaveTableBank, "WaveTable Bank Output", CategoryOutputs),
    PatchOnlyType("Sound.ValueOutput.WaveTableBankArray", SoundDocumentRole::ValueOutput,
                  SoundPinType::WaveTableBankArray, "WaveTable Bank Array Output", CategoryOutputs),
    // 상수
    ConstantType("Sound.Constant.Float", SoundPinType::Float, "Float"),
    ConstantType("Sound.Constant.Int", SoundPinType::Int, "Int"),
    ConstantType("Sound.Constant.Bool", SoundPinType::Bool, "Bool"),
    ConstantType("Sound.Constant.Time", SoundPinType::Time, "Time"),
    ConstantType("Sound.Constant.Clip", SoundPinType::Clip, "Clip"),
    ConstantType("Sound.Constant.String", SoundPinType::String, "String"),
    ConstantType("Sound.Constant.FloatArray", SoundPinType::FloatArray, "Float Array"),
    ConstantType("Sound.Constant.IntArray", SoundPinType::IntArray, "Int Array"),
    ConstantType("Sound.Constant.BoolArray", SoundPinType::BoolArray, "Bool Array"),
    ConstantType("Sound.Constant.TimeArray", SoundPinType::TimeArray, "Time Array"),
    ConstantType("Sound.Constant.ClipArray", SoundPinType::ClipArray, "Clip Array"),
    ConstantType("Sound.Constant.StringArray", SoundPinType::StringArray, "String Array"),
    ConstantType("Sound.Constant.WaveTableBank", SoundPinType::WaveTableBank, "WaveTable Bank"),
    ConstantType("Sound.Constant.WaveTableBankArray", SoundPinType::WaveTableBankArray,
                 "WaveTable Bank Array"),
    // 산술·변환
    RuntimeType("Sound.Add.Audio", "Sound.Add.Audio", NoSettings, "Add (Audio)", CategoryMath),
    RuntimeType("Sound.Multiply.Audio", "Sound.Multiply.Audio", NoSettings, "Multiply (Audio)",
                CategoryMath),
    RuntimeType("Sound.Gain", "Sound.Gain", NoSettings, "Gain", CategoryMath),
    RuntimeType("Sound.Add.Float", "Sound.Add.Float", NoSettings, "Add (Float)", CategoryMath),
    RuntimeType("Sound.Multiply.Float", "Sound.Multiply.Float", NoSettings, "Multiply (Float)",
                CategoryMath),
    RuntimeType("Sound.DecibelsToLinear", "Sound.DecibelsToLinear", NoSettings,
                "Decibels To Linear Gain", CategoryConversions),
    RuntimeType("Sound.LinearToDecibels", "Sound.LinearToDecibels", NoSettings,
                "Linear Gain To Decibels", CategoryConversions),
    RuntimeType("Sound.SemitoneToRatio", "Sound.SemitoneToRatio", NoSettings,
                "Semitone To Frequency Multiplier", CategoryConversions),
    RuntimeType("Sound.RatioToSemitone", "Sound.RatioToSemitone", NoSettings,
                "Frequency Multiplier To Semitone", CategoryConversions),
    RuntimeType("Sound.MidiToFrequency", "Sound.MidiToFrequency", NoSettings,
                "MIDI To Frequency (Float)", CategoryConversions),
    // f6f: Int 입력 변형(3.57.43절)
    RuntimeType("Sound.MidiToFrequency.Int", "Sound.MidiToFrequency", DocumentSettings(1, 0),
                "MIDI To Frequency (Int32)", CategoryConversions),
    RuntimeType("Sound.FrequencyToMidi", "Sound.FrequencyToMidi", NoSettings, "Frequency To MIDI",
                CategoryConversions),
    RuntimeType("Sound.BpmToSeconds", "Sound.BpmToSeconds", NoSettings, "BPM To Seconds",
                CategoryConversions),
    // Mixer(UE Mono·Stereo Mixer 2–8)
    MixerType("Sound.Mixer.Mono2", 2, MixerMono, "Mono Mixer (2)"),
    MixerType("Sound.Mixer.Mono3", 3, MixerMono, "Mono Mixer (3)"),
    MixerType("Sound.Mixer.Mono4", 4, MixerMono, "Mono Mixer (4)"),
    MixerType("Sound.Mixer.Mono5", 5, MixerMono, "Mono Mixer (5)"),
    MixerType("Sound.Mixer.Mono6", 6, MixerMono, "Mono Mixer (6)"),
    MixerType("Sound.Mixer.Mono7", 7, MixerMono, "Mono Mixer (7)"),
    MixerType("Sound.Mixer.Mono8", 8, MixerMono, "Mono Mixer (8)"),
    MixerType("Sound.Mixer.Stereo2", 2, MixerStereo, "Stereo Mixer (2)"),
    MixerType("Sound.Mixer.Stereo3", 3, MixerStereo, "Stereo Mixer (3)"),
    MixerType("Sound.Mixer.Stereo4", 4, MixerStereo, "Stereo Mixer (4)"),
    MixerType("Sound.Mixer.Stereo5", 5, MixerStereo, "Stereo Mixer (5)"),
    MixerType("Sound.Mixer.Stereo6", 6, MixerStereo, "Stereo Mixer (6)"),
    MixerType("Sound.Mixer.Stereo7", 7, MixerStereo, "Stereo Mixer (7)"),
    MixerType("Sound.Mixer.Stereo8", 8, MixerStereo, "Stereo Mixer (8)"),
    // Clip Player(UE Wave Player 다섯 형식)
    RuntimeType("Sound.ClipInfo", "Sound.ClipInfo", NoSettings, "Clip Info", CategoryGenerators),
    PlayerType("Sound.ClipPlayer.Mono", audio::ChannelLayout::Mono, "Clip Player (Mono)"),
    PlayerType("Sound.ClipPlayer.Stereo", audio::ChannelLayout::Stereo, "Clip Player (Stereo)"),
    PlayerType("Sound.ClipPlayer.Quad", audio::ChannelLayout::Quad, "Clip Player (Quad)"),
    PlayerType("Sound.ClipPlayer.Surround51", audio::ChannelLayout::Surround51,
               "Clip Player (5.1)"),
    PlayerType("Sound.ClipPlayer.Surround71", audio::ChannelLayout::Surround71,
               "Clip Player (7.1)"),
    // f5a trigger·값(UE 등록 변형 그대로 — 3.57.24절)
    RuntimeType("Sound.TriggerAccumulate.1", "Sound.TriggerAccumulate", DocumentSettings(1, 0),
                "Trigger Accumulate (1)", CategoryTriggers),
    RuntimeType("Sound.TriggerAccumulate.2", "Sound.TriggerAccumulate", DocumentSettings(2, 0),
                "Trigger Accumulate (2)", CategoryTriggers),
    RuntimeType("Sound.TriggerAccumulate.3", "Sound.TriggerAccumulate", DocumentSettings(3, 0),
                "Trigger Accumulate (3)", CategoryTriggers),
    RuntimeType("Sound.TriggerAccumulate.4", "Sound.TriggerAccumulate", DocumentSettings(4, 0),
                "Trigger Accumulate (4)", CategoryTriggers),
    RuntimeType("Sound.TriggerAccumulate.5", "Sound.TriggerAccumulate", DocumentSettings(5, 0),
                "Trigger Accumulate (5)", CategoryTriggers),
    RuntimeType("Sound.TriggerAccumulate.6", "Sound.TriggerAccumulate", DocumentSettings(6, 0),
                "Trigger Accumulate (6)", CategoryTriggers),
    RuntimeType("Sound.TriggerAccumulate.7", "Sound.TriggerAccumulate", DocumentSettings(7, 0),
                "Trigger Accumulate (7)", CategoryTriggers),
    RuntimeType("Sound.TriggerAccumulate.8", "Sound.TriggerAccumulate", DocumentSettings(8, 0),
                "Trigger Accumulate (8)", CategoryTriggers),
    RuntimeType("Sound.TriggerAny.2", "Sound.TriggerAny", DocumentSettings(2, 0), "Trigger Any (2)",
                CategoryTriggers),
    RuntimeType("Sound.TriggerAny.3", "Sound.TriggerAny", DocumentSettings(3, 0), "Trigger Any (3)",
                CategoryTriggers),
    RuntimeType("Sound.TriggerAny.4", "Sound.TriggerAny", DocumentSettings(4, 0), "Trigger Any (4)",
                CategoryTriggers),
    RuntimeType("Sound.TriggerAny.5", "Sound.TriggerAny", DocumentSettings(5, 0), "Trigger Any (5)",
                CategoryTriggers),
    RuntimeType("Sound.TriggerAny.6", "Sound.TriggerAny", DocumentSettings(6, 0), "Trigger Any (6)",
                CategoryTriggers),
    RuntimeType("Sound.TriggerAny.7", "Sound.TriggerAny", DocumentSettings(7, 0), "Trigger Any (7)",
                CategoryTriggers),
    RuntimeType("Sound.TriggerAny.8", "Sound.TriggerAny", DocumentSettings(8, 0), "Trigger Any (8)",
                CategoryTriggers),
    RuntimeType("Sound.TriggerChance", "Sound.TriggerChance", DocumentSettings(0, 0),
                "Trigger Chance", CategoryTriggers),
    RuntimeType("Sound.TriggerCompare.Bool", "Sound.TriggerCompare",
                DocumentSettings(static_cast<int32>(SoundPinType::Bool), 0),
                "Trigger Compare (Bool)", CategoryTriggers),
    RuntimeType("Sound.TriggerCompare.Float", "Sound.TriggerCompare",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0),
                "Trigger Compare (Float)", CategoryTriggers),
    RuntimeType("Sound.TriggerCompare.Int", "Sound.TriggerCompare",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 0), "Trigger Compare (Int)",
                CategoryTriggers),
    RuntimeType("Sound.TriggerControl", "Sound.TriggerControl", DocumentSettings(0, 0),
                "Trigger Control", CategoryTriggers),
    RuntimeType("Sound.TriggerCounter", "Sound.TriggerCounter", DocumentSettings(0, 0),
                "Trigger Counter", CategoryTriggers),
    RuntimeType("Sound.TriggerDelay", "Sound.TriggerDelay", DocumentSettings(0, 0), "Trigger Delay",
                CategoryTriggers),
    RuntimeType("Sound.TriggerOnce", "Sound.TriggerOnce", DocumentSettings(0, 0), "Trigger Once",
                CategoryTriggers),
    RuntimeType("Sound.TriggerPipe", "Sound.TriggerPipe", DocumentSettings(0, 0), "Trigger Pipe",
                CategoryTriggers),
    RuntimeType("Sound.TriggerRepeat", "Sound.TriggerRepeat", DocumentSettings(0, 0),
                "Trigger Repeat", CategoryTriggers),
    RuntimeType("Sound.TriggerToggle", "Sound.TriggerToggle", DocumentSettings(0, 0),
                "Trigger Toggle", CategoryTriggers),
    RuntimeType("Sound.TriggerOnNan", "Sound.TriggerOnNan", DocumentSettings(0, 0),
                "Trigger On NaN", CategoryTriggers),
    RuntimeType("Sound.TriggerOnThreshold.Audio", "Sound.TriggerOnThreshold",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 0),
                "Trigger On Threshold (Audio)", CategoryTriggers),
    RuntimeType("Sound.TriggerOnThreshold.Float", "Sound.TriggerOnThreshold",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0),
                "Trigger On Threshold (Float)", CategoryTriggers),
    RuntimeType("Sound.TriggerOnThreshold.Int", "Sound.TriggerOnThreshold",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 0),
                "Trigger On Threshold (Int)", CategoryTriggers),
    RuntimeType("Sound.TriggerOnValueChange.Bool", "Sound.TriggerOnValueChange",
                DocumentSettings(static_cast<int32>(SoundPinType::Bool), 0),
                "Trigger On Value Change (Bool)", CategoryTriggers),
    RuntimeType("Sound.TriggerOnValueChange.Float", "Sound.TriggerOnValueChange",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0),
                "Trigger On Value Change (Float)", CategoryTriggers),
    RuntimeType("Sound.TriggerOnValueChange.Int", "Sound.TriggerOnValueChange",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 0),
                "Trigger On Value Change (Int)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Int2", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 2),
                "Trigger Route (Int, 2)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Int3", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 3),
                "Trigger Route (Int, 3)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Int4", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 4),
                "Trigger Route (Int, 4)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Int5", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 5),
                "Trigger Route (Int, 5)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Int6", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 6),
                "Trigger Route (Int, 6)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Int7", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 7),
                "Trigger Route (Int, 7)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Int8", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 8),
                "Trigger Route (Int, 8)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Float2", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 2),
                "Trigger Route (Float, 2)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Float3", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 3),
                "Trigger Route (Float, 3)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Float4", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 4),
                "Trigger Route (Float, 4)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Float5", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 5),
                "Trigger Route (Float, 5)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Float6", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 6),
                "Trigger Route (Float, 6)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Float7", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 7),
                "Trigger Route (Float, 7)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Float8", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 8),
                "Trigger Route (Float, 8)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Time2", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Time), 2),
                "Trigger Route (Time, 2)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Time3", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Time), 3),
                "Trigger Route (Time, 3)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Time4", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Time), 4),
                "Trigger Route (Time, 4)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Time5", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Time), 5),
                "Trigger Route (Time, 5)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Time6", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Time), 6),
                "Trigger Route (Time, 6)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Time7", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Time), 7),
                "Trigger Route (Time, 7)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Time8", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Time), 8),
                "Trigger Route (Time, 8)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Bool2", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Bool), 2),
                "Trigger Route (Bool, 2)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Bool3", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Bool), 3),
                "Trigger Route (Bool, 3)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Bool4", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Bool), 4),
                "Trigger Route (Bool, 4)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Bool5", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Bool), 5),
                "Trigger Route (Bool, 5)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Bool6", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Bool), 6),
                "Trigger Route (Bool, 6)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Bool7", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Bool), 7),
                "Trigger Route (Bool, 7)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Bool8", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Bool), 8),
                "Trigger Route (Bool, 8)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Audio2", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 2),
                "Trigger Route (Audio, 2)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Audio3", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 3),
                "Trigger Route (Audio, 3)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Audio4", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 4),
                "Trigger Route (Audio, 4)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Audio5", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 5),
                "Trigger Route (Audio, 5)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Audio6", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 6),
                "Trigger Route (Audio, 6)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Audio7", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 7),
                "Trigger Route (Audio, 7)", CategoryTriggers),
    RuntimeType("Sound.TriggerRoute.Audio8", "Sound.TriggerRoute",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 8),
                "Trigger Route (Audio, 8)", CategoryTriggers),
    RuntimeType("Sound.TriggerSelect.2", "Sound.TriggerSelect", DocumentSettings(2, 0),
                "Trigger Select (2)", CategoryTriggers),
    RuntimeType("Sound.TriggerSelect.3", "Sound.TriggerSelect", DocumentSettings(3, 0),
                "Trigger Select (3)", CategoryTriggers),
    RuntimeType("Sound.TriggerSelect.4", "Sound.TriggerSelect", DocumentSettings(4, 0),
                "Trigger Select (4)", CategoryTriggers),
    RuntimeType("Sound.TriggerSelect.5", "Sound.TriggerSelect", DocumentSettings(5, 0),
                "Trigger Select (5)", CategoryTriggers),
    RuntimeType("Sound.TriggerSelect.6", "Sound.TriggerSelect", DocumentSettings(6, 0),
                "Trigger Select (6)", CategoryTriggers),
    RuntimeType("Sound.TriggerSelect.7", "Sound.TriggerSelect", DocumentSettings(7, 0),
                "Trigger Select (7)", CategoryTriggers),
    RuntimeType("Sound.TriggerSelect.8", "Sound.TriggerSelect", DocumentSettings(8, 0),
                "Trigger Select (8)", CategoryTriggers),
    RuntimeType("Sound.TriggerSequence.2", "Sound.TriggerSequence", DocumentSettings(2, 0),
                "Trigger Sequence (2)", CategoryTriggers),
    RuntimeType("Sound.TriggerSequence.3", "Sound.TriggerSequence", DocumentSettings(3, 0),
                "Trigger Sequence (3)", CategoryTriggers),
    RuntimeType("Sound.TriggerSequence.4", "Sound.TriggerSequence", DocumentSettings(4, 0),
                "Trigger Sequence (4)", CategoryTriggers),
    RuntimeType("Sound.TriggerSequence.5", "Sound.TriggerSequence", DocumentSettings(5, 0),
                "Trigger Sequence (5)", CategoryTriggers),
    RuntimeType("Sound.TriggerSequence.6", "Sound.TriggerSequence", DocumentSettings(6, 0),
                "Trigger Sequence (6)", CategoryTriggers),
    RuntimeType("Sound.TriggerSequence.7", "Sound.TriggerSequence", DocumentSettings(7, 0),
                "Trigger Sequence (7)", CategoryTriggers),
    RuntimeType("Sound.TriggerSequence.8", "Sound.TriggerSequence", DocumentSettings(8, 0),
                "Trigger Sequence (8)", CategoryTriggers),
    RuntimeType("Sound.Value.Bool", "Sound.Value",
                DocumentSettings(static_cast<int32>(SoundPinType::Bool), 0), "Value (Bool)",
                CategoryValues),
    RuntimeType("Sound.Value.Float", "Sound.Value",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0), "Value (Float)",
                CategoryValues),
    RuntimeType("Sound.Value.Int", "Sound.Value",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 0), "Value (Int)",
                CategoryValues),
    RuntimeType("Sound.Value.String", "Sound.Value",
                DocumentSettings(static_cast<int32>(SoundPinType::String), 0), "Value (String)",
                CategoryValues),
    RuntimeType("Sound.Random.Bool", "Sound.Random",
                DocumentSettings(static_cast<int32>(SoundPinType::Bool), 0), "Random (Bool)",
                CategoryValues),
    RuntimeType("Sound.Random.Float", "Sound.Random",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0), "Random (Float)",
                CategoryValues),
    RuntimeType("Sound.Random.Int", "Sound.Random",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 0), "Random (Int)",
                CategoryValues),
    RuntimeType("Sound.Random.Time", "Sound.Random",
                DocumentSettings(static_cast<int32>(SoundPinType::Time), 0), "Random (Time)",
                CategoryValues),
    RuntimeType("Sound.InterpTo", "Sound.InterpTo", DocumentSettings(0, 0), "Interp To",
                CategoryValues),
    RuntimeType("Sound.SampleAndHold", "Sound.SampleAndHold", DocumentSettings(0, 0),
                "Sample And Hold", CategoryFilters),
    // f5b 수학·혼합(UE 등록 변형 그대로 — 3.57.24절, f2에 있는 Add·Multiply Audio·Float와 Gain
    // 제외)
    RuntimeType("Sound.Add.Int", "Sound.Math",
                DocumentSettings3(0, static_cast<int32>(SoundPinType::Int),
                                  static_cast<int32>(SoundPinType::Int)),
                "Add (Int)", CategoryMath),
    RuntimeType("Sound.Add.Time", "Sound.Math",
                DocumentSettings3(0, static_cast<int32>(SoundPinType::Time),
                                  static_cast<int32>(SoundPinType::Time)),
                "Add (Time)", CategoryMath),
    RuntimeType("Sound.Add.AudioFloat", "Sound.Math",
                DocumentSettings3(0, static_cast<int32>(SoundPinType::Audio),
                                  static_cast<int32>(SoundPinType::Float)),
                "Add (Float to Audio)", CategoryMath),
    RuntimeType("Sound.Subtract.Float", "Sound.Math",
                DocumentSettings3(1, static_cast<int32>(SoundPinType::Float),
                                  static_cast<int32>(SoundPinType::Float)),
                "Subtract (Float)", CategoryMath),
    RuntimeType("Sound.Subtract.Int", "Sound.Math",
                DocumentSettings3(1, static_cast<int32>(SoundPinType::Int),
                                  static_cast<int32>(SoundPinType::Int)),
                "Subtract (Int)", CategoryMath),
    RuntimeType("Sound.Subtract.Time", "Sound.Math",
                DocumentSettings3(1, static_cast<int32>(SoundPinType::Time),
                                  static_cast<int32>(SoundPinType::Time)),
                "Subtract (Time)", CategoryMath),
    RuntimeType("Sound.Subtract.Audio", "Sound.Math",
                DocumentSettings3(1, static_cast<int32>(SoundPinType::Audio),
                                  static_cast<int32>(SoundPinType::Audio)),
                "Subtract (Audio)", CategoryMath),
    RuntimeType("Sound.Multiply.Int", "Sound.Math",
                DocumentSettings3(2, static_cast<int32>(SoundPinType::Int),
                                  static_cast<int32>(SoundPinType::Int)),
                "Multiply (Int)", CategoryMath),
    RuntimeType("Sound.Multiply.TimeFloat", "Sound.Math",
                DocumentSettings3(2, static_cast<int32>(SoundPinType::Time),
                                  static_cast<int32>(SoundPinType::Float)),
                "Multiply (Time by Float)", CategoryMath),
    RuntimeType("Sound.Divide.Float", "Sound.Math",
                DocumentSettings3(3, static_cast<int32>(SoundPinType::Float),
                                  static_cast<int32>(SoundPinType::Float)),
                "Divide (Float)", CategoryMath),
    RuntimeType("Sound.Divide.Int", "Sound.Math",
                DocumentSettings3(3, static_cast<int32>(SoundPinType::Int),
                                  static_cast<int32>(SoundPinType::Int)),
                "Divide (Int)", CategoryMath),
    RuntimeType("Sound.Divide.TimeFloat", "Sound.Math",
                DocumentSettings3(3, static_cast<int32>(SoundPinType::Time),
                                  static_cast<int32>(SoundPinType::Float)),
                "Divide (Time by Float)", CategoryMath),
    RuntimeType("Sound.Modulo.Int", "Sound.Math",
                DocumentSettings3(4, static_cast<int32>(SoundPinType::Int),
                                  static_cast<int32>(SoundPinType::Int)),
                "Modulo (Int)", CategoryMath),
    RuntimeType("Sound.Power.Float", "Sound.Math",
                DocumentSettings3(5, static_cast<int32>(SoundPinType::Float),
                                  static_cast<int32>(SoundPinType::Float)),
                "Power (Float)", CategoryMath),
    RuntimeType("Sound.Log.Float", "Sound.Math",
                DocumentSettings3(6, static_cast<int32>(SoundPinType::Float),
                                  static_cast<int32>(SoundPinType::Float)),
                "Log (Float)", CategoryMath),
    RuntimeType("Sound.Abs.Int", "Sound.Abs",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 0), "Abs (Int)",
                CategoryMath),
    RuntimeType("Sound.Abs.Float", "Sound.Abs",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0), "Abs (Float)",
                CategoryMath),
    RuntimeType("Sound.Abs.Time", "Sound.Abs",
                DocumentSettings(static_cast<int32>(SoundPinType::Time), 0), "Abs (Time)",
                CategoryMath),
    RuntimeType("Sound.Abs.Audio", "Sound.Abs",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 0), "Abs (Audio)",
                CategoryMath),
    RuntimeType("Sound.Min.Int", "Sound.Min",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 0), "Min (Int)",
                CategoryMath),
    RuntimeType("Sound.Min.Float", "Sound.Min",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0), "Min (Float)",
                CategoryMath),
    RuntimeType("Sound.Min.Audio", "Sound.Min",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 0), "Min (Audio)",
                CategoryMath),
    RuntimeType("Sound.Max.Int", "Sound.Max",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 0), "Max (Int)",
                CategoryMath),
    RuntimeType("Sound.Max.Float", "Sound.Max",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0), "Max (Float)",
                CategoryMath),
    RuntimeType("Sound.Max.Audio", "Sound.Max",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 0), "Max (Audio)",
                CategoryMath),
    RuntimeType("Sound.Clamp.Int", "Sound.Clamp",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 0), "Clamp (Int)",
                CategoryMath),
    RuntimeType("Sound.Clamp.Float", "Sound.Clamp",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0), "Clamp (Float)",
                CategoryMath),
    RuntimeType("Sound.Clamp.Audio", "Sound.Clamp",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 0), "Clamp (Audio)",
                CategoryMath),
    RuntimeType("Sound.MapRange.Int", "Sound.MapRange",
                DocumentSettings(static_cast<int32>(SoundPinType::Int), 0), "Map Range (Int)",
                CategoryMath),
    RuntimeType("Sound.MapRange.Float", "Sound.MapRange",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0), "Map Range (Float)",
                CategoryMath),
    RuntimeType("Sound.MapRange.Audio", "Sound.MapRange",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 0), "Map Range (Audio)",
                CategoryMath),
    RuntimeType("Sound.Crossfade.Float2", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 2),
                "Crossfade (Float, 2)", CategoryMix),
    RuntimeType("Sound.Crossfade.Float3", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 3),
                "Crossfade (Float, 3)", CategoryMix),
    RuntimeType("Sound.Crossfade.Float4", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 4),
                "Crossfade (Float, 4)", CategoryMix),
    RuntimeType("Sound.Crossfade.Float5", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 5),
                "Crossfade (Float, 5)", CategoryMix),
    RuntimeType("Sound.Crossfade.Float6", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 6),
                "Crossfade (Float, 6)", CategoryMix),
    RuntimeType("Sound.Crossfade.Float7", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 7),
                "Crossfade (Float, 7)", CategoryMix),
    RuntimeType("Sound.Crossfade.Float8", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 8),
                "Crossfade (Float, 8)", CategoryMix),
    RuntimeType("Sound.Crossfade.Audio2", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 2),
                "Crossfade (Audio, 2)", CategoryMix),
    RuntimeType("Sound.Crossfade.Audio3", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 3),
                "Crossfade (Audio, 3)", CategoryMix),
    RuntimeType("Sound.Crossfade.Audio4", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 4),
                "Crossfade (Audio, 4)", CategoryMix),
    RuntimeType("Sound.Crossfade.Audio5", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 5),
                "Crossfade (Audio, 5)", CategoryMix),
    RuntimeType("Sound.Crossfade.Audio6", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 6),
                "Crossfade (Audio, 6)", CategoryMix),
    RuntimeType("Sound.Crossfade.Audio7", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 7),
                "Crossfade (Audio, 7)", CategoryMix),
    RuntimeType("Sound.Crossfade.Audio8", "Sound.Crossfade",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 8),
                "Crossfade (Audio, 8)", CategoryMix),
    RuntimeType("Sound.SwitchAndRamp", "Sound.SwitchAndRamp", DocumentSettings(0, 0),
                "Switch And Ramp", CategoryFilters),
    RuntimeType("Sound.StereoPanner", "Sound.StereoPanner", DocumentSettings(0, 0), "Stereo Panner",
                CategorySpatial),
    // f5c envelope·Delay(3.57.27절)
    RuntimeType("Sound.AdEnvelope.Float", "Sound.AdEnvelope",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0), "AD Envelope (Float)",
                CategoryEnvelopes),
    RuntimeType("Sound.AdsrEnvelope.Float", "Sound.AdsrEnvelope",
                DocumentSettings(static_cast<int32>(SoundPinType::Float), 0),
                "ADSR Envelope (Float)", CategoryEnvelopes),
    RuntimeType("Sound.AdEnvelope.Audio", "Sound.AdEnvelope",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 0), "AD Envelope (Audio)",
                CategoryEnvelopes),
    RuntimeType("Sound.AdsrEnvelope.Audio", "Sound.AdsrEnvelope",
                DocumentSettings(static_cast<int32>(SoundPinType::Audio), 0),
                "ADSR Envelope (Audio)", CategoryEnvelopes),
    DelayType("Sound.Delay", SoundPinType::Time, "Delay (Time)"),
    DelayType("Sound.Delay.Audio", SoundPinType::Audio, "Delay (Audio)"),
    // f5c2 변수(3.57.28절)
    RoleType("Sound.VariableGet.Float", SoundDocumentRole::VariableGet, SoundPinType::Float,
             "Get (Float)", CategoryVariables),
    RoleType("Sound.VariableSet.Float", SoundDocumentRole::VariableSet, SoundPinType::Float,
             "Set (Float)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.Float", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::Float, "Get Delayed (Float)", CategoryVariables),
    RoleType("Sound.VariableGet.Int", SoundDocumentRole::VariableGet, SoundPinType::Int,
             "Get (Int)", CategoryVariables),
    RoleType("Sound.VariableSet.Int", SoundDocumentRole::VariableSet, SoundPinType::Int,
             "Set (Int)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.Int", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::Int, "Get Delayed (Int)", CategoryVariables),
    RoleType("Sound.VariableGet.Bool", SoundDocumentRole::VariableGet, SoundPinType::Bool,
             "Get (Bool)", CategoryVariables),
    RoleType("Sound.VariableSet.Bool", SoundDocumentRole::VariableSet, SoundPinType::Bool,
             "Set (Bool)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.Bool", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::Bool, "Get Delayed (Bool)", CategoryVariables),
    RoleType("Sound.VariableGet.Time", SoundDocumentRole::VariableGet, SoundPinType::Time,
             "Get (Time)", CategoryVariables),
    RoleType("Sound.VariableSet.Time", SoundDocumentRole::VariableSet, SoundPinType::Time,
             "Set (Time)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.Time", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::Time, "Get Delayed (Time)", CategoryVariables),
    RoleType("Sound.VariableGet.Clip", SoundDocumentRole::VariableGet, SoundPinType::Clip,
             "Get (Clip)", CategoryVariables),
    RoleType("Sound.VariableSet.Clip", SoundDocumentRole::VariableSet, SoundPinType::Clip,
             "Set (Clip)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.Clip", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::Clip, "Get Delayed (Clip)", CategoryVariables),
    RoleType("Sound.VariableGet.Audio", SoundDocumentRole::VariableGet, SoundPinType::Audio,
             "Get (Audio)", CategoryVariables),
    RoleType("Sound.VariableSet.Audio", SoundDocumentRole::VariableSet, SoundPinType::Audio,
             "Set (Audio)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.Audio", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::Audio, "Get Delayed (Audio)", CategoryVariables),
    RoleType("Sound.VariableGet.Trigger", SoundDocumentRole::VariableGet, SoundPinType::Trigger,
             "Get (Trigger)", CategoryVariables),
    RoleType("Sound.VariableSet.Trigger", SoundDocumentRole::VariableSet, SoundPinType::Trigger,
             "Set (Trigger)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.Trigger", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::Trigger, "Get Delayed (Trigger)", CategoryVariables),
    RoleType("Sound.VariableGet.String", SoundDocumentRole::VariableGet, SoundPinType::String,
             "Get (String)", CategoryVariables),
    RoleType("Sound.VariableSet.String", SoundDocumentRole::VariableSet, SoundPinType::String,
             "Set (String)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.String", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::String, "Get Delayed (String)", CategoryVariables),
    RoleType("Sound.VariableGet.FloatArray", SoundDocumentRole::VariableGet,
             SoundPinType::FloatArray, "Get (Float Array)", CategoryVariables),
    RoleType("Sound.VariableSet.FloatArray", SoundDocumentRole::VariableSet,
             SoundPinType::FloatArray, "Set (Float Array)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.FloatArray", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::FloatArray, "Get Delayed (Float Array)", CategoryVariables),
    RoleType("Sound.VariableGet.IntArray", SoundDocumentRole::VariableGet, SoundPinType::IntArray,
             "Get (Int Array)", CategoryVariables),
    RoleType("Sound.VariableSet.IntArray", SoundDocumentRole::VariableSet, SoundPinType::IntArray,
             "Set (Int Array)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.IntArray", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::IntArray, "Get Delayed (Int Array)", CategoryVariables),
    RoleType("Sound.VariableGet.BoolArray", SoundDocumentRole::VariableGet, SoundPinType::BoolArray,
             "Get (Bool Array)", CategoryVariables),
    RoleType("Sound.VariableSet.BoolArray", SoundDocumentRole::VariableSet, SoundPinType::BoolArray,
             "Set (Bool Array)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.BoolArray", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::BoolArray, "Get Delayed (Bool Array)", CategoryVariables),
    RoleType("Sound.VariableGet.TimeArray", SoundDocumentRole::VariableGet, SoundPinType::TimeArray,
             "Get (Time Array)", CategoryVariables),
    RoleType("Sound.VariableSet.TimeArray", SoundDocumentRole::VariableSet, SoundPinType::TimeArray,
             "Set (Time Array)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.TimeArray", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::TimeArray, "Get Delayed (Time Array)", CategoryVariables),
    RoleType("Sound.VariableGet.ClipArray", SoundDocumentRole::VariableGet, SoundPinType::ClipArray,
             "Get (Clip Array)", CategoryVariables),
    RoleType("Sound.VariableSet.ClipArray", SoundDocumentRole::VariableSet, SoundPinType::ClipArray,
             "Set (Clip Array)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.ClipArray", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::ClipArray, "Get Delayed (Clip Array)", CategoryVariables),
    RoleType("Sound.VariableGet.StringArray", SoundDocumentRole::VariableGet,
             SoundPinType::StringArray, "Get (String Array)", CategoryVariables),
    RoleType("Sound.VariableSet.StringArray", SoundDocumentRole::VariableSet,
             SoundPinType::StringArray, "Set (String Array)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.StringArray", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::StringArray, "Get Delayed (String Array)", CategoryVariables),
    RoleType("Sound.VariableGet.WaveTableBank", SoundDocumentRole::VariableGet,
             SoundPinType::WaveTableBank, "Get (WaveTable Bank)", CategoryVariables),
    RoleType("Sound.VariableSet.WaveTableBank", SoundDocumentRole::VariableSet,
             SoundPinType::WaveTableBank, "Set (WaveTable Bank)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.WaveTableBank", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::WaveTableBank, "Get Delayed (WaveTable Bank)", CategoryVariables),
    RoleType("Sound.VariableGet.WaveTableBankArray", SoundDocumentRole::VariableGet,
             SoundPinType::WaveTableBankArray, "Get (WaveTable Bank Array)", CategoryVariables),
    RoleType("Sound.VariableSet.WaveTableBankArray", SoundDocumentRole::VariableSet,
             SoundPinType::WaveTableBankArray, "Set (WaveTable Bank Array)", CategoryVariables),
    RoleType("Sound.VariableGetDelayed.WaveTableBankArray", SoundDocumentRole::VariableGetDelayed,
             SoundPinType::WaveTableBankArray, "Get Delayed (WaveTable Bank Array)",
             CategoryVariables),
    // f5d1 배열(3.57.29절)
    RuntimeType("Sound.ArrayNum.Float", "Sound.ArrayNum",
                DocumentSettings(static_cast<int32>(SoundPinType::FloatArray), 0),
                "Num (Float Array)", CategoryArrays),
    RuntimeType("Sound.ArrayNum.Int", "Sound.ArrayNum",
                DocumentSettings(static_cast<int32>(SoundPinType::IntArray), 0), "Num (Int Array)",
                CategoryArrays),
    RuntimeType("Sound.ArrayNum.Bool", "Sound.ArrayNum",
                DocumentSettings(static_cast<int32>(SoundPinType::BoolArray), 0),
                "Num (Bool Array)", CategoryArrays),
    RuntimeType("Sound.ArrayNum.Time", "Sound.ArrayNum",
                DocumentSettings(static_cast<int32>(SoundPinType::TimeArray), 0),
                "Num (Time Array)", CategoryArrays),
    RuntimeType("Sound.ArrayNum.Clip", "Sound.ArrayNum",
                DocumentSettings(static_cast<int32>(SoundPinType::ClipArray), 0),
                "Num (Clip Array)", CategoryArrays),
    RuntimeType("Sound.ArrayNum.String", "Sound.ArrayNum",
                DocumentSettings(static_cast<int32>(SoundPinType::StringArray), 0),
                "Num (String Array)", CategoryArrays),
    RuntimeType("Sound.ArrayLastIndex.Float", "Sound.ArrayLastIndex",
                DocumentSettings(static_cast<int32>(SoundPinType::FloatArray), 0),
                "Get Last Index (Float Array)", CategoryArrays),
    RuntimeType("Sound.ArrayLastIndex.Int", "Sound.ArrayLastIndex",
                DocumentSettings(static_cast<int32>(SoundPinType::IntArray), 0),
                "Get Last Index (Int Array)", CategoryArrays),
    RuntimeType("Sound.ArrayLastIndex.Bool", "Sound.ArrayLastIndex",
                DocumentSettings(static_cast<int32>(SoundPinType::BoolArray), 0),
                "Get Last Index (Bool Array)", CategoryArrays),
    RuntimeType("Sound.ArrayLastIndex.Time", "Sound.ArrayLastIndex",
                DocumentSettings(static_cast<int32>(SoundPinType::TimeArray), 0),
                "Get Last Index (Time Array)", CategoryArrays),
    RuntimeType("Sound.ArrayLastIndex.Clip", "Sound.ArrayLastIndex",
                DocumentSettings(static_cast<int32>(SoundPinType::ClipArray), 0),
                "Get Last Index (Clip Array)", CategoryArrays),
    RuntimeType("Sound.ArrayLastIndex.String", "Sound.ArrayLastIndex",
                DocumentSettings(static_cast<int32>(SoundPinType::StringArray), 0),
                "Get Last Index (String Array)", CategoryArrays),
    RuntimeType("Sound.ArrayGet.Float", "Sound.ArrayGet",
                DocumentSettings(static_cast<int32>(SoundPinType::FloatArray), 0),
                "Get (Float Array)", CategoryArrays),
    RuntimeType("Sound.ArrayGet.Int", "Sound.ArrayGet",
                DocumentSettings(static_cast<int32>(SoundPinType::IntArray), 0), "Get (Int Array)",
                CategoryArrays),
    RuntimeType("Sound.ArrayGet.Bool", "Sound.ArrayGet",
                DocumentSettings(static_cast<int32>(SoundPinType::BoolArray), 0),
                "Get (Bool Array)", CategoryArrays),
    RuntimeType("Sound.ArrayGet.Time", "Sound.ArrayGet",
                DocumentSettings(static_cast<int32>(SoundPinType::TimeArray), 0),
                "Get (Time Array)", CategoryArrays),
    RuntimeType("Sound.ArrayGet.Clip", "Sound.ArrayGet",
                DocumentSettings(static_cast<int32>(SoundPinType::ClipArray), 0),
                "Get (Clip Array)", CategoryArrays),
    RuntimeType("Sound.ArrayGet.String", "Sound.ArrayGet",
                DocumentSettings(static_cast<int32>(SoundPinType::StringArray), 0),
                "Get (String Array)", CategoryArrays),
    RuntimeType("Sound.ArraySet.Float", "Sound.ArraySet",
                DocumentSettings(static_cast<int32>(SoundPinType::FloatArray), 0),
                "Set (Float Array)", CategoryArrays),
    RuntimeType("Sound.ArraySet.Int", "Sound.ArraySet",
                DocumentSettings(static_cast<int32>(SoundPinType::IntArray), 0), "Set (Int Array)",
                CategoryArrays),
    RuntimeType("Sound.ArraySet.Bool", "Sound.ArraySet",
                DocumentSettings(static_cast<int32>(SoundPinType::BoolArray), 0),
                "Set (Bool Array)", CategoryArrays),
    RuntimeType("Sound.ArraySet.Time", "Sound.ArraySet",
                DocumentSettings(static_cast<int32>(SoundPinType::TimeArray), 0),
                "Set (Time Array)", CategoryArrays),
    RuntimeType("Sound.ArraySet.Clip", "Sound.ArraySet",
                DocumentSettings(static_cast<int32>(SoundPinType::ClipArray), 0),
                "Set (Clip Array)", CategoryArrays),
    RuntimeType("Sound.ArraySet.String", "Sound.ArraySet",
                DocumentSettings(static_cast<int32>(SoundPinType::StringArray), 0),
                "Set (String Array)", CategoryArrays),
    RuntimeType("Sound.ArrayConcatenate.Float", "Sound.ArrayConcatenate",
                DocumentSettings(static_cast<int32>(SoundPinType::FloatArray), 0),
                "Concatenate (Float Array)", CategoryArrays),
    RuntimeType("Sound.ArrayConcatenate.Int", "Sound.ArrayConcatenate",
                DocumentSettings(static_cast<int32>(SoundPinType::IntArray), 0),
                "Concatenate (Int Array)", CategoryArrays),
    RuntimeType("Sound.ArrayConcatenate.Bool", "Sound.ArrayConcatenate",
                DocumentSettings(static_cast<int32>(SoundPinType::BoolArray), 0),
                "Concatenate (Bool Array)", CategoryArrays),
    RuntimeType("Sound.ArrayConcatenate.Time", "Sound.ArrayConcatenate",
                DocumentSettings(static_cast<int32>(SoundPinType::TimeArray), 0),
                "Concatenate (Time Array)", CategoryArrays),
    RuntimeType("Sound.ArrayConcatenate.Clip", "Sound.ArrayConcatenate",
                DocumentSettings(static_cast<int32>(SoundPinType::ClipArray), 0),
                "Concatenate (Clip Array)", CategoryArrays),
    RuntimeType("Sound.ArrayConcatenate.String", "Sound.ArrayConcatenate",
                DocumentSettings(static_cast<int32>(SoundPinType::StringArray), 0),
                "Concatenate (String Array)", CategoryArrays),
    RuntimeType("Sound.ArraySubset.Float", "Sound.ArraySubset",
                DocumentSettings(static_cast<int32>(SoundPinType::FloatArray), 0),
                "Subset (Float Array)", CategoryArrays),
    RuntimeType("Sound.ArraySubset.Int", "Sound.ArraySubset",
                DocumentSettings(static_cast<int32>(SoundPinType::IntArray), 0),
                "Subset (Int Array)", CategoryArrays),
    RuntimeType("Sound.ArraySubset.Bool", "Sound.ArraySubset",
                DocumentSettings(static_cast<int32>(SoundPinType::BoolArray), 0),
                "Subset (Bool Array)", CategoryArrays),
    RuntimeType("Sound.ArraySubset.Time", "Sound.ArraySubset",
                DocumentSettings(static_cast<int32>(SoundPinType::TimeArray), 0),
                "Subset (Time Array)", CategoryArrays),
    RuntimeType("Sound.ArraySubset.Clip", "Sound.ArraySubset",
                DocumentSettings(static_cast<int32>(SoundPinType::ClipArray), 0),
                "Subset (Clip Array)", CategoryArrays),
    RuntimeType("Sound.ArraySubset.String", "Sound.ArraySubset",
                DocumentSettings(static_cast<int32>(SoundPinType::StringArray), 0),
                "Subset (String Array)", CategoryArrays),
    ArrayRandomType("Sound.ArrayRandomGet.Float", SoundPinType::FloatArray,
                    "Random Get (Float Array)"),
    ArrayRandomType("Sound.ArrayRandomGet.Int", SoundPinType::IntArray, "Random Get (Int Array)"),
    ArrayRandomType("Sound.ArrayRandomGet.Bool", SoundPinType::BoolArray,
                    "Random Get (Bool Array)"),
    ArrayRandomType("Sound.ArrayRandomGet.Time", SoundPinType::TimeArray,
                    "Random Get (Time Array)"),
    ArrayRandomType("Sound.ArrayRandomGet.Clip", SoundPinType::ClipArray,
                    "Random Get (Clip Array)"),
    ArrayRandomType("Sound.ArrayRandomGet.String", SoundPinType::StringArray,
                    "Random Get (String Array)"),
    RuntimeType("Sound.ArrayShuffle.Float", "Sound.ArrayShuffle",
                DocumentSettings(static_cast<int32>(SoundPinType::FloatArray), 0),
                "Shuffle (Float Array)", CategoryArrays),
    RuntimeType("Sound.ArrayShuffle.Int", "Sound.ArrayShuffle",
                DocumentSettings(static_cast<int32>(SoundPinType::IntArray), 0),
                "Shuffle (Int Array)", CategoryArrays),
    RuntimeType("Sound.ArrayShuffle.Bool", "Sound.ArrayShuffle",
                DocumentSettings(static_cast<int32>(SoundPinType::BoolArray), 0),
                "Shuffle (Bool Array)", CategoryArrays),
    RuntimeType("Sound.ArrayShuffle.Time", "Sound.ArrayShuffle",
                DocumentSettings(static_cast<int32>(SoundPinType::TimeArray), 0),
                "Shuffle (Time Array)", CategoryArrays),
    RuntimeType("Sound.ArrayShuffle.Clip", "Sound.ArrayShuffle",
                DocumentSettings(static_cast<int32>(SoundPinType::ClipArray), 0),
                "Shuffle (Clip Array)", CategoryArrays),
    RuntimeType("Sound.ArrayShuffle.String", "Sound.ArrayShuffle",
                DocumentSettings(static_cast<int32>(SoundPinType::StringArray), 0),
                "Shuffle (String Array)", CategoryArrays),
    // WaveTable bank 배열(3.57.47절 f10d2)
    RuntimeType("Sound.ArrayNum.WaveTableBank", "Sound.ArrayNum",
                DocumentSettings(static_cast<int32>(SoundPinType::WaveTableBankArray), 0),
                "Num (WaveTable Bank Array)", CategoryArrays),
    RuntimeType("Sound.ArrayLastIndex.WaveTableBank", "Sound.ArrayLastIndex",
                DocumentSettings(static_cast<int32>(SoundPinType::WaveTableBankArray), 0),
                "Get Last Index (WaveTable Bank Array)", CategoryArrays),
    RuntimeType("Sound.ArrayGet.WaveTableBank", "Sound.ArrayGet",
                DocumentSettings(static_cast<int32>(SoundPinType::WaveTableBankArray), 0),
                "Get (WaveTable Bank Array)", CategoryArrays),
    RuntimeType("Sound.ArraySet.WaveTableBank", "Sound.ArraySet",
                DocumentSettings(static_cast<int32>(SoundPinType::WaveTableBankArray), 0),
                "Set (WaveTable Bank Array)", CategoryArrays),
    RuntimeType("Sound.ArrayConcatenate.WaveTableBank", "Sound.ArrayConcatenate",
                DocumentSettings(static_cast<int32>(SoundPinType::WaveTableBankArray), 0),
                "Concatenate (WaveTable Bank Array)", CategoryArrays),
    RuntimeType("Sound.ArraySubset.WaveTableBank", "Sound.ArraySubset",
                DocumentSettings(static_cast<int32>(SoundPinType::WaveTableBankArray), 0),
                "Subset (WaveTable Bank Array)", CategoryArrays),
    ArrayRandomType("Sound.ArrayRandomGet.WaveTableBank", SoundPinType::WaveTableBankArray,
                    "Random Get (WaveTable Bank Array)"),
    RuntimeType("Sound.ArrayShuffle.WaveTableBank", "Sound.ArrayShuffle",
                DocumentSettings(static_cast<int32>(SoundPinType::WaveTableBankArray), 0),
                "Shuffle (WaveTable Bank Array)", CategoryArrays),
    // f6a1 오실레이터·LFO(3.57.36절)
    RuntimeType("Sound.Oscillator.Sine", "Sound.Oscillator", DocumentSettings(0, 0),
                "Sine (Wavetable)", CategoryGenerators),
    RuntimeType("Sound.Oscillator.Sine.Sinf", "Sound.Oscillator", DocumentSettings(0, 1),
                "Sine (Sinf)", CategoryGenerators),
    RuntimeType("Sound.Oscillator.Sine.Bhaskara", "Sound.Oscillator", DocumentSettings(0, 2),
                "Sine (Bhaskara)", CategoryGenerators),
    RuntimeType("Sound.Oscillator.Sine.Rotation", "Sound.Oscillator", DocumentSettings(0, 3),
                "Sine (Rotation)", CategoryGenerators),
    RuntimeType("Sound.Oscillator.Saw", "Sound.Oscillator", DocumentSettings(1, 0),
                "Saw (Poly Smooth)", CategoryGenerators),
    RuntimeType("Sound.Oscillator.Saw.Trivial", "Sound.Oscillator", DocumentSettings(1, 1),
                "Saw (Trivial)", CategoryGenerators),
    RuntimeType("Sound.Oscillator.Square", "Sound.Oscillator", DocumentSettings(2, 0),
                "Square (Poly Smooth)", CategoryGenerators),
    RuntimeType("Sound.Oscillator.Square.Trivial", "Sound.Oscillator", DocumentSettings(2, 1),
                "Square (Trivial)", CategoryGenerators),
    RuntimeType("Sound.Oscillator.Triangle", "Sound.Oscillator", DocumentSettings(3, 0), "Triangle",
                CategoryGenerators),
    RuntimeType("Sound.Lfo", "Sound.Lfo", NoSettings, "LFO", CategoryGenerators),
    // f6a2 잡음·Envelope Follower(3.57.37절)
    RuntimeType("Sound.Noise", "Sound.Noise", DocumentSettings(0, 0), "Noise (Pink)",
                CategoryGenerators),
    RuntimeType("Sound.Noise.White", "Sound.Noise", DocumentSettings(1, 0), "Noise (White)",
                CategoryGenerators),
    RuntimeType("Sound.LfNoise", "Sound.LfNoise", NoSettings, "Low Frequency Noise",
                CategoryGenerators),
    RuntimeType("Sound.PerlinNoise.Float", "Sound.PerlinNoise", DocumentSettings(0, 0),
                "Perlin Noise (Float)", CategoryGenerators),
    RuntimeType("Sound.PerlinNoise.Float.Clock", "Sound.PerlinNoise", DocumentSettings(0, 1),
                "Perlin Noise (Float, Clock)", CategoryGenerators),
    RuntimeType("Sound.PerlinNoise.Audio", "Sound.PerlinNoise", DocumentSettings(1, 0),
                "Perlin Noise (Audio)", CategoryGenerators),
    RuntimeType("Sound.PerlinNoise.Audio.Clock", "Sound.PerlinNoise", DocumentSettings(1, 1),
                "Perlin Noise (Audio, Clock)", CategoryGenerators),
    RuntimeType("Sound.EnvelopeFollower", "Sound.EnvelopeFollower", NoSettings, "Envelope Follower",
                CategoryEnvelopes),
    // f6a3 Super Oscillator·Additive Synth(3.57.38절)
    SuperOscillatorType("Sound.SuperOscillator.Mono", 0, "Super Oscillator (Mono)"),
    SuperOscillatorType("Sound.SuperOscillator.Stereo", 1, "Super Oscillator (Stereo)"),
    RuntimeType("Sound.AdditiveSynth", "Sound.AdditiveSynth", NoSettings, "Additive Synth",
                CategoryGenerators),
    // f6b1 필터(3.57.39절)
    RuntimeType("Sound.OnePoleLowPass", "Sound.OnePoleLowPass", NoSettings,
                "One-Pole Low Pass Filter", CategoryFilters),
    RuntimeType("Sound.OnePoleHighPass", "Sound.OnePoleHighPass", NoSettings,
                "One-Pole High Pass Filter", CategoryFilters),
    RuntimeType("Sound.BiquadFilter", "Sound.BiquadFilter", NoSettings, "Biquad Filter",
                CategoryFilters),
    RuntimeType("Sound.StateVariableFilter", "Sound.StateVariableFilter", NoSettings,
                "State Variable Filter", CategoryFilters),
    RuntimeType("Sound.LadderFilter", "Sound.LadderFilter", NoSettings, "Ladder Filter",
                CategoryFilters),
    RuntimeType("Sound.QToBandwidth", "Sound.QToBandwidth", NoSettings,
                "Convert Filter Q To Bandwidth", CategoryFilters),
    // f6b2 Dynamic Filter·Band Splitter(3.57.39절)
    RuntimeType("Sound.DynamicFilter", "Sound.DynamicFilter", DocumentSettings(0, 0),
                "Dynamic Filter", CategoryFilters),
    RuntimeType("Sound.DynamicFilter.Sidechain", "Sound.DynamicFilter", DocumentSettings(1, 0),
                "Dynamic Filter (Sidechain)", CategoryFilters),
    RuntimeType("Sound.BandSplitter.Mono.2", "Sound.BandSplitter", DocumentSettings(2, 1),
                "Mono 2-Band Splitter", CategoryFilters),
    RuntimeType("Sound.BandSplitter.Mono.3", "Sound.BandSplitter", DocumentSettings(3, 1),
                "Mono 3-Band Splitter", CategoryFilters),
    RuntimeType("Sound.BandSplitter.Mono.4", "Sound.BandSplitter", DocumentSettings(4, 1),
                "Mono 4-Band Splitter", CategoryFilters),
    RuntimeType("Sound.BandSplitter.Mono.5", "Sound.BandSplitter", DocumentSettings(5, 1),
                "Mono 5-Band Splitter", CategoryFilters),
    RuntimeType("Sound.BandSplitter.Stereo.2", "Sound.BandSplitter", DocumentSettings(2, 2),
                "Stereo 2-Band Splitter", CategoryFilters),
    RuntimeType("Sound.BandSplitter.Stereo.3", "Sound.BandSplitter", DocumentSettings(3, 2),
                "Stereo 3-Band Splitter", CategoryFilters),
    RuntimeType("Sound.BandSplitter.Stereo.4", "Sound.BandSplitter", DocumentSettings(4, 2),
                "Stereo 4-Band Splitter", CategoryFilters),
    RuntimeType("Sound.BandSplitter.Stereo.5", "Sound.BandSplitter", DocumentSettings(5, 2),
                "Stereo 5-Band Splitter", CategoryFilters),
    // f6c1 지연·변조 효과(3.57.40절)
    WithProperties(RuntimeType("Sound.StereoDelay", "Sound.StereoDelay", NoSettings, "Stereo Delay",
                               CategoryDelays),
                   SoundDocumentProperties::StereoDelay),
    RuntimeType("Sound.Flanger", "Sound.Flanger", NoSettings, "Flanger", CategoryFilters),
    RuntimeType("Sound.Bitcrusher", "Sound.Bitcrusher", NoSettings, "Bitcrusher", CategoryFilters),
    RuntimeType("Sound.RingMod", "Sound.RingMod", NoSettings, "Ring Modulator", CategoryFilters),
    RuntimeType("Sound.WaveShaper", "Sound.WaveShaper", NoSettings, "WaveShaper", CategoryFilters),
    // f6c2 Grain Delay(3.57.40절)
    WithProperties(RuntimeType("Sound.GrainDelay", "Sound.GrainDelay", NoSettings, "Grain Delay",
                               CategoryDelays),
                   SoundDocumentProperties::GrainDelay),
    // f6d dynamics(3.57.41절)
    RuntimeType("Sound.Compressor", "Sound.Compressor", DocumentSettings(0, 0), "Compressor",
                CategoryDynamics),
    RuntimeType("Sound.Compressor.Sidechain", "Sound.Compressor", DocumentSettings(1, 0),
                "Compressor (Sidechain)", CategoryDynamics),
    RuntimeType("Sound.Limiter", "Sound.Limiter", NoSettings, "Limiter", CategoryDynamics),
    // f6e1 Diffuser·Delay Pitch Shift·Subharmonizer(3.57.42절)
    RuntimeType("Sound.Diffuser", "Sound.Diffuser", NoSettings, "Diffuser", CategoryDelays),
    RuntimeType("Sound.DelayPitchShift", "Sound.DelayPitchShift", NoSettings, "Delay Pitch Shift",
                CategoryDelays),
    RuntimeType("Sound.Subharmonizer", "Sound.Subharmonizer", NoSettings, "Subharmonizer",
                CategoryGenerators),
    // f6e2 Plate Reverb(3.57.42절)
    RuntimeType("Sound.PlateReverb", "Sound.PlateReverb", NoSettings, "Plate Reverb (Stereo)",
                CategoryReverbs),
    // f6f 공간·음악(3.57.43절)
    RuntimeType("Sound.ItdPanner", "Sound.ItdPanner", NoSettings, "ITD Panner", CategorySpatial),
    RuntimeType("Sound.MidSideEncode", "Sound.MidSideEncode", NoSettings, "Mid-Side Encode",
                CategorySpatial),
    RuntimeType("Sound.MidSideDecode", "Sound.MidSideDecode", NoSettings, "Mid-Side Decode",
                CategorySpatial),
    RuntimeType("Sound.LinearToLogFrequency", "Sound.LinearToLogFrequency", NoSettings,
                "Linear To Log Frequency", CategoryMath),
    RuntimeType("Sound.MidiNoteQuantizer", "Sound.MidiNoteQuantizer", NoSettings,
                "MIDI Note Quantizer", CategoryMusic),
    RuntimeType("Sound.ScaleToNoteArray", "Sound.ScaleToNoteArray", NoSettings,
                "Scale to Note Array", CategoryMusic),
    // f7e BeatClock(3.57.44절 — ints[0] 시계 이름 번호, 없으면 −1)
    WithProperties(RuntimeType("Sound.BeatClock", "Sound.BeatClock",
                               DocumentSettings(NoModulationSlot, 0), "Beat Clock", CategoryMusic),
                   SoundDocumentProperties::BeatClock),
    // f7a2 Debug Log(3.57.44절 — 에디터 전용)
    DebugLogType("Sound.DebugLog.Bool", SoundPinType::Bool, "Debug Log (Bool)"),
    DebugLogType("Sound.DebugLog.Float", SoundPinType::Float, "Debug Log (Float)"),
    DebugLogType("Sound.DebugLog.Int", SoundPinType::Int, "Debug Log (Int)"),
    DebugLogType("Sound.DebugLog.String", SoundPinType::String, "Debug Log (String)"),
    // f7b Send·Receive(3.57.44절)
    TransmitType("Sound.Send.Bool", "Sound.Send", SoundPinType::Bool, "Send (Bool)"),
    TransmitType("Sound.Send.Int", "Sound.Send", SoundPinType::Int, "Send (Int)"),
    TransmitType("Sound.Send.Float", "Sound.Send", SoundPinType::Float, "Send (Float)"),
    TransmitType("Sound.Send.Time", "Sound.Send", SoundPinType::Time, "Send (Time)"),
    TransmitType("Sound.Send.Trigger", "Sound.Send", SoundPinType::Trigger, "Send (Trigger)"),
    TransmitType("Sound.Receive.Bool", "Sound.Receive", SoundPinType::Bool, "Receive (Bool)"),
    TransmitType("Sound.Receive.Int", "Sound.Receive", SoundPinType::Int, "Receive (Int)"),
    TransmitType("Sound.Receive.Float", "Sound.Receive", SoundPinType::Float, "Receive (Float)"),
    TransmitType("Sound.Receive.Time", "Sound.Receive", SoundPinType::Time, "Receive (Time)"),
    TransmitType("Sound.Receive.Trigger", "Sound.Receive", SoundPinType::Trigger,
                 "Receive (Trigger)"),
    // f7c 모듈레이션(3.57.44절)
    WithProperties(RuntimeType("Sound.ModulatorValue", "Sound.ModulatorValue",
                               DocumentSettings(NoModulationSlot, 0), "Modulator Value",
                               CategoryModulation),
                   SoundDocumentProperties::Modulator),
    WithProperties(
        RuntimeType("Sound.MixModulators", "Sound.MixModulators",
                    DocumentSettings3(NoModulationSlot, NoModulationSlot, NoModulationSlot),
                    "Mix Modulators", CategoryModulation),
        SoundDocumentProperties::MixModulators),
    // f7d 신호 버스(3.57.44절)
    SignalBusType("Sound.SignalBusRead.1", "Sound.SignalBusRead", 1, "Signal Bus Read (1 ch)"),
    SignalBusType("Sound.SignalBusRead.2", "Sound.SignalBusRead", 2, "Signal Bus Read (2 ch)"),
    SignalBusType("Sound.SignalBusRead.4", "Sound.SignalBusRead", 4, "Signal Bus Read (4 ch)"),
    SignalBusType("Sound.SignalBusRead.6", "Sound.SignalBusRead", 6, "Signal Bus Read (6 ch)"),
    SignalBusType("Sound.SignalBusRead.8", "Sound.SignalBusRead", 8, "Signal Bus Read (8 ch)"),
    SignalBusType("Sound.SignalBusWrite.1", "Sound.SignalBusWrite", 1, "Signal Bus Write (1 ch)"),
    SignalBusType("Sound.SignalBusWrite.2", "Sound.SignalBusWrite", 2, "Signal Bus Write (2 ch)"),
    SignalBusType("Sound.SignalBusWrite.4", "Sound.SignalBusWrite", 4, "Signal Bus Write (4 ch)"),
    SignalBusType("Sound.SignalBusWrite.6", "Sound.SignalBusWrite", 6, "Signal Bus Write (6 ch)"),
    SignalBusType("Sound.SignalBusWrite.8", "Sound.SignalBusWrite", 8, "Signal Bus Write (8 ch)"),
    // f7f Wave Writer(3.57.44절 — 에디터 전용)
    WaveWriterType("Sound.WaveWriter.1", 1, "Wave Writer (1 ch, Mono)"),
    WaveWriterType("Sound.WaveWriter.2", 2, "Wave Writer (2 ch, Stereo)"),
    WaveWriterType("Sound.WaveWriter.3", 3, "Wave Writer (3 ch)"),
    WaveWriterType("Sound.WaveWriter.4", 4, "Wave Writer (4 ch)"),
    WaveWriterType("Sound.WaveWriter.5", 5, "Wave Writer (5 ch)"),
    WaveWriterType("Sound.WaveWriter.6", 6, "Wave Writer (6 ch)"),
    WaveWriterType("Sound.WaveWriter.7", 7, "Wave Writer (7 ch)"),
    WaveWriterType("Sound.WaveWriter.8", 8, "Wave Writer (8 ch)"),
    // f10e WaveTable(3.57.47절)
    RuntimeType("Sound.WaveTableEvaluate", "Sound.WaveTableEvaluate", NoSettings,
                "Evaluate WaveTable", CategoryWaveTables),
    RuntimeType("Sound.WaveTableBankEvaluate", "Sound.WaveTableBankEvaluate", NoSettings,
                "Evaluate WaveTableBank", CategoryWaveTables),
    RuntimeType("Sound.WaveTableGet", "Sound.WaveTableGet", NoSettings, "Get WaveTable From Bank",
                CategoryWaveTables),
    RuntimeType("Sound.WaveTableEnvelope", "Sound.WaveTableEnvelope", NoSettings,
                "WaveTable Envelope", CategoryWaveTables),
    RuntimeType("Sound.WaveTableOscillator", "Sound.WaveTableOscillator", NoSettings,
                "WaveTable Oscillator", CategoryWaveTables),
    RuntimeType("Sound.WaveTablePlayer", "Sound.WaveTablePlayer", NoSettings, "WaveTable Player",
                CategoryWaveTables),
    // 자동 변환
    ConvertTypes[0],
    ConvertTypes[1],
    ConvertTypes[2],
    ConvertTypes[3],
    ConvertTypes[4],
    ConvertTypes[5],
    ConvertTypes[6],
    ConvertTypes[7],
    ConvertTypes[8],
    ConvertTypes[9],
    ConvertTypes[10],
    ConvertTypes[11],
    ConvertTypes[12],
    ConvertTypes[13],
};

bool IsConvertScalarType(SoundPinType type) noexcept {
    return type == SoundPinType::Float || type == SoundPinType::Int || type == SoundPinType::Bool ||
           type == SoundPinType::Time;
}

} // namespace

Span<const SoundDocumentNodeType> SoundDocumentNodeTypes() noexcept {
    return Span<const SoundDocumentNodeType>(DocumentTypes);
}

const SoundDocumentNodeType* FindSoundDocumentNodeType(StringView type) noexcept {
    for (const SoundDocumentNodeType& each : SoundDocumentNodeTypes()) {
        if (each.type == type) {
            return &each;
        }
    }

    return nullptr;
}

bool IsSoundConvertible(SoundPinType from, SoundPinType to) noexcept {
    // 스칼라끼리와 Float ↔ Audio다(UE 자동 변환 노드).
    const bool audio = (from == SoundPinType::Float && to == SoundPinType::Audio) ||
                       (from == SoundPinType::Audio && to == SoundPinType::Float);
    return from != to && ((IsConvertScalarType(from) && IsConvertScalarType(to)) || audio);
}

StringView SoundConvertNodeType(SoundPinType from, SoundPinType to) noexcept {
    if (!IsSoundConvertible(from, to)) {
        return StringView();
    }

    for (const SoundDocumentNodeType& type : ConvertTypes) {
        if (type.settings.ints[0] == static_cast<int32>(from) &&
            type.settings.ints[1] == static_cast<int32>(to)) {
            return type.type;
        }
    }

    return StringView();
}

} // namespace rocks::soundgraph
