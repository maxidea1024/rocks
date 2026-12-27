#include "../SmartObjectsLog.h"

#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <SmartObjects/SmartObjectActorUser.generated.h>
#include <SmartObjects/SmartObjectActorUser.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <SmartObjects/Testing/SmartObjectQueryTest.h>
#include <World/Debug/LineBatcher.h>
#include <World/World.h>

namespace rocks {

namespace {

// UE FColor::Orange다.
constexpr Color FoundSlotLineColor(243, 156, 18);
// 찾은 자리에 그리는 상자의 절반 크기(cm)다(UE).
constexpr double FoundSlotExtent = 10.0;
// 공급자의 항목은 그 packet에만 남으므로 수명이 없다.
constexpr float FoundSlotLifeTime = 0.0f;
constexpr float FoundSlotThickness = 0.0f;

} // namespace

SmartObjectQueryTest::SmartObjectQueryTest(Allocator& allocator) noexcept
    : SmartObjectTest(allocator), filter(allocator), allocator_(&allocator), results_(allocator) {
}

SmartObjectQueryTest::~SmartObjectQueryTest() noexcept = default;

void SmartObjectQueryTest::Run(const SmartObjectTestContext& context) noexcept {
    results_.Clear();
    InstancedStruct<> user;
    if (auto made =
            user.Emplace<SmartObjectActorUser>(context.world.Objects().Types(), *allocator_);
        !made) {
        Log::Warning(LogSmartObjects, "A smart object query test can't run: {Error}",
                     ErrorCodeName(made.Error()));
        return;
    }

    user.Get<SmartObjectActorUser>()->userActor = WeakObjectRef<Actor>(context.actor);
    const Vec3d origin = context.transform.translation;
    Array<SmartObjectSlotHandle> slots(*allocator_);
    auto searched = context.objects.FindSmartObjects(
        Box<double>{queryBox.min + origin, queryBox.max + origin}, filter, user, slots);
    if (searched) {
        searched = results_.TryReserve(slots.Size());
    }

    if (!searched) {
        Log::Warning(LogSmartObjects,
                     "The smart object query test of actor {Actor} failed: {Error}",
                     context.world.GetEntityId(context.actor), ErrorCodeName(searched.Error()));
        return;
    }

    for (const SmartObjectSlotHandle& slot : slots) {
        if (const auto place = context.objects.SlotTransform(slot)) {
            (void)results_.TryPushBack(Found{slot, place.Value().translation});
        }
    }
}

void SmartObjectQueryTest::Reset() noexcept {
    results_.Clear();
}

void SmartObjectQueryTest::Draw(const SmartObjectTestContext& context,
                                LineBatcher& out) const noexcept {
    const Vec3d origin = context.transform.translation;
    out.DrawBox(origin + (queryBox.min + queryBox.max) * 0.5, (queryBox.max - queryBox.min) * 0.5,
                Color::Yellow(), FoundSlotLifeTime, DebugDepthGroup::World, FoundSlotThickness);
    for (const Found& found : results_) {
        out.DrawBox(found.location, Vec3d(FoundSlotExtent, FoundSlotExtent, FoundSlotExtent),
                    Color::Yellow(), FoundSlotLifeTime, DebugDepthGroup::World, FoundSlotThickness);
        out.DrawLine(origin, found.location, FoundSlotLineColor, DebugDepthGroup::World);
    }
}

} // namespace rocks
