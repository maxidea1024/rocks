#include <ShaderCompiler/ShaderPreprocessDefines.h>

#include "ShaderSourceStatusInternal.h"

// 전처리 정의 조립(Docs/Design/ShaderSystem 11.1절 SC10)이다. 규칙은 공개 헤더 주석을
// 따른다.
namespace rocks::shader {

namespace preprocess_defines_detail {

constexpr StringView ReservedPrefix("ROCKS_");
constexpr StringView CompilerReservedPrefix("__");
constexpr StringView FormatPrefix("ROCKS_FORMAT_");
// 셰이더 모델 숫자 값의 최대 자릿수(uint8)다.
constexpr usize MaxModelDigits = 3;

StringView BackendDefine(ShaderBackend backend) noexcept {
    switch (backend) {
    case ShaderBackend::D3D12:
        return "ROCKS_BACKEND_D3D12";
    case ShaderBackend::D3D11:
        return "ROCKS_BACKEND_D3D11";
    case ShaderBackend::Vulkan:
        return "ROCKS_BACKEND_VULKAN";
    case ShaderBackend::Metal:
        return "ROCKS_BACKEND_METAL";
    case ShaderBackend::OpenGL:
        return "ROCKS_BACKEND_GLES";
    }

    return StringView();
}

// 1차 경로의 컴파일러다(D3D11_SM5의 대체 경로도 FXC 정의로 전처리한다 — SC10).
StringView CompilerDefine(ShaderCompilerPath path) noexcept {
    return path == ShaderCompilerPath::Fxc ? StringView("ROCKS_COMPILER_FXC")
                                           : StringView("ROCKS_COMPILER_DXC");
}

StringView StageDefine(uint32 stage) noexcept {
    switch (stage) {
    case ShaderStageVertex:
        return "ROCKS_VERTEX_SHADER";
    case ShaderStagePixel:
        return "ROCKS_PIXEL_SHADER";
    case ShaderStageCompute:
        return "ROCKS_COMPUTE_SHADER";
    default:
        return StringView();
    }
}

// 형식 기능 정의(SC10, 개정 29)다. 기능마다 늘 0·1로 정의한다.
struct FeatureDefine {
    uint32 bit;
    const char* name;
};

constexpr FeatureDefine FeatureDefines[] = {
    {ShaderFeatureCompute, "ROCKS_FEATURE_COMPUTE"},
    {ShaderFeatureWaveOperations, "ROCKS_FEATURE_WAVE_OPERATIONS"},
    {ShaderFeatureVertexViewportLayerOutput, "ROCKS_FEATURE_VERTEX_VIEWPORT_LAYER_OUTPUT"},
    {ShaderFeatureTypedUavLoad, "ROCKS_FEATURE_TYPED_UAV_LOAD"},
    {ShaderFeatureDebugPixelUav, "ROCKS_FEATURE_DEBUG_PIXEL_UAV"},
    {ShaderFeatureSampleRateShading, "ROCKS_FEATURE_SAMPLE_RATE_SHADING"},
    {ShaderFeaturePixelStorage, "ROCKS_FEATURE_PIXEL_STORAGE"},
    {ShaderFeatureAdaptiveSurface, "ROCKS_FEATURE_ADAPTIVE_SURFACE"},
    {ShaderFeatureRayQuery, "ROCKS_FEATURE_RAY_QUERY"},
    {ShaderFeatureWaveSize32, "ROCKS_FEATURE_WAVE_SIZE_32"}};

// 플랫폼 분류 정의(SC10, 개정 73)다. 분류마다 늘 0·1로 정의한다(UE DDSPI bIsMobile·bIsPC·bIsConsole
// — 서로 독립, GLES31_PC는 MOBILE과 PC 둘 다 1).
struct PlatformClassDefine {
    uint32 bit;
    const char* name;
};

constexpr PlatformClassDefine PlatformClassDefines[] = {
    {ShaderPlatformClassMobile, "ROCKS_PLATFORM_MOBILE"},
    {ShaderPlatformClassPc, "ROCKS_PLATFORM_PC"},
    {ShaderPlatformClassConsole, "ROCKS_PLATFORM_CONSOLE"}};

constexpr uint32 DefinedPlatformClasses() noexcept {
    uint32 bits = 0;
    for (const PlatformClassDefine& platformClass : PlatformClassDefines) {
        bits |= platformClass.bit;
    }

    return bits;
}

static_assert(DefinedPlatformClasses() == AllShaderPlatformClasses,
              "every shader platform class needs a ROCKS_PLATFORM_ define (SC10)");

// 기능 등급 정의(SC10, 개정 73)다. 셋 가운데 형식 등급 하나만 1이다(머티리얼 CapabilityTier 조건 값
// — Renderer 21.6.1절).
constexpr const char* CapabilityTierDefines[] = {
    "ROCKS_CAPABILITY_TIER_MOBILE", "ROCKS_CAPABILITY_TIER_SM5", "ROCKS_CAPABILITY_TIER_SM6"};

static_assert(sizeof(CapabilityTierDefines) / sizeof(CapabilityTierDefines[0]) ==
                  static_cast<usize>(ShaderCapabilityTier::Sm6) + 1,
              "every capability tier needs a ROCKS_CAPABILITY_TIER_ define (SC10)");

constexpr uint32 DefinedFeatures() noexcept {
    uint32 bits = 0;
    for (const FeatureDefine& feature : FeatureDefines) {
        bits |= feature.bit;
    }

    return bits;
}

static_assert(DefinedFeatures() == AllShaderFeatures,
              "every shader feature needs a ROCKS_FEATURE_ define (SC10)");

bool IsIdentifier(StringView name) noexcept {
    if (name.IsEmpty() || name.ByteCount() > MaxShaderDefineNameBytes) {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char value = name.Data()[index];
        const bool letter =
            (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') || value == '_';
        const bool digit = value >= '0' && value <= '9';
        if (!letter && !(digit && index != 0)) {
            return false;
        }
    }

    return true;
}

// 0–255 정수의 10진 표기다.
StringView Decimal(uint8 value, char (&storage)[MaxModelDigits]) noexcept {
    usize count = 0;
    char reversed[MaxModelDigits];
    do {
        reversed[count++] = static_cast<char>('0' + value % 10);
        value = static_cast<uint8>(value / 10);
    } while (value != 0);

    for (usize index = 0; index < count; ++index) {
        storage[index] = reversed[count - 1 - index];
    }

    return StringView(storage, count);
}

} // namespace preprocess_defines_detail

StringView ShaderDefineSet::Find(StringView name, bool& found) const noexcept {
    for (const ShaderDefine& define : defines_) {
        if (define.name == name) {
            found = true;
            return define.value;
        }
    }

    found = false;
    return StringView();
}

void ShaderDefineSet::Reset() noexcept {
    text_.Clear();
    entries_.Clear();
    defines_.Clear();
}

ShaderSourceStatus BuildShaderPreprocessDefines(const ShaderFormatDefinition& format, uint32 stage,
                                                bool hlsl2021, Span<const ShaderDefine> jobDefines,
                                                ShaderDefineSet& out) noexcept {
    return BuildShaderPreprocessDefines(format, stage, hlsl2021, jobDefines, ShaderJobTraits{},
                                        out);
}

ShaderSourceStatus BuildShaderPreprocessDefines(const ShaderFormatDefinition& format, uint32 stage,
                                                bool hlsl2021, Span<const ShaderDefine> jobDefines,
                                                const ShaderJobTraits& traits,
                                                ShaderDefineSet& out) noexcept {
    using namespace preprocess_defines_detail;
    using source_detail::MakeSourceStatus;
    out.Reset();
    const StringView stageName = StageDefine(stage);
    if (format.state != ShaderFormatState::Supported || stageName.IsEmpty() ||
        (format.stages & stage) == 0) {
        return MakeSourceStatus(ShaderSourceError::UnsupportedStage, StringView(), 0,
                                "shader format does not compile this stage", format.Id());
    }

    for (usize index = 0; index < jobDefines.Size(); ++index) {
        const StringView name = jobDefines[index].name;
        if (name.StartsWith(ReservedPrefix, StringComparison::CaseSensitive) ||
            name.StartsWith(CompilerReservedPrefix, StringComparison::CaseSensitive)) {
            return MakeSourceStatus(ShaderSourceError::ReservedDefine, StringView(), 0,
                                    "job define names cannot start with ROCKS_ or __", name);
        }

        if (!IsIdentifier(name)) {
            return MakeSourceStatus(ShaderSourceError::InvalidDefine, StringView(), 0,
                                    "job define name must be an identifier", name);
        }

        for (const char value : jobDefines[index].value) {
            if (value == '\n' || value == '\r') {
                return MakeSourceStatus(ShaderSourceError::InvalidDefine, StringView(), 0,
                                        "job define value cannot contain a line break", name);
            }
        }

        for (usize other = 0; other < index; ++other) {
            if (jobDefines[other].name == name) {
                return MakeSourceStatus(ShaderSourceError::DuplicateDefine, StringView(), 0,
                                        "job define is given twice", name);
            }
        }
    }

    char major[MaxModelDigits];
    char minor[MaxModelDigits];
    bool memoryOk = true;
    const auto add = [&out, &memoryOk](StringView prefix, StringView name,
                                       StringView value) noexcept {
        ShaderDefineSet::Entry entry;
        entry.nameOffset = out.text_.ByteCount();
        entry.nameBytes = prefix.ByteCount() + name.ByteCount();
        entry.valueOffset = entry.nameOffset + entry.nameBytes;
        entry.valueBytes = value.ByteCount();
        memoryOk = memoryOk && static_cast<bool>(out.text_.TryAppend(prefix)) &&
                   static_cast<bool>(out.text_.TryAppend(name)) &&
                   static_cast<bool>(out.text_.TryAppend(value)) &&
                   static_cast<bool>(out.entries_.TryPushBack(entry));
    };
    add(FormatPrefix, format.Id(), "1");
    add(StringView(), BackendDefine(format.backend), "1");
    add(StringView(), CompilerDefine(format.compiler.path), "1");
    add(StringView(), "ROCKS_SHADER_MODEL_MAJOR",
        Decimal(format.compiler.shaderModel.major, major));
    add(StringView(), "ROCKS_SHADER_MODEL_MINOR",
        Decimal(format.compiler.shaderModel.minor, minor));
    add(StringView(), "ROCKS_HLSL2021", hlsl2021 ? StringView("1") : StringView("0"));
    add(StringView(), stageName, "1");
    // 개발 전용 PS job의 진단 버퍼(7.2절 12항, 16.1절 SSD34 — 작성자 정의가 아니라 SC10이 넣는다).
    if (traits.debugBuffer && stage == ShaderStagePixel) {
        add(StringView(), "ROCKS_DEBUG_BUFFER", "1");
    }

    // 셰이더 타입이 wave 크기 32를 요구했다(Docs/Design/Polyte 13.6절). Platform.rsh가 이 정의가
    // 있을 때만 ROCKS_WAVE_SIZE_32를 만드므로, 요구를 적지 않은 타입은 컴파일되지 않는다.
    if ((traits.requiredFeatures & format.features & ShaderFeatureWaveSize32) != 0) {
        add(StringView(), "ROCKS_REQUIRES_WAVE_SIZE_32", "1");
    }

    for (const FeatureDefine& feature : FeatureDefines) {
        add(StringView(), StringView(feature.name),
            (format.features & feature.bit) != 0 ? StringView("1") : StringView("0"));
    }

    for (const PlatformClassDefine& platformClass : PlatformClassDefines) {
        add(StringView(), StringView(platformClass.name),
            (format.platformClasses & platformClass.bit) != 0 ? StringView("1") : StringView("0"));
    }

    for (usize tier = 0; tier < sizeof(CapabilityTierDefines) / sizeof(CapabilityTierDefines[0]);
         ++tier) {
        add(StringView(), StringView(CapabilityTierDefines[tier]),
            tier == static_cast<usize>(format.capabilityTier) ? StringView("1") : StringView("0"));
    }

    for (const ShaderDefine& define : jobDefines) {
        add(StringView(), define.name, define.value);
    }

    // 문자열이 다 자란 뒤에 view를 만든다(자라는 동안 주소가 바뀐다).
    for (const ShaderDefineSet::Entry& entry : out.entries_) {
        ShaderDefine define;
        define.name = StringView(out.text_.Data() + entry.nameOffset, entry.nameBytes);
        define.value = StringView(out.text_.Data() + entry.valueOffset, entry.valueBytes);
        memoryOk = memoryOk && static_cast<bool>(out.defines_.TryPushBack(define));
    }

    if (!memoryOk) {
        out.Reset();
        return MakeSourceStatus(ShaderSourceError::OutOfMemory, StringView(), 0, "out of memory");
    }

    out.defines_.Sort([](const ShaderDefine& left, const ShaderDefine& right) noexcept {
        return StringView::CompareBytes(left.name, right.name) < 0;
    });
    return ShaderSourceStatus{};
}

} // namespace rocks::shader
