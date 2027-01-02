#include <AssetRuntime/AssetDiagnosticCode.h>
#include <UnrealExchange/ExchangeAnimMontageSettings.h>
#include <UnrealExchange/ExchangeAnimationComposition.h>
#include <Core/Diagnostics/Log.h>

#include "ExchangeAnimationData.h"
#include "ExchangeMeshCommon.h"

// 교환 AnimMontage → 컴포지션 임포트 명세 변환이다(Docs/Design/UnrealExchange 21.6절).

namespace rocks {

namespace exchange_animation_composition {

// UE FTimeStretchCurve(TimeStretchCurve.h)의 기본값이다.
constexpr float DefaultStretchSamplingRate = 60.0f;
constexpr float DefaultStretchValuePrecision = 0.01f;

using namespace exchange_detail;
using SettingRow = ExchangeAnimMontageSettingRow;

inline constexpr LogCategory LogUnrealExchangeComposition{"UnrealExchangeComposition"};

// Rocks 열거자 이름(번역 EnumMap의 결과 — BlendEasing 열거 순서)이다.
constexpr StringView EasingNames[] = {
    "Linear",        "Cubic",         "Hermite",        "Sinusoidal",       "QuadraticInOut",
    "CubicInOut",    "QuarticInOut",  "QuinticInOut",   "CircularIn",       "CircularOut",
    "CircularInOut", "ExponentialIn", "ExponentialOut", "ExponentialInOut", "Custom"};
static_assert(sizeof(EasingNames) / sizeof(EasingNames[0]) == BlendEasingCount,
              "easing names must list every BlendEasing value in order");

// Rocks 열거자 이름(번역 EnumMap의 결과 — CompositionBlendMode 열거 순서)이다.
constexpr StringView BlendModeNames[] = {"Standard", "Inertial"};
static_assert(sizeof(BlendModeNames) / sizeof(BlendModeNames[0]) == CompositionBlendModeCount,
              "blend mode names must list every CompositionBlendMode value in order");

// 반드시 있어야 하는 실수다.
bool ReadFloat(JsonValue value, float& out) noexcept {
    return value.IsValid() && OptFloat(value, out);
}

} // namespace exchange_animation_composition

// ExchangeAnimationComposition::Build의 단계들이다.
struct ExchangeAnimationCompositionBuilder : exchange_detail::ExchangeMeshContext {
    ExchangeAnimationComposition& out;
    const ExchangeAnimationCompositionInput& input;

    Result<void> WarnRow(ExchangeAnimMontageSettingRow row, StringView key) noexcept {
        return Warn(AssetDiagnosticCode::UnsupportedSetting, static_cast<uint64>(row), key);
    }

    Result<void> ReadSegment(JsonValue item) noexcept {
        using namespace exchange_animation_composition;
        const usize position = out.segments_.Size();
        CompositionImportSegment segment;
        int32 loops = 0;
        if (!ReadFloat(Member(item, "clipStartTime"), segment.clipStartTime) ||
            !ReadFloat(Member(item, "clipEndTime"), segment.clipEndTime) ||
            !ReadFloat(Member(item, "playRate"), segment.playRate) ||
            !ReadInt32(Member(item, "loopCount"), loops) || loops < 0) {
            return Corrupt(position);
        }

        segment.loopCount = static_cast<uint32>(loops);
        bool present = false;
        if (auto read = DumpReference(Member(item, "clip"), segment.clip, present, position);
            !read) {
            return read;
        }

        // 세그먼트를 빼면 뒤의 시간이 모두 밀리므로 빼고 진행하지 않는다.
        if (!present) {
            return Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, position);
        }

        StringView className;
        if (!ReadString(Member(item, "class"), className)) {
            return Corrupt(position);
        }

        if (className != ExchangeClassName(ExchangeClass::AnimSequence)) {
            Log::Warning(LogUnrealExchangeComposition,
                         "Unreal AnimMontage {Path} uses a {Class} in segment {Segment}; only "
                         "AnimSequence segments can be imported",
                         input.asset->objectPath, className, position);
            return Fail(AssetDiagnosticCode::UnsupportedAsset, ErrorCode::Unsupported, position);
        }

        if (segment.clip.IsNull()) {
            return Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, position);
        }

