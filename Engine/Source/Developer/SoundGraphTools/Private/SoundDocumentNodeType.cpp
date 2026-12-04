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
constexpr StringView CategoryVariables = "Variables";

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

constexpr SoundDocumentNodeType ConstantType(StringView type, StringView runtimeId,
                                             SoundPinType valueType,
                                             StringView displayName) noexcept {
    SoundDocumentNodeType result =
        RoleType(type, SoundDocumentRole::Constant, valueType, displayName, CategoryConstants);
    result.runtimeId = runtimeId;
    return result;
}

constexpr SoundDocumentNodeType OutputType(StringView type, audio::ChannelLayout format,
                                           StringView displayName) noexcept {
    SoundDocumentNodeType result = RoleType(type, SoundDocumentRole::Output, SoundPinType::Audio,
                                            displayName, CategoryOutputs);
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

constexpr SoundDocumentNodeType PlayerType(StringView type, audio::ChannelLayout format,
                                           StringView displayName) noexcept {
    return RuntimeType(type, "Sound.ClipPlayer",
                       DocumentSettings(static_cast<int32>(audio::ChannelCount(format)), 0),
                       displayName, CategoryGenerators);
}

constexpr SoundNodeSettings NoSettings{};

// Delay 노드다(설정 ints[0] = Delay Time 타입, floats[0] = 속성의 최대 지연).
constexpr SoundDocumentNodeType DelayType(StringView type, SoundPinType timeType,
                                          StringView displayName) noexcept {
    SoundDocumentNodeType result =
        RuntimeType(type, "Sound.Delay", DocumentSettings(static_cast<int32>(timeType), 0),
                    displayName, CategoryDelays);
    result.properties = SoundDocumentProperties::Delay;
    return result;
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
    OutputType("Sound.Output.Mono", audio::ChannelLayout::Mono, "Mono Output"),
    OutputType("Sound.Output.Stereo", audio::ChannelLayout::Stereo, "Stereo Output"),
    OutputType("Sound.Output.Quad", audio::ChannelLayout::Quad, "Quad Output"),
    OutputType("Sound.Output.Surround51", audio::ChannelLayout::Surround51, "5.1 Output"),
    OutputType("Sound.Output.Surround71", audio::ChannelLayout::Surround71, "7.1 Output"),
    // 상수
    ConstantType("Sound.Constant.Float", "Sound.Constant.Float", SoundPinType::Float, "Float"),
    ConstantType("Sound.Constant.Int", "Sound.Constant.Int", SoundPinType::Int, "Int"),
    ConstantType("Sound.Constant.Bool", "Sound.Constant.Bool", SoundPinType::Bool, "Bool"),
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
    RuntimeType("Sound.MidiToFrequency", "Sound.MidiToFrequency", NoSettings, "MIDI To Frequency",
                CategoryConversions),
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
