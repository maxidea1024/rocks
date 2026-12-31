#include <UnrealExchange/ExchangeAnimationBlend.h>
#include <UnrealExchange/ExchangeBlendSpaceSettings.h>
#include <Animation/Blend/AnimationBlend.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>

#include "ExchangeAnimationData.h"
#include "ExchangeMeshCommon.h"

// 교환 Blend Space → 애니메이션 블렌드 임포트 명세 변환이다(Docs/Design/UnrealExchange 23.6절).

namespace rocks {

namespace exchange_animation_blend {

using namespace exchange_detail;
using SettingRow = ExchangeBlendSpaceSettingRow;

inline constexpr LogCategory LogUnrealExchangeBlend{"UnrealExchangeBlend"};

// Rocks 열거자 이름(번역 EnumMap의 결과 — 열거 순서)이다.
constexpr StringView SmoothingNames[] = {"Average",   "Linear",      "Cubic",
                                         "EaseInOut", "Exponential", "Spring"};
static_assert(sizeof(SmoothingNames) / sizeof(SmoothingNames[0]) == AnimationBlendSmoothingCount,
              "smoothing names must list every AnimationBlendSmoothing value in order");
constexpr StringView RateAxisNames[] = {"None", "First", "Second"};
static_assert(sizeof(RateAxisNames) / sizeof(RateAxisNames[0]) == AnimationBlendRateAxisCount,
              "rate axis names must list every AnimationBlendRateAxis value in order");
constexpr StringView DiagonalNames[] = {"None", "Tangential", "Radial"};
static_assert(sizeof(DiagonalNames) / sizeof(DiagonalNames[0]) == AnimationBlendDiagonalCount,
              "diagonal names must list every AnimationBlendDiagonal value in order");
constexpr StringView EventModeNames[] = {"AllSamples", "HighestWeight", "None"};
static_assert(sizeof(EventModeNames) / sizeof(EventModeNames[0]) == AnimationBlendEventModeCount,
              "event mode names must list every AnimationBlendEventMode value in order");

// UE 분석 함수의 이름이다(PersonaBlendSpaceAnalysis.cpp의 FCoreBlendSpaceAnalysisFeature).
// AnimationBlendAnalysisFunction의 순서다.
constexpr StringView AnalysisFunctionNames[] = {
    "None",        "Position",         "DeltaPosition",  "Velocity", "AngularVelocity",
    "Orientation", "DeltaOrientation", "OrientationRate"};
static_assert(sizeof(AnalysisFunctionNames) / sizeof(AnalysisFunctionNames[0]) ==
                  AnimationBlendAnalysisFunctionCount,
              "analysis function names must list every AnimationBlendAnalysisFunction value in "
              "order");
// UE EAnalysisLinearAxis, EAnalysisEulerAxis, EAnalysisSpace, EEulerCalculationMethod의 값 이름이다
// (BlendSpaceAnalysis.h). Rocks 열거와 순서가 같다.
constexpr StringView AnalysisAxisNames[] = {"PlusX",  "PlusY",  "PlusZ",
                                            "MinusX", "MinusY", "MinusZ"};
static_assert(sizeof(AnalysisAxisNames) / sizeof(AnalysisAxisNames[0]) ==
                  AnimationBlendAnalysisAxisCount,
              "analysis axis names must list every AnimationBlendAnalysisAxis value in order");
constexpr StringView AnalysisAngleNames[] = {"Roll", "Pitch", "Yaw"};
static_assert(sizeof(AnalysisAngleNames) / sizeof(AnalysisAngleNames[0]) ==
                  AnimationBlendAnalysisAngleCount,
              "analysis angle names must list every AnimationBlendAnalysisAngle value in order");
constexpr StringView AnalysisSpaceNames[] = {"World", "Fixed", "Changing", "Moving"};
static_assert(sizeof(AnalysisSpaceNames) / sizeof(AnalysisSpaceNames[0]) ==
                  AnimationBlendAnalysisSpaceCount,
              "analysis space names must list every AnimationBlendAnalysisSpace value in order");
constexpr StringView AnalysisYawNames[] = {"AimDirection", "PointDirection"};
static_assert(sizeof(AnalysisYawNames) / sizeof(AnalysisYawNames[0]) ==
                  AnimationBlendAnalysisYawCount,
              "analysis yaw names must list every AnimationBlendAnalysisYaw value in order");

// UE EBlendSpacePerBoneBlendMode의 값 이름이다.
constexpr StringView ManualPerBoneMode = "ManualPerBoneOverride";
constexpr StringView ProfilePerBoneMode = "BlendProfile";

// exchangeClass의 축 수다.
constexpr usize AxisCountOf(ExchangeClass type) noexcept {
    return type == ExchangeClass::BlendSpace || type == ExchangeClass::AimOffsetBlendSpace ? 2 : 1;
}

// 없는 키는 그대로 둔다. 있으면 names의 이름이어야 하고, 그 번호가 열거 값이다.
template <class T, usize Count>
bool OptEnum(JsonValue value, const StringView (&names)[Count], T& out) noexcept {
    if (!value.IsValid()) {
        return true;
    }

    StringView name;
    const usize found = ReadString(value, name) ? FindName(names, name) : Count;
    if (found == Count) {
        return false;
    }

    out = static_cast<T>(found);
    return true;
}

} // namespace exchange_animation_blend

// ExchangeAnimationBlend::Build의 단계들이다.
struct ExchangeAnimationBlendBuilder : exchange_detail::ExchangeMeshContext {
    ExchangeAnimationBlend& out;
    const ExchangeAnimationBlendInput& input;