        return out.segments_.TryPushBack(segment);
    }

    Result<void> ReadTracks() noexcept {
        using namespace exchange_animation_composition;
        const JsonValue tracks = Member(input.asset->data, "slotTracks");
        if (!tracks.IsArray()) {
            return Corrupt(0);
        }

        for (usize index = 0; index < tracks.Size(); ++index) {
            const JsonValue item = tracks.At(index);
            const JsonValue segments = Member(item, "segments");
            CompositionImportTrack track;
            if (!ReadString(Member(item, "slot"), track.slot) || !segments.IsArray()) {
                return Corrupt(index);
            }

            track.slot = WithoutNone(track.slot);
            for (usize at = 0; at < segments.Size(); ++at) {
                if (auto read = ReadSegment(segments.At(at)); !read) {
                    return read;
                }
            }

            if (auto pushed = out.tracks_.TryPushBack(track); !pushed) {
                return pushed;
            }

            if (auto pushed = out.segmentCounts_.TryPushBack(segments.Size()); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // UE FName처럼 대소문자를 가리지 않고 그 이름의 섹션이 있는지 본다.
    bool HasSection(StringView name) const noexcept {
        for (const CompositionImportSection& section : out.sections_) {
            if (EqualsIgnoringAsciiCase(section.name, name)) {
                return true;
            }
        }

        return false;
    }

    Result<void> ReadSections() noexcept {
        using namespace exchange_animation_composition;
        const JsonValue sections = Member(input.asset->data, "sections");
        if (!sections.IsArray()) {
            return Corrupt(0);
        }

        for (usize index = 0; index < sections.Size(); ++index) {
            const JsonValue item = sections.At(index);
            const JsonValue next = Member(item, "nextSection");
            CompositionImportSection section;
            int32 metadata = 0;
            if (!ReadString(Member(item, "name"), section.name) ||
                !ReadFloat(Member(item, "startTime"), section.startTime) ||
                (!next.IsNull() && !ReadString(next, section.nextSection)) ||
                !OptInt32(Member(item, "metadataCount"), metadata) ||
                !ReadExchangeLink(item, section.linkMethod, section.linkSlot)) {
                return Corrupt(index);
            }

            section.name = WithoutNone(section.name);
            section.nextSection = WithoutNone(section.nextSection);
            if (metadata != 0) {
                if (auto warned = WarnRow(SettingRow::CompositeSections, section.name); !warned) {
                    return warned;
                }
            }

            if (auto pushed = out.sections_.TryPushBack(section); !pushed) {
                return pushed;
            }
        }

        // UE는 없는 섹션을 가리키는 연결을 끝으로 재생한다. Rocks는 그런 에셋을 거부하므로 끊는다.
        for (CompositionImportSection& section : out.sections_) {
            if (section.nextSection.IsEmpty() || HasSection(section.nextSection)) {
                continue;
            }

            Log::Warning(
                LogUnrealExchangeComposition,
                "Unreal AnimMontage {Path} links section {Section} to {Next}, which does not "
                "exist; the section now ends the composition, as in Unreal Engine",
                input.asset->objectPath, section.name, section.nextSection);
            section.nextSection = {};
            if (auto warned = WarnRow(SettingRow::CompositeSections, section.name); !warned) {
                return warned;
            }
        }

        return Result<void>::Success();
    }

    // 블렌드 하나를 번역 문서에서 읽는다. key는 UE 프로퍼티 이름이다(없으면 기본값 그대로).
    Result<void> ReadBlend(StringView key, ExchangeAnimMontageSettingRow row,
                           CompositionImportBlend& blend) noexcept {
        using namespace exchange_animation_composition;
        const uint64 detail = static_cast<uint64>(row);
        const JsonValue value = Member(out.translated_.Root(), key);
        if (!value.IsValid()) {
            return Result<void>::Success();
        }

        if (!OptFloat(Member(value, "BlendTime"), blend.time)) {
            return Corrupt(detail);
        }

        if (const JsonValue option = Member(value, "BlendOption"); option.IsValid()) {
            StringView name;
            const usize easing =
                ReadString(option, name) ? FindName(EasingNames, name) : BlendEasingCount;
            if (easing == BlendEasingCount) {
                return Corrupt(detail);
            }

            blend.easing = static_cast<BlendEasing>(easing);
        }

        // 원문의 참조를 본다: 커브가 원래 없는 것과 references에 없는 것을 가른다.
        bool present = false;
        if (auto read = DumpReference(Member(Member(input.asset->settings, key), "CustomCurve"),
                                      blend.customCurve, present, detail);
            !read) {
            return read;
        }

        // UE는 커브 없는 Custom을 Linear로 재생한다.
        if (blend.easing == BlendEasing::Custom && !present) {
            blend.easing = BlendEasing::Linear;
            return WarnRow(row, key);
        }

        return Result<void>::Success();
    }

    // 블렌드 방식이다(없으면 기본값 그대로).
    Result<void> ReadBlendMode(StringView key, ExchangeAnimMontageSettingRow row,
                               CompositionImportBlend& blend) noexcept {
        using namespace exchange_animation_composition;
        const JsonValue value = Member(out.translated_.Root(), key);
        if (!value.IsValid()) {
            return Result<void>::Success();
        }

        StringView name;
        const usize mode =
            ReadString(value, name) ? FindName(BlendModeNames, name) : CompositionBlendModeCount;
        if (mode == CompositionBlendModeCount) {
            return Corrupt(static_cast<uint64>(row));
        }

        blend.mode = static_cast<CompositionBlendMode>(mode);
        return Result<void>::Success();
    }

    // 스켈레톤의 프로필을 가리키는 경로에서 이름을 읽는다. 다른 스켈레톤의 프로필은 비우고
    // 알린다(21.8절 — 이름이 같은 다른 프로필을 쓰지 않게 한다).
    Result<void> ReadBlendProfile(StringView key, ExchangeAnimMontageSettingRow row,
                                  CompositionImportBlend& blend) noexcept {
        using namespace exchange_animation_composition;
        const JsonValue settings = input.asset->settings;
        StringView foreign;
        if (!ReadOwnBlendProfile(settings, Member(settings, key), blend.boneProfile, foreign)) {
            return Corrupt(static_cast<uint64>(row));
        }

        if (!foreign.IsEmpty()) {
            Log::Warning(
                LogUnrealExchangeComposition,
                "Unreal AnimMontage {Path} blends with {Profile}, which is not a blend profile "
                "of its own skeleton; the blend now uses no profile",
                input.asset->objectPath, foreign);
            return WarnRow(row, key);
        }

        return Result<void>::Success();
    }

    // Rocks는 시간 늘이기 커브를 UE의 기본 설정으로만 굽는다. 다른 설정이면 알린다.
    Result<void> CheckStretchBake() noexcept {
        using namespace exchange_animation_composition;
        const JsonValue bake = Member(input.asset->settings, "TimeStretchCurve");
        float samplingRate = DefaultStretchSamplingRate;
        float valuePrecision = DefaultStretchValuePrecision;
        if (!OptFloat(Member(bake, "SamplingRate"), samplingRate) ||
            !OptFloat(Member(bake, "CurveValueMinPrecision"), valuePrecision)) {
            return Corrupt(static_cast<uint64>(SettingRow::TimeStretchCurve));
        }

        const bool isDefault = samplingRate == DefaultStretchSamplingRate &&
                               valuePrecision == DefaultStretchValuePrecision;
        return isDefault ? Result<void>::Success()
                         : WarnRow(SettingRow::TimeStretchCurve, "TimeStretchCurve");
    }

    // 동기 그룹과, 마커를 뽑을 트랙의 슬롯이다. 그룹이 없으면 둘 다 비운다.
    Result<void> ReadSync(JsonValue root) noexcept {
        using namespace exchange_animation_composition;
        constexpr auto SlotRow = static_cast<uint64>(SettingRow::SyncSlotIndex);
        StringView group;
        if (!OptString(Member(root, "SyncGroup"), group)) {
            return Corrupt(static_cast<uint64>(SettingRow::SyncGroup));
        }

        int32 slot = 0;
        if (!OptInt32(Member(root, "SyncSlotIndex"), slot)) {
            return Corrupt(SlotRow);
        }

        group = WithoutNone(group);
        if (group.IsEmpty()) {
            return Result<void>::Success();
        }

        out.spec_.syncGroup = group;
        if (slot >= 0 && static_cast<usize>(slot) < out.tracks_.Size()) {
            out.spec_.syncSlot = out.tracks_[static_cast<usize>(slot)].slot;
            return Result<void>::Success();
        }

        // UE는 이런 AnimMontage를 동기 그룹에 넣지 않는다. 슬롯을 비우면 첫 트랙을 쓴다.
        Log::Warning(LogUnrealExchangeComposition,
                     "Unreal AnimMontage {Path} syncs with slot {Slot}, which does not exist; the "
                     "composition now syncs with its first slot",
                     input.asset->objectPath, slot);
        return WarnRow(SettingRow::SyncSlotIndex, "SyncSlotIndex");
    }

    // 트랙, 섹션, 이벤트다.
    Result<void> ReadContent() noexcept {
        if (auto read = ReadTracks(); !read) {
            return read;
        }

        if (auto read = ReadSections(); !read) {
            return read;
        }

        return exchange_detail::ReadExchangeEvents(
            *this, input.asset->data, input.asset->objectPath, out.events_, out.eventTracks_);
    }

    // 부모의 클립 하나를 바꾸는 항목이다.
    Result<void> ReadSubstitution(JsonValue source, JsonValue target) noexcept {
        using namespace exchange_animation_composition;
        constexpr auto Detail = static_cast<uint64>(SettingRow::AssetMappingTable);
        CompositionImportSubstitution item;
        bool hasSource = false;
        bool hasTarget = false;
        if (auto read = DumpReference(source, item.source, hasSource, Detail); !read) {
            return read;
        }

        if (auto read = DumpReference(target, item.target, hasTarget, Detail); !read) {
            return read;
        }

        // UE는 대상이 없는 항목의 클립을 바꾸지 않는다.
        if (!hasSource || !hasTarget) {
            return Result<void>::Success();
        }

        if (item.source.IsNull() || item.target.IsNull()) {
            StringView path;
            (void)ReadString(Member(item.source.IsNull() ? source : target, "objectPath"), path);
            Log::Warning(LogUnrealExchangeComposition,
                         "Unreal AnimMontage {Path} replaces a clip of its parent, but {Clip} was "
                         "not imported; the composition keeps the clip of the parent",
                         input.asset->objectPath, path);
            return WarnRow(SettingRow::AssetMappingTable, path);
        }

        // UE는 같은 클립의 항목 가운데 처음 것을 쓴다.
        for (const CompositionImportSubstitution& earlier : out.substitutions_) {
            if (earlier.source == item.source) {
                return Result<void>::Success();
            }
        }

        return item.source == item.target ? Result<void>::Success()
                                          : out.substitutions_.TryPushBack(item);
    }

    // 부모의 클립 대신 쓸 클립이다(UE UAssetMappingTable의 하위 객체 덤프 — 21.9절).
    Result<void> ReadSubstitutions() noexcept {
        using namespace exchange_animation_composition;
        const JsonValue table = Member(input.asset->settings, "AssetMappingTable");
        if (!table.IsValid() || table.IsNull()) {
            return Result<void>::Success();
        }

        const JsonValue properties = Member(table, "properties");
        const JsonValue items = Member(properties, "MappedAssets");
        if (!properties.IsObject() || !OptArray(items)) {
            return Corrupt(static_cast<uint64>(SettingRow::AssetMappingTable));
        }

        for (usize index = 0; index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            if (auto read =
                    ReadSubstitution(Member(item, "SourceAsset"), Member(item, "TargetAsset"));
                !read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    // UE가 부모에서 자식에 복사하는 설정이다. 자식이면 읽지 않는다.
    Result<void> ReadInheritedSettings() noexcept {
        using namespace exchange_animation_composition;
        const JsonValue root = out.translated_.Root();
        AnimationCompositionImportSpec& spec = out.spec_;
        if (!OptFloat(Member(root, "BlendOutTriggerTime"), spec.blendOutTriggerTime)) {
            return Corrupt(static_cast<uint64>(SettingRow::BlendOutTriggerTime));
        }

        if (!OptFloat(Member(root, "RateScale"), spec.rateScale)) {
            return Corrupt(static_cast<uint64>(SettingRow::RateScale));
        }

        if (auto read = ReadBlend("BlendIn", SettingRow::BlendIn, spec.blendIn); !read) {
            return read;
        }

        if (auto read = ReadBlend("BlendOut", SettingRow::BlendOut, spec.blendOut); !read) {
            return read;
        }

        return ReadSync(root);
    }

    // UE가 자식에 복사하지 않는 설정과 스켈레톤이다.
    Result<void> ReadOwnSettings() noexcept {
        using namespace exchange_animation_composition;
        const JsonValue root = out.translated_.Root();
        AnimationCompositionImportSpec& spec = out.spec_;
        if (!OptBool(Member(root, "EnableAutoBlendOut"), spec.autoBlendOut)) {
            return Corrupt(static_cast<uint64>(SettingRow::EnableAutoBlendOut));
        }

        if (auto read = ReadBlendMode("BlendModeIn", SettingRow::BlendModeIn, spec.blendIn);
            !read) {
            return read;
        }

        if (auto read = ReadBlendMode("BlendModeOut", SettingRow::BlendModeOut, spec.blendOut);
            !read) {
            return read;
        }

        if (auto read =
                ReadBlendProfile("BlendProfileIn", SettingRow::BlendProfileIn, spec.blendIn);
            !read) {
            return read;
        }

        if (auto read =
                ReadBlendProfile("BlendProfileOut", SettingRow::BlendProfileOut, spec.blendOut);
            !read) {
            return read;
        }

        // 시간 늘이기는 그 이름의 커브가 있을 때만 UE가 쓴다.
        StringView stretch;
        if (!OptString(Member(root, "TimeStretchCurveName"), stretch)) {
            return Corrupt(static_cast<uint64>(SettingRow::TimeStretchCurveName));
        }

        for (const ClipImportCurve& curve : out.curves_) {
            if (EqualsIgnoringAsciiCase(curve.name, stretch)) {
                spec.timeStretchCurve = curve.name;
            }
        }

        // 자식은 부모의 커브를 쓰므로 굽는 설정은 부모에서 본다.
        if (!spec.timeStretchCurve.IsEmpty() && spec.parent.IsNull()) {
            if (auto checked = CheckStretchBake(); !checked) {
                return checked;
            }
        }

        return TranslatedReference(Member(root, "Skeleton"), spec.skeleton,
                                   static_cast<uint64>(SettingRow::Skeleton));
    }

    // 배열이 다 자란 뒤 span과 커브 포인터를 잇는다.
    void Finish() noexcept {
        AnimationCompositionImportSpec& spec = out.spec_;
        spec.replaceSettingsOnReimport = true;
        spec.substitutions = out.substitutions_.View();
        if (!spec.parent.IsNull()) {
            return;
        }

        usize start = 0;
        for (usize index = 0; index < out.tracks_.Size(); ++index) {
            const usize count = out.segmentCounts_[index];
            out.tracks_[index].segments =
                Span<const CompositionImportSegment>(out.segments_.Data() + start, count);
            start += count;
        }

        for (usize index = 0; index < out.curves_.Size(); ++index) {
            out.curves_[index].curve = &out.curveValues_[index];
        }

        spec.tracks = out.tracks_.View();
        spec.sections = out.sections_.View();
        spec.curves = out.curves_.View();
        spec.events = out.events_.View();
        spec.eventTracks = out.eventTracks_.View();
    }
};

ExchangeAnimationComposition::ExchangeAnimationComposition(Allocator& allocator) noexcept
    : allocator_(&allocator), translated_(allocator), segments_(allocator), tracks_(allocator),
      segmentCounts_(allocator), sections_(allocator), curveValues_(allocator), curves_(allocator),
      events_(allocator), eventTracks_(allocator), substitutions_(allocator), warnings_(allocator) {
}

Result<void> ExchangeAnimationComposition::Build(const ExchangeAnimationCompositionInput& input,
                                                 ExchangeMeshFailure& failure) noexcept {
    failure = ExchangeMeshFailure{};
    if (input.asset == nullptr || input.registry == nullptr || input.registry->Names() == nullptr ||
        input.asset->exchangeClass != ExchangeClass::AnimMontage || started_) {
        failure.code = AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    started_ = true;
    ExchangeAnimationCompositionBuilder builder{{failure, *allocator_, *input.registry,
                                                 input.access, input.references,
                                                 *input.registry->Names(), warnings_},
                                                *this,
                                                input};
    if (auto done = builder.Translate(input.asset->settings, ExchangeAnimMontageSettingRows(),
                                      ExchangeClass::AnimMontage, translated_);
        !done) {
        return done;
    }

    bool hasParent = false;
    if (auto done = builder.DumpReference(
            exchange_detail::Member(input.asset->settings, "ParentAsset"), spec_.parent, hasParent,
            static_cast<uint64>(ExchangeAnimMontageSettingRow::ParentAsset));
        !done) {
        return done;
    }

    // 옮겨지지 않은 부모는 계획이 알렸다. UE가 복사해 둔 내용으로 독립 컴포지션이 된다.
    const bool isChild = !spec_.parent.IsNull();
    if (auto done = isChild ? builder.ReadSubstitutions() : builder.ReadContent(); !done) {
        return done;
    }

    // 자식도 읽는다: 시간 늘이기는 이 목록에 있는 이름만 쓴다.
    if (auto done = exchange_detail::ReadExchangeFloatCurves(builder, input.asset->data,
                                                             curveValues_, curves_);
        !done) {
        return done;
    }

    if (!isChild) {
        if (auto done = builder.ReadInheritedSettings(); !done) {
            return done;
        }
    }

    if (auto done = builder.ReadOwnSettings(); !done) {
        return done;
    }

    builder.Finish();
    return Result<void>::Success();
}

} // namespace rocks
