#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <SmartObjects/SmartObjectCollectionComponent.generated.h>
#include <SmartObjects/SmartObjectCollectionComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Debug/LineBatcher.h>
#include <World/LevelTransform.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/EditorActorSelection.h>

// 모음의 항목을 레벨 에디터에 그린다(Docs/Design/SmartObject 8.4절, UE
// USmartObjectContainerRenderingComponent).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace {

// UE FColor::Orange다.
constexpr Color DrawnEntryColor(243, 156, 18);
// LineBatcher는 촉의 길이로 제곱근을 쓴다. 30cm다(UE).
constexpr float DrawnEntryArrowHead = 900.0f;
constexpr float DrawnEntryThickness = 5.0f;
// 공급자의 항목은 그 packet에만 남으므로 수명이 없다.
constexpr float DrawnEntryLifeTime = 0.0f;

} // namespace

#endif

void SmartObjectCollectionComponent::DrawArrows(World& world, ObjectHandle collection,
                                                LineBatcher& out) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    (void)world.With<SmartObjectCollectionComponent>(
        collection, [&](SmartObjectCollectionComponent& value) noexcept {
            const ObjectHandle owner = value.GetOwner();
            if (!value.drawEntries || !IsActorSelectedInEditor(world, owner)) {
                return;
            }

            const auto level = world.GetActorLevel(owner);
            if (!level) {
                return;
            }

            const auto placed = world.GetLevelTransform(level.Value());
            if (!placed) {
                return;
            }

            // Actor에 대표가 없으면 레벨의 원점에서 시작한다.
            Vec3d start = placed.Value().translation;
            ObjectHandle root;
            (void)world.With<Actor>(owner,
                                    [&](Actor& actor) noexcept { root = actor.RootComponent(); });
            (void)world.With<SceneComponent>(
                root, [&](SceneComponent& scene) noexcept { start = scene.WorldLocation(); });
            for (const SmartObjectCollectionEntry& entry : value.entries_) {
                const Transform place = ApplyLevelTransformTo(placed.Value(), entry.transform,
                                                              LevelTransformParts::All());
                out.DrawDirectionalArrow(start, place.translation, DrawnEntryArrowHead,
                                         DrawnEntryColor, DrawnEntryLifeTime,
                                         DebugDepthGroup::World, DrawnEntryThickness);
            }
        });
#else
    (void)world;
    (void)collection;
    (void)out;
#endif
}

} // namespace rocks