    Result<void> WarnRow(ExchangeBlendSpaceSettingRow row, StringView key) noexcept {
        return Warn(AssetDiagnosticCode::UnsupportedSetting, static_cast<uint64>(row), key);
    }

    Result<void> CorruptRow(ExchangeBlendSpaceSettingRow row) noexcept {
        return Corrupt(static_cast<uint64>(row));
    }

    // 축의 범위와 눈금이다(없으면 기본값 그대로).
    Result<void> ReadAxisRange(JsonValue item, BlendImportAxis& axis) noexcept {
        using namespace exchange_animation_blend;
        int32 divisions = static_cast<int32>(axis.gridDivisions);
        if (!OptString(Member(item, "DisplayName"), axis.name) ||
            !OptFloat(Member(item, "Min"), axis.min) || !OptFloat(Member(item, "Max"), axis.max) ||
            !OptInt32(Member(item, "GridNum"), divisions) ||
            !OptBool(Member(item, "SnapToGrid"), axis.snapToGrid) ||
            !OptBool(Member(item, "WrapInput"), axis.wrapInput)) {
            return CorruptRow(SettingRow::BlendParameters);
        }

        axis.name = WithoutNone(axis.name);
        const bool valid = divisions >= 1;
        axis.gridDivisions = valid ? static_cast<uint32>(divisions) : 1;
        return valid ? Result<void>::Success() : WarnRow(SettingRow::BlendParameters, "GridNum");
    }

    // 축의 완화다(없으면 기본값 그대로).
    Result<void> ReadAxisSmoothing(JsonValue item, BlendImportAxis& axis) noexcept {
        using namespace exchange_animation_blend;
        const bool read =
            OptFloat(Member(item, "InterpolationTime"), axis.smoothingTime) &&
            OptFloat(Member(item, "DampingRatio"), axis.dampingRatio) &&
            OptFloat(Member(item, "MaxSpeed"), axis.maxSpeed) &&
            OptEnum(Member(item, "InterpolationType"), SmoothingNames, axis.smoothing);
        return read ? Result<void>::Success() : CorruptRow(SettingRow::InterpolationParam);
    }

