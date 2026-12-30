#include "SmartObjectDrawSource.h"

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <SmartObjects/SmartObjectComponent.generated.h>
#include <SmartObjects/SmartObjectComponent.h>
#include <SmartObjects/SmartObjectDrawComponent.generated.h>
#include <SmartObjects/SmartObjectDrawComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Debug/LineBatcher.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/EditorActorSelection.h>

// 자리를 그리는 편집기 전용 컴포넌트다(Docs/Design/SmartObject 8.3절).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace {

// UE DebugCylinderHalfHeight(cm)다. 상자는 자리에서 위로 이만큼이다.
constexpr double DrawnSlotHalfHeight = 100.0;
constexpr int32 DrawnSlotSegments = 16;
// LineBatcher는 촉의 길이로 제곱근을 쓴다. 8cm다(UE FArrowLine의 촉).
constexpr float DrawnSlotArrowHead = 64.0f;
// 시작할 때 꺼진 자리다(UE SmartObjectComponentVisualizer의 Silver).
constexpr Color DrawnDisabledSlotColor(192, 192, 192);
// 공급자의 항목은 그 packet에만 남으므로 수명이 없다.
constexpr float DrawnSlotLifeTime = 0.0f;
constexpr float DrawnSlotThickness = 0.0f;

void DrawSmartObjectSlots(const SmartObjectTemplate& definition, const Transform& object,
                          LineBatcher& out) noexcept {
    const Span<const SmartObjectTemplate::Slot> slots = definition.Slots();
    for (usize index = 0; index < slots.Size(); ++index) {
        const SmartObjectTemplate::Slot& slot = slots[index];
        const SmartObjectTemplate::Mark& mark = slot.mark;
        const Color color = slot.enabled ? mark.color : DrawnDisabledSlotColor;
        const Transform place = definition.SlotTransform(index, object);
        const Vec3d center = place.translation;
        const double size = static_cast<double>(mark.size);
        if (mark.shape == SmartObjectSlotShape::Circle) {
            const Vec3d reach = Vec3d::Up() * DrawnSlotHalfHeight;
            out.DrawCylinder(center - reach, center + reach, mark.size, DrawnSlotSegments, color,
                             DrawnSlotLifeTime, DebugDepthGroup::World, DrawnSlotThickness);
        } else {
            out.DrawBox(
                Box<double>{Vec3d(-size, -size, 0.0), Vec3d(size, size, DrawnSlotHalfHeight)},
                place.ToMatrix(), color, DebugDepthGroup::World);
        }

        out.DrawDirectionalArrow(
            center, center + place.rotation.RotateVector(Vec3d::Forward()) * (2.0 * size),
            DrawnSlotArrowHead, color, DrawnSlotLifeTime, DebugDepthGroup::World,
            DrawnSlotThickness);
    }
}

} // namespace

#endif

SmartObjectDrawComponent::SmartObjectDrawComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), allocator_(&allocator) {
}

SmartObjectDrawComponent::~SmartObjectDrawComponent() noexcept = default;

Result<void> SmartObjectDrawComponent::OnRegister() noexcept {
    if (auto registered = SceneComponent::OnRegister(); !registered) {
        return registered;
    }

    auto attached = detail::SmartObjectDrawSource::Attach(
        GetWorld(), Handle(), &SmartObjectDrawComponent::Draw, *allocator_);
    if (!attached) {
        return Result<void>::Failure(attached.Error());
    }

    source_ = Move(attached.Value());
    return Result<void>::Success();
}

void SmartObjectDrawComponent::OnUnregister() noexcept {
    source_.Reset();
    SceneComponent::OnUnregister();
}

void SmartObjectDrawComponent::Draw(World& world, ObjectHandle component,
                                    LineBatcher& out) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    ObjectHandle owner;
    (void)world.With<SmartObjectDrawComponent>(
        component, [&](SmartObjectDrawComponent& value) noexcept {
            const bool shown = value.IsVisible() &&
                               (world.Kind() != WorldKind::Editor || !value.drawOnlyWhenSelected ||
                                IsActorSelectedInEditor(world, value.GetOwner()));
            owner = shown ? value.GetOwner() : ObjectHandle{};
        });
    if (owner.IsNull()) {
        return;
    }

    (void)world.With<Actor>(owner, [&](Actor& actor) noexcept {
        for (const ObjectHandle seat : actor.Components()) {
            (void)world.With<SmartObjectComponent>(seat, [&](SmartObjectComponent& value) noexcept {
                if (value.Definition()) {
                    DrawSmartObjectSlots(*value.Definition(), value.SmartObjectTransform(), out);
                }
            });
        }
    });
#else
    (void)world;
    (void)component;
    (void)out;
#endif
}

} // namespace rocks
