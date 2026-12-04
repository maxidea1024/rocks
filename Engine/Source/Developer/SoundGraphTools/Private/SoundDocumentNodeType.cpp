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

// Mixer 설정의 채널 수(mono 1, stereo 2)다.
constexpr int32 MixerMono = 1;
constexpr int32 MixerStereo = 2;

constexpr SoundNodeSettings DocumentSettings(int32 first, int32 second) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = first;
    settings.ints[1] = second;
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

// 자동 변환 12쌍이다(UE TAutoConverterNode — bool·int32·float와 Time 사이).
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
    return from != to && IsConvertScalarType(from) && IsConvertScalarType(to);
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
