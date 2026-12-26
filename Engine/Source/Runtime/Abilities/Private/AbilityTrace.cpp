#include "AbilityTrace.h"

#include "AbilityGrant.h"
#include "AbilitySystemState.h"
#include "AbilityText.h"
#include "EffectSpecState.h"

#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/AbilityEvent.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTraceTypes.h>
#include <Base/Endian.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <TraceCapture/TraceChannel.h>
#include <TraceCapture/TraceEventType.h>
#include <TraceCapture/TraceSession.h>
#include <TraceCapture/TraceWrite.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks {

namespace {

TraceChannel AbilityTraceChannel{"abilities", "Ability effects and abilities of the game"};

// 두 형의 고정부가 함께 시작하는 자리다(little-endian).
constexpr usize TickOffset = 0;
constexpr usize GameTimeOffset = 8;
constexpr usize ComponentSlotOffset = 16;
constexpr usize ComponentGenerationOffset = 20;
constexpr usize NumberOffset = 24;
constexpr usize LevelOffset = 32;
constexpr usize AbilityFixedBytes = 36;
// 효과에만 있다.
constexpr usize StacksOffset = 36;
constexpr usize InhibitedOffset = 40;
constexpr usize EffectFixedBytes = 41;

constexpr TraceField EffectFields[] = {
    {"tick", TraceFieldType::UInt64, TickOffset},
    {"gameTime", TraceFieldType::Float64, GameTimeOffset},
    {"componentSlot", TraceFieldType::UInt32, ComponentSlotOffset},
    {"componentGeneration", TraceFieldType::UInt32, ComponentGenerationOffset},
    {"effect", TraceFieldType::UInt64, NumberOffset},
    {"level", TraceFieldType::Float32, LevelOffset},
    {"stacks", TraceFieldType::UInt32, StacksOffset},
    {"inhibited", TraceFieldType::Bool, InhibitedOffset},
    {"event", TraceFieldType::String, TraceField::Variable},
    {"detail", TraceFieldType::String, TraceField::Variable},
    {"owner", TraceFieldType::String, TraceField::Variable},
    {"instigator", TraceFieldType::String, TraceField::Variable},
    {"asset", TraceFieldType::String, TraceField::Variable},
};

constexpr TraceField AbilityFields[] = {
    {"tick", TraceFieldType::UInt64, TickOffset},
    {"gameTime", TraceFieldType::Float64, GameTimeOffset},
    {"componentSlot", TraceFieldType::UInt32, ComponentSlotOffset},
    {"componentGeneration", TraceFieldType::UInt32, ComponentGenerationOffset},
    {"ability", TraceFieldType::UInt64, NumberOffset},
    {"level", TraceFieldType::Float32, LevelOffset},
    {"event", TraceFieldType::String, TraceField::Variable},
    {"detail", TraceFieldType::String, TraceField::Variable},
    {"cause", TraceFieldType::String, TraceField::Variable},
    {"owner", TraceFieldType::String, TraceField::Variable},
    {"asset", TraceFieldType::String, TraceField::Variable},
};

TraceEventType EffectTraceType{"Abilities.Effect", AbilityTraceChannel, EffectFixedBytes,
                               EffectFields};
TraceEventType AbilityTraceType{"Abilities.Ability", AbilityTraceChannel, AbilityFixedBytes,
                                AbilityFields};

// 형의 고정부다. 자리의 시작은 두 형이 같다.
template <usize Bytes>
struct FixedPart {
    FixedPart(const detail::AbilitySystemState& owner, uint64 number, float level) noexcept {
        const ObjectHandle component = owner.Component().Handle();
        Set<uint64>(TickOffset, platform::MonotonicTicks());
        Set<uint64>(GameTimeOffset, platform::BitCast<uint64>(owner.Effects().Now()));
        Set<uint32>(ComponentSlotOffset, component.slot);
        Set<uint32>(ComponentGenerationOffset, component.generation);
        Set<uint64>(NumberOffset, number);
        Set<uint32>(LevelOffset, platform::BitCast<uint32>(level));
    }

