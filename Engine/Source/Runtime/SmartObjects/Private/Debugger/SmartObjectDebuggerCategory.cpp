#include "SmartObjectDebuggerCategory.h"

#include "../SmartObjectEntranceCheck.h"
#include "../SmartObjectEntrancePlace.h"
#include "../SmartObjectsSettingsRegistration.h"

#include <Ai/ActorNavAgent.h>
#include <Base/InitializerList.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <SmartObjects/SmartObjectActorUser.generated.h>
#include <SmartObjects/SmartObjectActorUser.h>
#include <SmartObjects/SmartObjectEntranceResult.h>
#include <SmartObjects/SmartObjectSlotEntrance.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <SmartObjects/SmartObjectTemplate.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagValues.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// SmartObjectDebuggerCategory::Keys의 차례다.
constexpr usize TagsKey = 0;
constexpr usize SlotsKey = 1;
constexpr usize EntrancesKey = 2;

constexpr Color OffColor(128, 128, 128);
constexpr Color ShapeColor(255, 255, 0);
constexpr Color FreeColor(50, 205, 50);
constexpr Color ClaimedColor(255, 215, 0);
constexpr Color OccupiedColor(255, 0, 0);
constexpr Color SlotDisabledColor(168, 168, 168);
constexpr Color ObjectDisabledColor(0, 0, 0);

constexpr Vec3d ObjectHalfExtent(50.0, 50.0, 50.0);
// 바닥에 묻히지 않게 그리는 높이다.
constexpr Vec3d SlotLift(0.0, 0.0, 2.0);
constexpr float SlotRadius = 40.0f;
constexpr float StateRadius = 30.0f;
constexpr double SlotArrowLength = 80.0;
constexpr double EntranceArrowLength = 40.0;
// 확인한 위치가 입구에서 이보다 멀면 둘을 잇는다(cm). 바닥에 맞춘 위치는 늘 바닥에서 1cm 위다.
constexpr double MovedEntranceDistance = 2.0;
constexpr usize ObjectNameBytes = 128;

bool IsInView(const GameplayDebuggerContext& context, const Vec3d& location) noexcept {
    const Vec3d offset = location - context.viewLocation;
    const double distance = SmartObjectDebuggerDistance();
    return offset.LengthSquared() <= distance * distance &&
           Dot(offset, context.viewDirection) >= 0.0;
}

Color SlotColor(const SmartObjectSubsystem& objects, SmartObjectSlotHandle slot) noexcept {
    if (!objects.IsEnabled(slot.object)) {
        return ObjectDisabledColor;
    }

    if (!objects.IsSlotEnabled(slot)) {
        return SlotDisabledColor;
    }

    const auto state = objects.SlotState(slot);
    if (state && state.Value() == SmartObjectSlotState::Claimed) {
        return ClaimedColor;
    }

    return state && state.Value() == SmartObjectSlotState::Occupied ? OccupiedColor : FreeColor;
}

// "Bench.Large, Bench.Red"를 붙인다.
void AppendTags(const tags::TagIdSet& set, StringBuilderBase& out) noexcept {
    StringView separator;
    for (const tags::TagId tag : set.Tags()) {
        out.Append(separator).Append(set.Dictionary().Name(tag));
        separator = ", ";
    }
}

} // namespace

SmartObjectDebuggerCategory::SmartObjectDebuggerCategory(Allocator& allocator) noexcept
    : objects_(allocator), reasons_(allocator), text_(allocator) {
}

Span<const GameplayDebuggerKey> SmartObjectDebuggerCategory::Keys() noexcept {
    static constexpr GameplayDebuggerKey keys[] = {
        {.key = input::Key::I, .shift = true, .help = "Show or hide the tags of smart objects"},
        {.key = input::Key::O, .shift = true, .help = "Show or hide the slots of smart objects"},
        {.key = input::Key::P, .shift = true, .help = "Show or hide the slot entrances"}};
    return Span<const GameplayDebuggerKey>(keys);
}

void SmartObjectDebuggerCategory::OnKey(const GameplayDebuggerContext&, usize key) noexcept {
    if (key == TagsKey) {
        showsTags_ = !showsTags_;
    } else if (key == SlotsKey) {
        showsSlots_ = !showsSlots_;
        // 입구는 자리에 딸려 보인다.
        showsEntrances_ = showsEntrances_ && showsSlots_;
    } else if (key == EntrancesKey) {
        showsEntrances_ = !showsEntrances_;
        showsSlots_ = showsSlots_ || showsEntrances_;
        canCheckEntrances_.Reset();
    }
}

