#include <AssetRuntime/AssetDiagnosticCode.h>
#include <UnrealExchange/ExchangeAnimSequenceSettings.h>
#include <UnrealExchange/ExchangeAnimationClip.h>
#include <string.h>

#include "ExchangeAnimationAttributes.h"
#include "ExchangeAnimationData.h"
#include "ExchangeCurve.h"
#include "ExchangeMeshCommon.h"

// 교환 애니메이션 클립 → 클립 임포트 명세 변환이다(Docs/Design/UnrealExchange 7.2절).

namespace rocks {

namespace exchange_animation_clip {

using namespace exchange_detail;
using SettingRow = ExchangeAnimSequenceSettingRow;

// 변환 커브의 채널 수(이동·회전·크기 x·y·z)다.
constexpr usize TransformChannels = 9;
// 성분 blob의 components다(이동·크기 셋, 회전 넷 — 7.1절 1번).
constexpr uint64 VectorComponents = 3;
constexpr uint64 RotationComponents = 4;
// Rocks 열거자 이름(번역 EnumMap·Enum의 결과 — 열거 순서)이다.
constexpr StringView AdditiveTypeNames[] = {"None", "LocalSpace", "MeshSpaceRotation"};
constexpr StringView BasePoseNames[] = {"None", "RefPose", "Scaled", "Frame", "LocalFrame"};
constexpr StringView RootLockNames[] = {"RefPose", "FirstFrame", "Zero"};
constexpr StringView InterpolationNames[] = {"Linear", "Step"};
// 성분 blob은 little-endian f32를 패딩 없이 이어 쓴 것이다(3.3절). 지원 대상은 모두
// little-endian이라 메모리 배치 그대로 복사한다.
static_assert(sizeof(Vec3) == VectorComponents * sizeof(float) &&
                  sizeof(Quat) == RotationComponents * sizeof(float),
              "Vec3 and Quat must be packed float components to copy f32 blob bytes");

} // namespace exchange_animation_clip

// ExchangeAnimationClip::Build의 단계들이다.
struct ExchangeAnimationClipBuilder : exchange_detail::ExchangeMeshContext {
    ExchangeAnimationClip& clip;
    const ExchangeAnimationClipInput& input;