    template <class T>
    void Set(usize offset, T value) noexcept {
        StoreLittleEndian<T>(bytes + offset, value);
    }

    uint8 bytes[Bytes] = {};
};

// 기록 하나에 적는 이름이다. 넘치면 글자 사이에서 잘린다.
class NameText {
public:
    NameText() noexcept : text_(Span<char>(storage_)) {
    }

    StringBuilderBase& Builder() noexcept {
        return text_;
    }

    TraceVariablePart Part() const noexcept {
        return TraceVariablePart::FromString(text_.View());
    }

private:
    static constexpr usize MaxBytes = 256;

    char storage_[MaxBytes];
    FixedStringBuilder text_;
};

// 효과의 일이다. 적지 않는 일이면 비었다.
StringView NameOf(AbilityEffectEventKind kind) noexcept {
    switch (kind) {
    case AbilityEffectEventKind::Applied:
        return "Applied";
    case AbilityEffectEventKind::Executed:
        return "Executed";
    case AbilityEffectEventKind::StacksChanged:
        return "StacksChanged";
    case AbilityEffectEventKind::TimeChanged:
        return "TimeChanged";
    case AbilityEffectEventKind::DurationEnded:
        return "DurationEnded";
    case AbilityEffectEventKind::InhibitionChanged:
        return "InhibitionChanged";
    case AbilityEffectEventKind::Blocked:
        return "Refused";
    case AbilityEffectEventKind::Removed:
        return "Removed";
    case AbilityEffectEventKind::Restored:
        return "Restored";
    case AbilityEffectEventKind::AppliedToTarget:
    case AbilityEffectEventKind::ExecutedOnTarget:
        return {};
    }

    return {};
}

StringView NameOf(AbilityEffectRemoval removal) noexcept {
    switch (removal) {
    case AbilityEffectRemoval::None:
        return {};
    case AbilityEffectRemoval::Expired:
        return "Expired";
    case AbilityEffectRemoval::Removed:
        return "Removed";
    case AbilityEffectRemoval::Overflow:
        return "Overflow";
    case AbilityEffectRemoval::TagConditions:
        return "TagConditions";
    case AbilityEffectRemoval::ComponentLeft:
        return "ComponentLeft";
    case AbilityEffectRemoval::Restored:
        return "Restored";
    }

    return {};
}

StringView NameOf(AbilityEventKind kind) noexcept {
    switch (kind) {
    case AbilityEventKind::Granted:
        return "Granted";
    case AbilityEventKind::Removed:
        return "Removed";
    case AbilityEventKind::Activated:
        return "Activated";
    case AbilityEventKind::Committed:
        return "Committed";
    case AbilityEventKind::Failed:
        return "Failed";
    case AbilityEventKind::Ended:
        return "Ended";
    }

    return {};
}

StringView NameOf(AbilityStartCause cause) noexcept {
    switch (cause) {
    case AbilityStartCause::Code:
        return "Code";
    case AbilityStartCause::Passive:
        return "Passive";
    case AbilityStartCause::Event:
        return "Event";
    case AbilityStartCause::TagAdded:
        return "TagAdded";
    case AbilityStartCause::TagPresent:
        return "TagPresent";
    case AbilityStartCause::Input:
        return "Input";
    }

    return {};
}

// 효과의 기록 하나다.
struct EffectRecord {
    StringView event{};
    StringView detail{};
    uint64 serial = 0;
    float level = 0.0f;
    uint32 stacks = 0;
    bool inhibited = false;
};

void WriteEffect(const detail::AbilitySystemState& owner, const EffectRecord& record,
                 const AbilityEffectContext& context, const AbilityEffectTemplate& data) noexcept {
    FixedPart<EffectFixedBytes> fixed(owner, record.serial, record.level);
    fixed.Set<uint32>(StacksOffset, record.stacks);
    fixed.bytes[InhibitedOffset] = record.inhibited ? 1 : 0;
    const AbilitySystemComponent& component = owner.Component();
    NameText actor;
    AppendObjectName(component.GetWorld(), component.GetOwner(), actor.Builder());
    NameText instigator;
    AppendObjectName(component.GetWorld(), context.instigator, instigator.Builder());
    NameText asset;
    asset.Builder().Append(data.name.View());
    const TraceVariablePart parts[] = {TraceVariablePart::FromString(record.event),
                                       TraceVariablePart::FromString(record.detail), actor.Part(),
                                       instigator.Part(), asset.Part()};
    (void)TraceWrite(EffectTraceType, fixed, parts);
}

} // namespace