    // UE는 축마다의 값을 늘 세 칸 배열로 갖는다. 앞에서부터 축 수만큼만 쓴다.
    Result<void> ReadAxes(usize count) noexcept {
        using namespace exchange_animation_blend;
        const JsonValue root = out.translated_.Root();
        const JsonValue ranges = Member(root, "BlendParameters");
        const JsonValue smoothing = Member(root, "InterpolationParam");
        if (ranges.IsValid() && ranges.Size() < count) {
            return CorruptRow(SettingRow::BlendParameters);
        }

        if (smoothing.IsValid() && smoothing.Size() < count) {
            return CorruptRow(SettingRow::InterpolationParam);
        }

        for (usize index = 0; index < count; ++index) {
            BlendImportAxis axis;
            if (ranges.IsValid()) {
                if (auto read = ReadAxisRange(ranges.At(index), axis); !read) {
                    return read;
                }
            }

            if (smoothing.IsValid()) {
                if (auto read = ReadAxisSmoothing(smoothing.At(index), axis); !read) {
                    return read;
                }
            }

            if (auto pushed = out.axes_.TryPushBack(axis); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 표본 하나를 읽는다. 반전하는 표본이면 mirrored를 참으로 둔다.
    Result<void> ReadSample(JsonValue item, usize index, usize axisCount, bool& mirrored) noexcept {
        using namespace exchange_animation_blend;
        const JsonValue position = Member(item, "position");
        const JsonValue frameTime = Member(item, "singleFrameTime");
        BlendImportSample sample;
        float time = 0.0f;
        bool mirror = false;
        bool valid = false;
        const bool read =
            position.IsArray() && position.Size() == axisCount &&
            OptFloat(position.At(0), sample.position.x) &&
            (axisCount == 1 || OptFloat(position.At(1), sample.position.y)) &&
            Member(item, "rateScale").IsValid() &&
            OptFloat(Member(item, "rateScale"), sample.rateScale) && frameTime.IsValid() &&
            (frameTime.IsNull() || OptFloat(frameTime, time)) &&
            ReadBool(Member(item, "mirror"), mirror) && ReadBool(Member(item, "valid"), valid) &&
            OptBool(Member(item, "includeInAnalyzeAll"), sample.includeInAnalyzeAll);
        if (!read) {
            return Corrupt(index);
        }

        const JsonValue reference = Member(item, "clip");
        bool present = false;
        if (auto resolved = DumpReference(reference, sample.clip, present, index); !resolved) {
            return resolved;
        }

        // UE는 유효하지 않은 표본을 빼고 재생한다.
        if (!valid || !present) {
            StringView path = "SampleData";
            (void)ReadString(Member(reference, "objectPath"), path);
            Log::Warning(LogUnrealExchangeBlend,
                         "Unreal {Class} {Path} does not play sample {Sample} ({Clip}); the "
                         "sample is dropped",
                         ExchangeClassName(input.asset->exchangeClass), input.asset->objectPath,
                         index, path);
            return WarnRow(SettingRow::SampleData, path);
        }

        if (sample.clip.IsNull()) {
            return Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, index);
        }

        if (!frameTime.IsNull()) {
            sample.singleFrameTime = time;
        }

        mirrored = mirrored || mirror;
        return out.samples_.TryPushBack(sample);
    }

    Result<void> ReadSamples(usize axisCount) noexcept {
        using namespace exchange_animation_blend;
        const JsonValue samples = Member(input.asset->data, "samples");
        if (!samples.IsArray()) {
            return Corrupt(0);
        }

        bool mirrored = false;
        for (usize index = 0; index < samples.Size(); ++index) {
            if (auto read = ReadSample(samples.At(index), index, axisCount, mirrored); !read) {
                return read;
            }
        }

        // 표가 없으면 UE도 반전하지 않는다.
        const JsonValue table = Member(input.asset->settings, "MirrorDataTable");
        const bool hasTable = table.IsValid() && !table.IsNull();
        return mirrored && hasTable ? WarnRow(SettingRow::MirrorDataTable, "MirrorDataTable")
                                    : Result<void>::Success();
    }

    // 재생 속도를 맞출 축이다. 감싸는 축의 값은 속도가 아니라서 Rocks가 거부하므로 맞추지 않게
    // 한다.
    Result<void> ReadRateAxis(usize axisCount) noexcept {
        using namespace exchange_animation_blend;
        const JsonValue root = out.translated_.Root();
        AnimationBlendRateAxis& axis = out.spec_.rateAxis;
        const bool single = axisCount == 1;
        const SettingRow row =
            single ? SettingRow::ScaleAnimation : SettingRow::AxisToScaleAnimation;
        const StringView key = single ? "bScaleAnimation" : "AxisToScaleAnimation";
        if (single) {
            bool scale = false;
            if (!OptBool(Member(root, "ScaleAnimation"), scale)) {
                return CorruptRow(row);
            }

            axis = scale ? AnimationBlendRateAxis::First : AnimationBlendRateAxis::None;
        } else if (!OptEnum(Member(root, key), RateAxisNames, axis)) {
            return CorruptRow(row);
        }

        if (axis == AnimationBlendRateAxis::None) {
            return Result<void>::Success();
        }

        const usize index = axis == AnimationBlendRateAxis::First ? 0 : 1;
        if (!out.axes_[index].wrapInput) {
            return Result<void>::Success();
        }

        axis = AnimationBlendRateAxis::None;
        return WarnRow(row, key);
    }

    bool HasBoneSpeed(StringView bone) const noexcept {
        for (const BlendImportBoneSpeed& speed : out.boneSpeeds_) {
            if (EqualsIgnoringAsciiCase(speed.bone, bone)) {
                return true;
            }
        }

        return false;
    }

    // 본별 속도다. 겹친 본은 앞 항목만 쓴다. UE가 무엇을 쓰는지는 정해져 있지 않다(순서를 지키지
    // 않는 정렬 뒤의 첫 항목이다). 0보다 작은 속도는 UE도 0처럼 곧바로 바꾸는 값이라 0으로 옮긴다.
    Result<void> ReadBoneSpeeds() noexcept {
        using namespace exchange_animation_blend;
        const JsonValue items = Member(out.translated_.Root(), "ManualPerBoneOverrides");
        bool dropped = false;
        for (usize index = 0; items.IsValid() && index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            BlendImportBoneSpeed speed;
            if (!OptString(Member(Member(item, "BoneReference"), "BoneName"), speed.bone) ||
                !OptFloat(Member(item, "InterpolationSpeedPerSec"), speed.speed)) {
                return CorruptRow(SettingRow::ManualPerBoneOverrides);
            }

            speed.bone = WithoutNone(speed.bone);
            speed.speed = speed.speed < 0.0f ? 0.0f : speed.speed;
            if (speed.bone.IsEmpty() || HasBoneSpeed(speed.bone)) {
                dropped = true;
                continue;
            }

            if (auto pushed = out.boneSpeeds_.TryPushBack(speed); !pushed) {
                return pushed;
            }
        }

        return dropped ? WarnRow(SettingRow::ManualPerBoneOverrides, "ManualPerBoneOverrides")
                       : Result<void>::Success();
    }

    // 본별 속도를 정하는 프로필과 그 속도다. 프로필이 없으면 UE도 속도를 쓰지 않는다.
    Result<void> ReadBoneProfile() noexcept {
        using namespace exchange_animation_blend;
        const JsonValue settings = input.asset->settings;
        const JsonValue value = Member(settings, "PerBoneBlendProfile");
        StringView foreign;
        float speed = 0.0f;
        if (!ReadOwnBlendProfile(settings, Member(value, "BlendProfile"), out.spec_.boneProfile,
                                 foreign) ||
            !OptFloat(Member(value, "TargetWeightInterpolationSpeedPerSec"), speed)) {
            return CorruptRow(SettingRow::PerBoneBlendProfile);
        }

        if (!foreign.IsEmpty()) {
            Log::Warning(LogUnrealExchangeBlend,
                         "Unreal {Class} {Path} smooths its samples with {Profile}, which is not a "
                         "blend profile of its own skeleton; the blend now uses no profile",
                         ExchangeClassName(input.asset->exchangeClass), input.asset->objectPath,
                         foreign);
            return WarnRow(SettingRow::PerBoneBlendProfile, "PerBoneBlendProfile");
        }

        out.spec_.boneProfileSpeed = out.spec_.boneProfile.IsEmpty() ? 0.0f : speed;
        return Result<void>::Success();
    }

    // 두 방식 가운데 UE가 고른 것만 읽는다.
    Result<void> ReadPerBone() noexcept {
        using namespace exchange_animation_blend;
        StringView mode = ManualPerBoneMode;
        if (!OptString(Member(out.translated_.Root(), "PerBoneBlendMode"), mode)) {
            return CorruptRow(SettingRow::PerBoneBlendMode);
        }

        if (mode == ManualPerBoneMode) {
            return ReadBoneSpeeds();
        }

        return mode == ProfilePerBoneMode ? ReadBoneProfile()
                                          : CorruptRow(SettingRow::PerBoneBlendMode);
    }

    Result<void> ReadSettings() noexcept {
        using namespace exchange_animation_blend;
        const JsonValue root = out.translated_.Root();
        AnimationBlendImportSpec& spec = out.spec_;
        if (!OptFloat(Member(root, "TargetWeightInterpolationSpeedPerSec"), spec.weightSpeed)) {
            return CorruptRow(SettingRow::WeightSpeed);
        }

        const struct {
            StringView key;
            bool& value;
            SettingRow row;
        } flags[] = {
            {"TargetWeightInterpolationEaseInOut", spec.weightEaseInOut,
             SettingRow::WeightEaseInOut},
            {"AllowMeshSpaceBlending", spec.meshSpaceBoneBlend, SettingRow::MeshSpaceBlending},
            {"InterpolateUsingGrid", spec.useGrid, SettingRow::InterpolateUsingGrid},
            {"Loop", spec.loop, SettingRow::Loop},
            {"AllowMarkerBasedSync", spec.markerSync, SettingRow::MarkerBasedSync},
            {"ShouldMatchSyncPhases", spec.matchMarkerPhases, SettingRow::MatchSyncPhases},
        };
        for (const auto& flag : flags) {
            if (!OptBool(Member(root, flag.key), flag.value)) {
                return CorruptRow(flag.row);
            }
        }

        if (!OptEnum(Member(root, "PreferredTriangulationDirection"), DiagonalNames,
                     spec.diagonal)) {
            return CorruptRow(SettingRow::TriangulationDirection);
        }

        if (!OptEnum(Member(root, "NotifyTriggerMode"), EventModeNames, spec.eventMode)) {
            return CorruptRow(SettingRow::NotifyTriggerMode);
        }

        return TranslatedReference(Member(root, "Skeleton"), spec.skeleton,
                                   static_cast<uint64>(SettingRow::Skeleton));
    }

    // 편집기의 미리 보기가 쓰는 에셋이다. 없어도 재생에는 지장이 없으므로 비우고 알린다.
    Result<void> ReadPreviewAsset(JsonValue value, ExchangeBlendSpaceSettingRow row,
                                  AssetId& id) noexcept {
        bool present = false;
        if (auto read = DumpReference(value, id, present, static_cast<uint64>(row)); !read) {
            return read;
        }

        if (!present || !id.IsNull()) {
            return Result<void>::Success();
        }

        StringView path;
        (void)exchange_detail::ReadString(exchange_detail::Member(value, "objectPath"), path);
        return Warn(AssetDiagnosticCode::MissingUnrealDependency, static_cast<uint64>(row), path);
    }

    // 축 하나의 분석 설정이다. 함수가 쓰지 않는 값은 추출이 쓰지 않으므로 기본값이다.
    Result<void> ReadAnalysisItem(JsonValue item, BlendImportAnalysis& analysis) noexcept {
        using namespace exchange_animation_blend;
        if (item.IsNull()) {
            return Result<void>::Success();
        }

        StringView function;
        if (!ReadString(Member(item, "function"), function)) {
            return CorruptRow(SettingRow::AnalysisProperties);
        }

        // UE의 플러그인은 분석 함수를 더할 수 있다. 엔진의 함수만 옮긴다.
        const usize found = FindName(AnalysisFunctionNames, function);
        if (found == AnimationBlendAnalysisFunctionCount) {
            Log::Warning(LogUnrealExchangeBlend,
                         "Unreal {Class} {Path} measures an axis with {Function}, which is not an "
                         "engine function; the axis is not analyzed",
                         ExchangeClassName(input.asset->exchangeClass), input.asset->objectPath,
                         function);
            return WarnRow(SettingRow::AnalysisProperties, function);
        }

        analysis.function = static_cast<AnimationBlendAnalysisFunction>(found);
        const struct {
            StringView key;
            StringView& name;
        } names[] = {{"bone", analysis.bone},
                     {"socket", analysis.socket},
                     {"spaceBone", analysis.spaceBone},
                     {"spaceSocket", analysis.spaceSocket}};
        for (const auto& name : names) {
            if (!OptString(Member(item, name.key), name.name)) {
                return CorruptRow(SettingRow::AnalysisProperties);
            }

            name.name = WithoutNone(name.name);
        }

        const bool read =
            OptEnum(Member(item, "axis"), AnalysisAxisNames, analysis.axis) &&
            OptEnum(Member(item, "angle"), AnalysisAngleNames, analysis.angle) &&
            OptEnum(Member(item, "space"), AnalysisSpaceNames, analysis.space) &&
            OptFloat(Member(item, "startFraction"), analysis.startFraction) &&
            OptFloat(Member(item, "endFraction"), analysis.endFraction) &&
            OptEnum(Member(item, "boneForward"), AnalysisAxisNames, analysis.boneForward) &&
            OptEnum(Member(item, "boneRight"), AnalysisAxisNames, analysis.boneRight) &&
            OptEnum(Member(item, "characterForward"), AnalysisAxisNames,
                    analysis.characterForward) &&
            OptEnum(Member(item, "characterUp"), AnalysisAxisNames, analysis.characterUp) &&
            OptEnum(Member(item, "yawFrom"), AnalysisYawNames, analysis.yawFrom);
        return read ? Result<void>::Success() : CorruptRow(SettingRow::AnalysisProperties);
    }

    // 편집기 전용 값이다(23.6절). 이 값이 생기기 전에 내보낸 묶음에는 data의 두 키가 없다.
    Result<void> ReadEditorValues(usize axisCount) noexcept {
        using namespace exchange_animation_blend;
        AnimationBlendImportSpec& spec = out.spec_;
        if (auto read = ReadPreviewAsset(Member(input.asset->settings, "PreviewSkeletalMesh"),
                                         SettingRow::PreviewSkeletalMesh, spec.previewMesh);
            !read) {
            return read;
        }

        const JsonValue data = input.asset->data;
        if (auto read = ReadPreviewAsset(Member(data, "previewBaseClip"),
                                         SettingRow::PreviewBasePose, spec.previewBaseClip);
            !read) {
            return read;
        }

        const JsonValue items = Member(data, "analysis");
        if (!items.IsValid()) {
            return Result<void>::Success();
        }

        if (!items.IsArray() || items.Size() != axisCount) {
            return CorruptRow(SettingRow::AnalysisProperties);
        }

        bool hasAnalysis = false;
        for (usize index = 0; index < axisCount; ++index) {
            BlendImportAnalysis analysis;
            if (auto read = ReadAnalysisItem(items.At(index), analysis); !read) {
                return read;
            }

            hasAnalysis = hasAnalysis || analysis.function != AnimationBlendAnalysisFunction::None;
            if (auto pushed = out.analysis_.TryPushBack(analysis); !pushed) {
                return pushed;
            }
        }

        // 재는 축이 없으면 비워 둔다. 비어 있는 것이 기본값이다.
        if (hasAnalysis) {
            spec.analysis = out.analysis_.View();
        }

        return Result<void>::Success();
    }

    Result<void> Run() noexcept {
        using namespace exchange_animation_blend;
        const usize axisCount = AxisCountOf(input.asset->exchangeClass);
        int32 written = 0;
        if (!ReadInt32(Member(input.asset->data, "axisCount"), written) ||
            written != static_cast<int32>(axisCount)) {
            return Corrupt(0);
        }

        if (auto done = ReadAxes(axisCount); !done) {
            return done;
        }

        if (auto done = ReadSamples(axisCount); !done) {
            return done;
        }

        if (auto done = ReadRateAxis(axisCount); !done) {
            return done;
        }

        if (auto done = ReadPerBone(); !done) {
            return done;
        }

        if (auto done = ReadSettings(); !done) {
            return done;
        }

        if (auto done = ReadEditorValues(axisCount); !done) {
            return done;
        }

        // 배열이 다 자란 뒤 span을 잇는다.
        AnimationBlendImportSpec& spec = out.spec_;
        spec.axes = out.axes_.View();
        spec.samples = out.samples_.View();
        spec.boneWeightSpeeds = out.boneSpeeds_.View();
        spec.replaceSettingsOnReimport = true;
        return Result<void>::Success();
    }
};

bool IsExchangeBlendSpace(ExchangeClass type) noexcept {
    return type == ExchangeClass::BlendSpace || type == ExchangeClass::BlendSpace1D ||
           type == ExchangeClass::AimOffsetBlendSpace ||
           type == ExchangeClass::AimOffsetBlendSpace1D;
}

ExchangeAnimationBlend::ExchangeAnimationBlend(Allocator& allocator) noexcept
    : allocator_(&allocator), translated_(allocator), axes_(allocator), samples_(allocator),
      boneSpeeds_(allocator), analysis_(allocator), warnings_(allocator) {
}

Result<void> ExchangeAnimationBlend::Build(const ExchangeAnimationBlendInput& input,
                                           ExchangeMeshFailure& failure) noexcept {
    failure = ExchangeMeshFailure{};
    if (input.asset == nullptr || input.registry == nullptr || input.registry->Names() == nullptr ||
        !IsExchangeBlendSpace(input.asset->exchangeClass) || started_) {
        failure.code = AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    started_ = true;
    ExchangeAnimationBlendBuilder builder{{failure, *allocator_, *input.registry, input.access,
                                           input.references, *input.registry->Names(), warnings_},
                                          *this,
                                          input};
    if (auto done = builder.Translate(input.asset->settings, ExchangeBlendSpaceSettingRows(),
                                      input.asset->exchangeClass, translated_);
        !done) {
        return done;
    }

    return builder.Run();
}

} // namespace rocks