    // 성분 blob 하나(f32 × components)를 out 뒤에 더한다. start·count는 더한 범위다.
    template <class T>
    Result<void> ReadComponent(JsonValue reference, uint64 components, Array<T>& out, usize& start,
                               usize& count, uint64 detail) noexcept {
        using namespace exchange_animation_clip;
        const usize blob = FindAssetBlob(*input.asset, reference);
        if (blob == input.asset->blobs.Size() ||
            input.asset->blobs[blob].layout != ExchangeBlobLayout::F32 ||
            input.asset->blobs[blob].components != components ||
            input.blobs[blob].Size() != input.asset->blobs[blob].count * sizeof(T)) {
            return Corrupt(detail);
        }

        start = out.Size();
        count = static_cast<usize>(input.asset->blobs[blob].count);
        const Span<const uint8> bytes = input.blobs[blob];
        for (usize at = 0; at < count; ++at) {
            T value;
            memcpy(&value, bytes.Data() + at * sizeof(T), sizeof(T));
            if (auto pushed = out.TryPushBack(value); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadSource() noexcept {
        using namespace exchange_animation_clip;
        const JsonValue data = input.asset->data;
        const JsonValue rate = Member(data, "frameRate");
        int32 numerator = 0;
        int32 denominator = 0;
        uint64 frames = 0;
        if (!ReadInt32(Member(rate, "numerator"), numerator) ||
            !ReadInt32(Member(rate, "denominator"), denominator) ||
            !ReadUInt(Member(data, "frameCount"), frames) ||
            frames > NumericLimits<uint32>::Max()) {
            return Corrupt(0);
        }

        auto made = FrameRate::TryCreate(numerator, denominator);
        if (!made) {
            return Corrupt(0);
        }

        clip.spec_.frameRate = made.Value();
        clip.spec_.frameCount = static_cast<uint32>(frames);
        const JsonValue tracks = Member(data, "boneTracks");
        if (!tracks.IsArray()) {
            return Corrupt(0);
        }

        for (usize index = 0; index < tracks.Size(); ++index) {
            const JsonValue item = tracks.At(index);
            ExchangeAnimationClip::TrackParts parts;
            if (!ReadString(Member(item, "bone"), parts.bone)) {
                return Corrupt(index);
            }

            if (auto read =
                    ReadComponent(Member(item, "translation"), VectorComponents, clip.vectors_,
                                  parts.translationStart, parts.translationCount, index);
                !read) {
                return read;
            }

            if (auto read =
                    ReadComponent(Member(item, "rotation"), RotationComponents, clip.rotations_,
                                  parts.rotationStart, parts.rotationCount, index);
                !read) {
                return read;
            }

            if (auto read = ReadComponent(Member(item, "scale"), VectorComponents, clip.vectors_,
                                          parts.scaleStart, parts.scaleCount, index);
                !read) {
                return read;
            }

            if (auto pushed = clip.trackParts_.TryPushBack(parts); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 교환 FRichCurve 객체(7.1절 2번)를 out에 옮긴다.
    Result<void> ReadTangentCurve(JsonValue object, TangentCurve& out, uint64 detail) noexcept {
        auto read = exchange_detail::ReadExchangeCurve(object, allocator, out);
        if (!read && read.Error() == ErrorCode::CorruptData) {
            return Corrupt(detail);
        }

        return read;
    }

    Result<void> ReadCurves() noexcept {
        using namespace exchange_animation_clip;
        if (auto read =
                ReadExchangeFloatCurves(*this, input.asset->data, clip.curveValues_, clip.curves_);
            !read) {
            return read;
        }

        const JsonValue transforms = Member(input.asset->data, "transformCurves");
        if (!OptArray(transforms)) {
            return Corrupt(0);
        }

        for (usize index = 0; index < transforms.Size(); ++index) {
            const JsonValue item = transforms.At(index);
            const JsonValue channels = Member(item, "channels");
            ClipImportTransformCurve curve;
            ExchangeCurveFlags flags;
            if (!ReadString(Member(item, "name"), curve.name) ||
                !ReadExchangeCurveFlags(item, flags) || !channels.IsArray() ||
                channels.Size() != TransformChannels) {
                return Corrupt(index);
            }

            curve.editable = flags.editable;
            curve.metadata = flags.metadata;
            curve.disabled = flags.disabled;

            for (usize channel = 0; channel < TransformChannels; ++channel) {
                auto made = clip.transformChannels_.TryEmplaceBack(allocator);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                if (auto read = ReadTangentCurve(channels.At(channel), *made.Value(), index);
                    !read) {
                    return read;
                }
            }

            if (auto pushed = clip.transformCurves_.TryPushBack(curve); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 속성이 없는 옛 묶음은 설정에 남은 수만 안다(7.2절 9번).
    Result<void> ReadAttributes() noexcept {
        using namespace exchange_animation_clip;
        AnimationClipImportSpec& spec = clip.spec_;
        const JsonValue data = input.asset->data;
        if (!Member(data, "attributes").IsValid()) {
            const JsonValue old = Member(clip.translated_.Root(), "AttributeCurves");
            spec.skippedAttributeCount = static_cast<uint32>(old.IsArray() ? old.Size() : 0);
            return Result<void>::Success();
        }

        const double length = spec.frameRate.AsSeconds(
            FrameTime(FrameNumber(static_cast<int32>(math::Min(spec.frameCount, ClipMaxFrames)))));
        return ReadExchangeAttributes(*this, data, input.asset->objectPath,
                                      static_cast<float>(length), clip.attributeValues_,
                                      clip.attributes_, spec.skippedAttributeCount);
    }

    Result<void> ReadEvents() noexcept {
        using namespace exchange_animation_clip;
        if (auto read = ReadExchangeEvents(*this, input.asset->data, input.asset->objectPath,
                                           clip.events_, clip.eventTracks_);
            !read) {
            return read;
        }

        const JsonValue markers = Member(input.asset->data, "syncMarkers");
        if (!OptArray(markers)) {
            return Corrupt(0);
        }

        for (usize index = 0; index < markers.Size(); ++index) {
            const JsonValue item = markers.At(index);
            ClipImportSyncMarker marker;
            if (!ReadString(Member(item, "name"), marker.name) ||
                !OptFloat(Member(item, "time"), marker.time) ||
                !ReadInt32(Member(item, "track"), marker.track)) {
                return Corrupt(index);
            }

            if (auto pushed = clip.syncMarkers_.TryPushBack(marker); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 번역한 enum 이름(Rocks 열거자 이름)을 번호로 읽는다(없으면 그대로).
    template <usize Count, class Enum>
    bool ReadEnum(JsonValue value, const StringView (&names)[Count], Enum& out) noexcept {
        using namespace exchange_animation_clip;
        StringView name;
        if (!value.IsValid()) {
            return true;
        }

        const usize index = ReadString(value, name) ? FindName(names, name) : Count;
        if (index == Count) {
            return false;
        }

        out = static_cast<Enum>(index);
        return true;
    }

    Result<void> ReadSettings() noexcept {
        using namespace exchange_animation_clip;
        const JsonValue root = clip.translated_.Root();
        AnimationClipImportSpec& spec = clip.spec_;
        struct Check {
            bool ok;
            SettingRow row;
        };

        const Check checks[] = {
            {ReadEnum(Member(root, "AdditiveAnimType"), AdditiveTypeNames, spec.additive.type),
             SettingRow::AdditiveAnimType},
            {ReadEnum(Member(root, "RefPoseType"), BasePoseNames, spec.additive.basePose),
             SettingRow::RefPoseType},
            {OptInt32(Member(root, "RefFrameIndex"), spec.additive.basePoseFrame),
             SettingRow::RefFrameIndex},
            {OptString(Member(root, "RetargetSource"), spec.retargetSource),
             SettingRow::RetargetSource},
            {ReadEnum(Member(root, "Interpolation"), InterpolationNames, spec.interpolation),
             SettingRow::Interpolation},
            {OptBool(Member(root, "EnableRootMotion"), spec.rootMotion.enable),
             SettingRow::EnableRootMotion},
            {ReadEnum(Member(root, "RootMotionRootLock"), RootLockNames, spec.rootMotion.rootLock),
             SettingRow::RootMotionRootLock},
            {OptBool(Member(root, "ForceRootLock"), spec.rootMotion.forceRootLock),
             SettingRow::ForceRootLock},
            {OptBool(Member(root, "UseNormalizedRootMotionScale"),
                     spec.rootMotion.useNormalizedScale),
             SettingRow::UseNormalizedRootMotionScale},
            {OptFloat(Member(root, "RateScale"), spec.rateScale), SettingRow::RateScale},
            {OptBool(Member(root, "Loop"), spec.loop), SettingRow::Loop},
            {OptArray(Member(root, "AttributeCurves")), SettingRow::AttributeCurves},
        };

        for (const Check& check : checks) {
            if (!check.ok) {
                return Corrupt(static_cast<uint64>(check.row));
            }
        }

        spec.retargetSource = WithoutNone(spec.retargetSource);
        if (auto read = ReadTargetRate(Member(root, "PlatformTargetFrameRate")); !read) {
            return read;
        }

        if (auto read = TranslatedReference(Member(root, "Skeleton"), spec.skeleton,
                                            static_cast<uint64>(SettingRow::Skeleton));
            !read) {
            return read;
        }

        return TranslatedReference(Member(root, "RefPoseSeq"), spec.additive.basePoseClip,
                                   static_cast<uint64>(SettingRow::RefPoseSeq));
    }

    // UE FPerPlatformFrameRate `{Default: {Numerator, Denominator}, PerPlatform}`다.
    Result<void> ReadTargetRate(JsonValue value) noexcept {
        using namespace exchange_animation_clip;
        constexpr uint64 Detail = static_cast<uint64>(SettingRow::PlatformTargetFrameRate);
        if (!value.IsValid()) {
            return Result<void>::Success();
        }

        const JsonValue fallback = Member(value, "Default");
        const JsonValue platforms = Member(value, "PerPlatform");
        int32 numerator = 0;
        int32 denominator = 0;
        if (!ReadInt32(Member(fallback, "Numerator"), numerator) ||
            !ReadInt32(Member(fallback, "Denominator"), denominator) || !OptArray(platforms)) {
            return Corrupt(Detail);
        }

        auto made = FrameRate::TryCreate(numerator, denominator);
        if (!made) {
            return Corrupt(Detail);
        }

        clip.spec_.targetFrameRate = made.Value();
        return platforms.Size() != 0 ? Warn(AssetDiagnosticCode::UnsupportedSetting, Detail,
                                            "PlatformTargetFrameRate")
                                     : Result<void>::Success();
    }

    void Finish() noexcept {
        using namespace exchange_animation_clip;
        for (const ExchangeAnimationClip::TrackParts& parts : clip.trackParts_) {
            ClipImportTrack track;
            track.bone = parts.bone;
            track.translation = Span<const Vec3>(clip.vectors_.Data() + parts.translationStart,
                                                 parts.translationCount);
            track.rotation =
                Span<const Quat>(clip.rotations_.Data() + parts.rotationStart, parts.rotationCount);
            track.scale =
                Span<const Vec3>(clip.vectors_.Data() + parts.scaleStart, parts.scaleCount);
            (void)clip.tracks_.TryPushBack(track);
        }

        for (usize index = 0; index < clip.curves_.Size(); ++index) {
            clip.curves_[index].curve = &clip.curveValues_[index];
        }

        for (usize index = 0; index < clip.transformCurves_.Size(); ++index) {
            clip.transformCurves_[index].channels = Span<const TangentCurve>(
                clip.transformChannels_.Data() + index * TransformChannels, TransformChannels);
        }

        AnimationClipImportSpec& spec = clip.spec_;
        spec.tracks = clip.tracks_.View();
        spec.curves = clip.curves_.View();
        spec.transformCurves = clip.transformCurves_.View();
        spec.attributes = clip.attributes_.View();
        spec.events = clip.events_.View();
        spec.syncMarkers = clip.syncMarkers_.View();
        spec.eventTracks = clip.eventTracks_.View();
        spec.replaceSettingsOnReimport = true;
    }
};

ExchangeAnimationClip::ExchangeAnimationClip(Allocator& allocator) noexcept
    : allocator_(&allocator), translated_(allocator), trackParts_(allocator), vectors_(allocator),
      rotations_(allocator), tracks_(allocator), curveValues_(allocator), curves_(allocator),
      transformChannels_(allocator), transformCurves_(allocator), attributeValues_(allocator),
      attributes_(allocator), events_(allocator), syncMarkers_(allocator), eventTracks_(allocator),
      warnings_(allocator) {
}

Result<void> ExchangeAnimationClip::Build(const ExchangeAnimationClipInput& input,
                                          ExchangeMeshFailure& failure) noexcept {
    failure = ExchangeMeshFailure{};
    if (input.asset == nullptr || input.registry == nullptr || input.registry->Names() == nullptr ||
        input.asset->exchangeClass != ExchangeClass::AnimSequence ||
        input.blobs.Size() != input.asset->blobs.Size() || started_) {
        failure.code = AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    started_ = true;
    ExchangeAnimationClipBuilder builder{{failure, *allocator_, *input.registry, input.access,
                                          input.references, *input.registry->Names(), warnings_},
                                         *this,
                                         input};
    if (auto done = builder.Translate(input.asset->settings, ExchangeAnimSequenceSettingRows(),
                                      ExchangeClass::AnimSequence, translated_);
        !done) {
        return done;
    }

    if (auto done = builder.ReadSource(); !done) {
        return done;
    }

    // 트랙 수만큼 미리 잡아 Finish의 추가가 실패하지 않게 한다.
    if (auto reserved = tracks_.TryReserve(trackParts_.Size()); !reserved) {
        return reserved;
    }

    if (auto done = builder.ReadCurves(); !done) {
        return done;
    }

    if (auto done = builder.ReadAttributes(); !done) {
        return done;
    }

    if (auto done = builder.ReadEvents(); !done) {
        return done;
    }

    if (auto done = builder.ReadSettings(); !done) {
        return done;
    }

    builder.Finish();
    return Result<void>::Success();
}

} // namespace rocks