Result<void> RegisterAbilityTraceTypes(TraceSession& session) noexcept {
    if (auto channel = session.RegisterChannel(AbilityTraceChannel, false); !channel) {
        return channel;
    }

    auto registered = session.RegisterEventType(EffectTraceType);
    if (registered) {
        registered = session.RegisterEventType(AbilityTraceType);
        if (!registered) {
            (void)session.UnregisterEventType(EffectTraceType);
        }
    }

    if (!registered) {
        (void)session.UnregisterChannel(AbilityTraceChannel);
    }

    return registered;
}

Result<void> UnregisterAbilityTraceTypes(TraceSession& session) noexcept {
    // 하나가 실패해도 나머지를 내린다. 첫 오류를 돌려준다.
    auto ability = session.UnregisterEventType(AbilityTraceType);
    auto effect = session.UnregisterEventType(EffectTraceType);
    auto channel = session.UnregisterChannel(AbilityTraceChannel);
    if (!ability) {
        return ability;
    }

    return effect ? Move(channel) : Move(effect);
}

namespace detail {

void TraceEffect(const AbilitySystemState& owner, const AbilityEffectEvent& event) noexcept {
    if (!AbilityTraceChannel.IsEnabled()) {
        return;
    }

    const StringView name = NameOf(event.kind);
    if (name.IsEmpty()) {
        return;
    }

    const bool blocked = event.kind == AbilityEffectEventKind::Blocked;
    WriteEffect(owner,
                {.event = name,
                 .detail = blocked
                               ? StringView(AbilityEffectRefusalName(AbilityEffectRefusal::Immune))
                               : NameOf(event.removal),
                 .serial = event.effect.serial,
                 .level = event.level,
                 .stacks = event.stacks,
                 .inhibited = event.inhibited},
                event.context, event.data);
}

void TraceRefusedEffect(const AbilitySystemState& owner, const EffectSpecState& spec, uint32 stacks,
                        AbilityEffectRefusal refusal) noexcept {
    if (!AbilityTraceChannel.IsEnabled() || refusal == AbilityEffectRefusal::Immune) {
        return;
    }

    WriteEffect(owner,
                {.event = "Refused",
                 .detail = AbilityEffectRefusalName(refusal),
                 .level = spec.level,
                 .stacks = stacks},
                spec.context, spec.Effect());
}

void TraceAbility(const AbilitySystemState& owner, const AbilityEvent& event,
                  const AbilityGrant& grant) noexcept {
    if (!AbilityTraceChannel.IsEnabled()) {
        return;
    }

    const bool failed = event.kind == AbilityEventKind::Failed;
    StringView detail;
    if (failed) {
        detail = AbilityFailureName(event.failure);
    } else if (event.cancelled) {
        detail = "Cancelled";
    }

    const FixedPart<AbilityFixedBytes> fixed(owner, grant.serial, grant.level);
    const AbilitySystemComponent& component = owner.Component();
    NameText actor;
    AppendObjectName(component.GetWorld(), component.GetOwner(), actor.Builder());
    NameText asset;
    AppendAbilityName(component.GetWorld(), grant, asset.Builder());
    const StringView cause =
        failed || event.kind == AbilityEventKind::Activated ? NameOf(event.cause) : StringView();
    const TraceVariablePart parts[] = {
        TraceVariablePart::FromString(NameOf(event.kind)), TraceVariablePart::FromString(detail),
        TraceVariablePart::FromString(cause), actor.Part(), asset.Part()};
    (void)TraceWrite(AbilityTraceType, fixed, parts);
}

} // namespace detail
} // namespace rocks