void SmartObjectDebuggerCategory::Collect(const GameplayDebuggerContext& context,
                                          GameplayDebuggerReport& out) noexcept {
    auto* const objects = context.world.GetSubsystem<SmartObjectSubsystem>();
    if (objects == nullptr) {
        out.Line().Colored(Color::Red(), "This world has no smart objects");
        return;
    }

    objects_.Clear();
    if (auto listed = objects->AppendObjects(objects_); !listed) {
        out.Line().Colored(Color::Red(), "Not enough memory to list the smart objects");
        return;
    }

    AddSummary(*objects, out);
    if (showsEntrances_) {
        PrepareEntrances(context, out);
    }

    for (const SmartObjectHandle object : objects_) {
        DrawObject(context, *objects, object, out);
    }
}

void SmartObjectDebuggerCategory::AddSummary(const SmartObjectSubsystem& objects,
                                             GameplayDebuggerReport& out) const noexcept {
    usize enabled = 0;
    for (const SmartObjectHandle object : objects_) {
        enabled += objects.IsEnabled(object) ? 1 : 0;
    }

    out.Line().Text("Collection entries: ").Value(objects.CollectionEntryCount());
    out.Line()
        .Text("Objects (enabled / disabled): ")
        .Value(enabled)
        .Text(" / ")
        .Value(objects_.Size() - enabled);
    out.Line().Text("Registered components: ").Value(objects.RegisteredComponentCount());

    const auto stateColor = [](bool shown) noexcept { return shown ? Color::Green() : OffColor; };
    out.Line()
        .Text("[Shift+I] ")
        .Colored(stateColor(showsTags_), "Tags")
        .Text("  [Shift+O] ")
        .Colored(stateColor(showsSlots_), "Slots")
        .Text("  [Shift+P] ")
        .Colored(stateColor(showsEntrances_), "Entrances");
}

void SmartObjectDebuggerCategory::DrawObject(const GameplayDebuggerContext& context,
                                             SmartObjectSubsystem& objects,
                                             SmartObjectHandle object,
                                             GameplayDebuggerReport& out) noexcept {
    const auto place = objects.ObjectTransform(object);
    if (place && IsInView(context, place.Value().translation)) {
        const Vec3d location = place.Value().translation;
        if (!showsSlots_) {
            out.AddBox(location, ObjectHalfExtent, Quatd::Identity(), ShapeColor);
        }

        AddObjectLabel(objects, object, location, out);
    }

    const auto slots = objects.SlotCount(object);
    for (uint32 index = 0; showsSlots_ && slots && index < slots.Value(); ++index) {
        SmartObjectSlotHandle slot;
        slot.object = object;
        slot.slot = static_cast<uint16>(index);
        const auto slotPlace = objects.SlotTransform(slot);
        if (slotPlace && IsInView(context, slotPlace.Value().translation)) {
            DrawSlot(context, objects, slot, slotPlace.Value(), out);
        }
    }
}

void SmartObjectDebuggerCategory::AddObjectLabel(const SmartObjectSubsystem& objects,
                                                 SmartObjectHandle object, const Vec3d& location,
                                                 GameplayDebuggerReport& out) noexcept {
    text_.Clear();
    reasons_.Clear();
    if (!objects.IsEnabled(object) && objects.AppendDisabledReasons(object, reasons_)) {
        const tags::TagDictionary& dictionary = objects.Dictionary();
        StringView separator = "Disabled: ";
        for (const tags::Tag& reason : reasons_) {
            const tags::TagId tag = tags::Resolve(dictionary, reason);
            text_.Append(separator).Append(tag.IsValid() ? dictionary.Name(tag)
                                                         : StringView("(unknown tag)"));
            separator = ", ";
        }
    }

    if (showsTags_) {
        (void)objects.ReadTags(object, [&](const tags::TagIdSet& set) noexcept {
            if (!set.IsEmpty()) {
                text_.Append(text_.IsEmpty() ? "Tags: " : "  Tags: ");
                AppendTags(set, text_);
            }
        });
    }

    out.AddLabelAbove(location, text_.View(), Color::White());
}

void SmartObjectDebuggerCategory::DrawSlot(const GameplayDebuggerContext& context,
                                           SmartObjectSubsystem& objects,
                                           SmartObjectSlotHandle slot, const Transform& place,
                                           GameplayDebuggerReport& out) noexcept {
    const Vec3d center = place.translation + SlotLift;
    const Vec3d up = place.rotation.RotateVector(Vec3d::UnitZ());
    const Vec3d forward = place.rotation.RotateVector(Vec3d::UnitX());
    out.AddCircle(center, up, SlotRadius, ShapeColor);
    out.AddCircle(center, up, StateRadius, SlotColor(objects, slot));
    out.AddArrow(center, center + forward * SlotArrowLength, ShapeColor);

    if (showsTags_) {
        text_.Clear();
        (void)objects.ReadSlotTags(
            slot, [&](const tags::TagIdSet& set) noexcept { AppendTags(set, text_); });
        out.AddLabel(center, text_.View(), Color::White());
    }

    if (showsEntrances_ && canCheckEntrances_.Value()) {
        DrawEntrances(objects, slot, place, out);
    }

    ObjectHandle user;
    (void)objects.ReadSlotUser<SmartObjectActorUser>(
        slot, [&](const SmartObjectActorUser& value) noexcept { user = value.userActor.Handle(); });
    const auto userPlace = context.world.With<Actor>(
        user, [](Actor& actor) noexcept { return actor.ActorLocation(); });
    if (userPlace) {
        char buffer[ObjectNameBytes];
        FixedStringBuilder name(buffer);
        AppendObjectName(context.world, user, name);
        out.AddSegment(center, userPlace.Value(), ShapeColor, name.View());
    }
}

