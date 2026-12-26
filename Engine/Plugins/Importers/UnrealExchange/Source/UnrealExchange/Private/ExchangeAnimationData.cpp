#include "ExchangeAnimationData.h"

#include <Core/Diagnostics/Log.h>

#include "ExchangeCurve.h"

namespace rocks::exchange_detail {

namespace exchange_animation_data {

// UE 하위 객체 경로("/Game/A/Sk.Sk:Fast")에서 에셋과 하위 객체를 나누는 글자다.
constexpr char SubobjectSeparator = ':';

inline constexpr LogCategory LogUnrealExchangeAnimation{"UnrealExchangeAnimation"};

// UE EAnimLinkMethod 이름(AnimationLinkMethod 열거 순서)이다.
constexpr StringView LinkMethodNames[] = {"Absolute", "Relative", "Proportional"};

// UE EAnimAssetCurveFlags 비트(AnimCurveTypes.h)다.
constexpr int32 CurveEditableFlag = 0x04;
constexpr int32 CurveMetadataFlag = 0x10;
constexpr int32 CurveDisabledFlag = 0x40;

// UE ENotifyFilterType 이름 → ClipEventFilterType이다(없으면 기본값, 모르는 이름이면 false).
bool ReadFilterType(JsonValue value, ClipEventFilterType& out) noexcept {
    if (!value.IsValid()) {
        return true;
    }

    StringView name;
    if (!ReadString(value, name)) {
        return false;
    }

    if (name == "NoFiltering") {
        out = ClipEventFilterType::NoFiltering;
    } else if (name == "LOD") {
        out = ClipEventFilterType::Lod;
    } else {
        return false;
    }

    return true;
}

bool ReadEvent(JsonValue item, ClipImportEvent& event) noexcept {
    const JsonValue type = Member(item, "type");
    const JsonValue properties = Member(item, "properties");
    if (!OptFloat(Member(item, "time"), event.time) ||
        !OptFloat(Member(item, "duration"), event.duration) ||
        !ReadInt32(Member(item, "track"), event.track) ||
        !ReadString(Member(item, "name"), event.name) ||
        (!type.IsNull() && !ReadString(type, event.type)) ||
        !OptFloat(Member(item, "triggerChance"), event.triggerChance) ||
        !ReadBool(Member(item, "triggerOnDedicatedServer"), event.triggerOnDedicatedServer) ||
        !ReadBool(Member(item, "triggerOnFollower"), event.triggerOnFollower) ||
        !OptFloat(Member(item, "triggerWeightThreshold"), event.triggerWeightThreshold) ||
        !ReadFilterType(Member(item, "filterType"), event.filterType) ||
        !OptInt32(Member(item, "filterLod"), event.filterLod) ||
        !OptBool(Member(item, "immediate"), event.immediate) ||
        !ReadExchangeLink(item, event.linkMethod, event.linkSlot) ||
        (properties.IsValid() && !properties.IsNull() && !properties.IsObject())) {
        return false;
    }

    event.name = WithoutNone(event.name);
    event.droppedProperties = static_cast<uint32>(properties.IsObject() ? properties.Size() : 0);
    return true;
}

} // namespace exchange_animation_data

bool ReadExchangeLink(JsonValue item, AnimationLinkMethod& method, StringView& slot) noexcept {
    using namespace exchange_animation_data;
    if (const JsonValue value = Member(item, "linkMethod"); value.IsValid()) {
        constexpr usize Count = sizeof(LinkMethodNames) / sizeof(LinkMethodNames[0]);
        StringView name;
        const usize index = ReadString(value, name) ? FindName(LinkMethodNames, name) : Count;
        if (index == Count) {
            return false;
        }

        method = static_cast<AnimationLinkMethod>(index);
    }

    const JsonValue value = Member(item, "linkSlot");
    if (!value.IsValid() || value.IsNull()) {
        return true;
    }

    if (!ReadString(value, slot)) {
        return false;
    }

    slot = WithoutNone(slot);
    return true;
}

bool ReadExchangeCurveFlags(JsonValue item, ExchangeCurveFlags& out) noexcept {
    using namespace exchange_animation_data;
    int32 flags = 0;
    if (!ReadInt32(Member(item, "flags"), flags)) {
        return false;
    }

    out.editable = (flags & CurveEditableFlag) != 0;
    out.metadata = (flags & CurveMetadataFlag) != 0;
    out.disabled = (flags & CurveDisabledFlag) != 0;
    return true;
}

Result<void> ReadExchangeFloatCurves(ExchangeMeshContext& context, JsonValue data,
                                     Array<TangentCurve>& values,
                                     Array<ClipImportCurve>& curves) noexcept {
    const JsonValue items = Member(data, "curves");
    if (!OptArray(items)) {
        return context.Corrupt(0);
    }

    for (usize index = 0; index < items.Size(); ++index) {
        const JsonValue item = items.At(index);
        ClipImportCurve curve;
        ExchangeCurveFlags flags;
        if (!ReadString(Member(item, "name"), curve.name) || !ReadExchangeCurveFlags(item, flags)) {
            return context.Corrupt(index);
        }

        curve.editable = flags.editable;
        curve.metadata = flags.metadata;
        curve.disabled = flags.disabled;
        auto made = values.TryEmplaceBack(context.allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto read = ReadExchangeCurve(Member(item, "curve"), context.allocator, *made.Value());
            !read) {
            return read.Error() == ErrorCode::CorruptData ? context.Corrupt(index) : Move(read);
        }

        if (auto pushed = curves.TryPushBack(curve); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadExchangeEvents(ExchangeMeshContext& context, JsonValue data, StringView objectPath,
                                Array<ClipImportEvent>& events,
                                Array<StringView>& eventTracks) noexcept {
    using namespace exchange_animation_data;
    const JsonValue items = Member(data, "events");
    const JsonValue tracks = Member(data, "eventTracks");
    if (!OptArray(items) || !OptArray(tracks)) {
        return context.Corrupt(0);
    }

    usize missingFilters = 0;
    for (usize index = 0; index < items.Size(); ++index) {
        ClipImportEvent event;
        if (!ReadEvent(items.At(index), event)) {
            return context.Corrupt(index);
        }

        // 거르기 세 필드 이전 RocksExport 묶음이면 기본값을 쓰고 원인을 남긴다(7.2절 3).
        missingFilters += Member(items.At(index), "triggerWeightThreshold").IsValid() ? 0 : 1;
        if (auto pushed = events.TryPushBack(event); !pushed) {
            return pushed;
        }
    }

    if (missingFilters != 0) {
        Log::Warning(LogUnrealExchangeAnimation,
                     "Unreal animation {Path} has {Count} notify events without filter fields "
                     "(older RocksExport bundle); default thresholds and no LOD filtering are used",
                     objectPath, missingFilters);
    }

    for (usize index = 0; index < tracks.Size(); ++index) {
        StringView name;
        if (!ReadString(tracks.At(index), name)) {
            return context.Corrupt(index);
        }

        if (auto pushed = eventTracks.TryPushBack(name); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool ReadOwnBlendProfile(JsonValue settings, JsonValue reference, StringView& name,
                         StringView& foreign) noexcept {
    using namespace exchange_animation_data;
    if (!reference.IsValid() || reference.IsNull()) {
        return true;
    }

    StringView path;
    if (!ReadString(Member(reference, "objectPath"), path) || path.IsEmpty()) {
        return false;
    }

    // 스켈레톤이 없는 에셋은 임포트 서비스가 거부한다. 여기서는 짝이 맞지 않을 뿐이다.
    StringView skeleton;
    (void)ReadString(Member(Member(settings, "Skeleton"), "objectPath"), skeleton);
    const usize split = skeleton.ByteCount();
    const bool own = split != 0 && path.ByteCount() > split + 1 &&
                     path.Data()[split] == SubobjectSeparator &&
                     EqualsIgnoringAsciiCase(StringView(path.Data(), split), skeleton);
    if (own) {
        name = StringView(path.Data() + split + 1, path.ByteCount() - split - 1);
    } else {
        foreign = path;
    }

    return true;
}

} // namespace rocks::exchange_detail