void SmartObjectDebuggerCategory::PrepareEntrances(const GameplayDebuggerContext& context,
                                                   GameplayDebuggerReport& out) noexcept {
    const Optional<NavAgentProperties> found = FindActorNavAgent(context.world, context.target);
    const NavAgentProperties agent = found.HasValue() ? found.Value() : NavAgentProperties{};
    NavigationSystem* const navigation = context.world.GetNavigationSystem();
    const bool hasNavMesh = navigation != nullptr && navigation->HasNavMesh(agent);
    const bool hasSize = agent.radius > 0.0f && agent.height > 0.0f;

    entranceRequest_ = SmartObjectEntranceRequest{};
    entranceRequest_.user = context.target;
    entranceRequest_.projectNavigation = hasNavMesh;
    if (!hasNavMesh) {
        out.Line().Colored(OffColor, "Entrances are checked without a navmesh");
    }

    // 대상의 크기를 알고 navmesh가 오르는 단 높이를 줄 때만 request가 스스로 정하게 둔다.
    if (!hasNavMesh || !hasSize) {
        SmartObjectUserCapsule capsule;
        capsule.radius = hasSize ? agent.radius : capsule.radius;
        capsule.height = hasSize ? agent.height : capsule.height;
        entranceRequest_.userCapsule = capsule;
    }

    if (!canCheckEntrances_.HasValue() || checkedFor_ != context.target ||
        checkedOnNavMesh_ != hasNavMesh) {
        canCheckEntrances_ = CanCheckEntrances(context.world);
        checkedFor_ = context.target;
        checkedOnNavMesh_ = hasNavMesh;
    }

    if (!canCheckEntrances_.Value()) {
        out.Line().Colored(Color::Red(), "Entrances can't be checked; the log has the reason");
    }
}

bool SmartObjectDebuggerCategory::CanCheckEntrances(World& world) const noexcept {
    // 들어갈 때와 나올 때의 값이 다르다.
    for (const SmartObjectLocationType type :
         {SmartObjectLocationType::Entry, SmartObjectLocationType::Exit}) {
        SmartObjectEntranceRequest request = entranceRequest_;
        request.locationType = type;
        SmartObjectEntranceCheck check(world, request, objects_.GetAllocator());
        if (!check.Prepare({}) || !check.HasUsableTraces()) {
            return false;
        }
    }

    return true;
}

void SmartObjectDebuggerCategory::DrawEntrances(SmartObjectSubsystem& objects,
                                                SmartObjectSlotHandle slot, const Transform& place,
                                                GameplayDebuggerReport& out) noexcept {
    // 확인하는 동안에도 정의를 쥔다.
    const SharedPtr<const SmartObjectTemplate> definition = objects.Definition(slot.object);
    const auto& entrances = definition->Slots()[slot.slot].entrances;
    for (usize index = 0; index < entrances.Size(); ++index) {
        const SmartObjectSlotEntrance& entrance = *entrances[index];
        const Transform marker = SmartObjectEntrancePlace(entrance, place);
        const Vec3d forward = marker.rotation.RotateVector(Vec3d::UnitX());
        SmartObjectEntranceHandle handle;
        handle.slot = slot;
        handle.entrance = static_cast<uint32>(index);

        const auto draw = [&](SmartObjectLocationType type, const Vec3d& direction) noexcept {
            entranceRequest_.locationType = type;
            const auto checked = objects.UpdateEntrance(handle, entranceRequest_);
            const Color color = checked ? FreeColor : OccupiedColor;
            const Vec3d& start = marker.translation;
            out.AddArrow(start, start + direction * EntranceArrowLength, color);
            if (checked) {
                const Vec3d& standing = checked.Value().location.location;
                if (Distance(start, standing) > MovedEntranceDistance) {
                    out.AddSegment(start, standing, color);
                }
            }
        };

        if (entrance.isEntry) {
            draw(SmartObjectLocationType::Entry, forward);
        }

        if (entrance.isExit) {
            draw(SmartObjectLocationType::Exit, -forward);
        }
    }
}

} // namespace rocks::detail
