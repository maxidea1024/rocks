#include "PlantPreviewActor.h"

#include "PlantScaleFigure.h"

#include <Core/Move.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

namespace rocks::plant {

Result<void> PlantPreviewActor::Show(World& world, PlantPreviewDraft& draft) noexcept {
    if (world_ != &world) {
        Forget();
        world_ = &world;
    }

    if (auto ready = EnsureActor(world); !ready) {
        return ready;
    }

    plant_ = draft.bounds.IsEmpty() ? Box<double>(Vec3d(), Vec3d())
                                    : Box<double>(Vec3d(draft.bounds.min), Vec3d(draft.bounds.max));
    if (auto ready = EnsureComponents<ProceduralMeshComponent>(trunks_, draft.trunks.Size());
        !ready) {
        return ready;
    }

    if (auto ready = EnsureComponents<InstancedStaticMeshComponent>(leaves_, draft.leaves.Size());
        !ready) {
        return ready;
    }

    for (usize index = 0; index < trunks_.Size(); ++index) {
        Result<void> shown = index < draft.trunks.Size()
                                 ? ShowTrunk(trunks_[index], draft.trunks[index])
                                 : world.With<ProceduralMeshComponent>(
                                       trunks_[index],
                                       [](ProceduralMeshComponent& component) noexcept {
                                           return component.ClearAllMeshSections();
                                       });
        if (!shown) {
            return shown;
        }
    }

    for (usize index = 0; index < leaves_.Size(); ++index) {
        Result<void> shown = index < draft.leaves.Size()
                                 ? ShowLeaves(leaves_[index], draft.leaves[index])
                                 : world.With<InstancedStaticMeshComponent>(
                                       leaves_[index],
                                       [](InstancedStaticMeshComponent& component) noexcept {
                                           return component.ClearInstances();
                                       });
        if (!shown) {
            return shown;
        }
    }

    // 새로 만든 컴포넌트도 지금 보기를 따른다.
    return SetView(view_);
}

Result<void> PlantPreviewActor::SetView(PlantPreviewView view) noexcept {
    view_ = view;
    const auto show = [this](Span<const ObjectHandle> components, bool isShown) noexcept {
        for (const ObjectHandle component : components) {
            auto set =
                world_->With<SceneComponent>(component, [isShown](SceneComponent& value) noexcept {
                    value.SetVisibility(isShown);
                });
            if (!set) {
                return set;
            }
        }

        return Result<void>::Success();
    };
    if (auto shown = show(trunks_.View(), view.Shows(PlantPreviewPart::Trunk)); !shown) {
        return shown;
    }

    if (auto shown = show(leaves_.View(), view.Shows(PlantPreviewPart::Leaves)); !shown) {
        return shown;
    }

    return ShowPerson();
}

Result<void> PlantPreviewActor::ShowPerson() noexcept {
    const bool isShown = view_.Shows(PlantPreviewPart::Person);
    if (person_.IsNull()) {
        // 처음 켤 때 만든다. 아직 식물이 없으면 첫 식물과 함께 만든다.
        if (!isShown || actor_.IsNull()) {
            return Result<void>::Success();
        }

        Array<ProceduralMeshSection> sections(trunks_.GetAllocator());
        Array<ProceduralCollisionConvex> convexes(trunks_.GetAllocator());
        ProceduralMeshSection figure(trunks_.GetAllocator());
        if (auto built = BuildPlantScaleFigure(figure); !built) {
            return built;
        }

        if (auto added = sections.TryPushBack(Move(figure)); !added) {
            return added;
        }

        auto person = AddPart<ProceduralMeshComponent>();
        if (!person) {
            return Result<void>::Failure(person.Error());
        }

        person_ = person.Value();
        auto filled = world_->With<ProceduralMeshComponent>(
            person_, [&sections, &convexes](ProceduralMeshComponent& value) noexcept {
                return value.ReplaceContents(Move(sections), Move(convexes));
            });
        if (!filled) {
            return filled;
        }
    }

    return world_->With<SceneComponent>(
        person_, [isShown, place = PlantScaleFigurePlace(plant_)](SceneComponent& value) noexcept {
            value.SetVisibility(isShown);
            return value.SetRelativeLocation(place);
        });
}

void PlantPreviewActor::Forget() noexcept {
    world_ = nullptr;
    actor_ = {};
    root_ = {};
    person_ = {};
    trunks_.Clear();
    leaves_.Clear();
}

Result<void> PlantPreviewActor::EnsureActor(World& world) noexcept {
    if (actor_.IsNull()) {
        auto actor = world.SpawnActor<Actor>();
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        actor_ = actor.Value();
    }

    if (!root_.IsNull()) {
        return Result<void>::Success();
    }

    auto root = world.AddComponent<SceneComponent>(actor_);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    root_ = root.Value();
    return world.With<Actor>(
        actor_, [root = root_](Actor& value) noexcept { return value.SetRootComponent(root); });
}

template <class T>
Result<ObjectHandle> PlantPreviewActor::AddPart() noexcept {
    auto added = world_->AddComponent<T>(actor_);
    if (!added) {
        return added;
    }

    Result<void> ready =
        world_->With<T>(added.Value(), [root = root_](T& component) noexcept -> Result<void> {
            component.SetMobility(ComponentMobility::Movable);
            if (auto off = component.SetCollisionEnabled(CollisionEnabled::NoCollision); !off) {
                return off;
            }

            return component.AttachTo(root);
        });
    if (!ready) {
        // 다음에 다시 만든다.
        (void)world_->DestroyComponent(added.Value());
        return Result<ObjectHandle>::Failure(ready.Error());
    }

    return added;
}

template <class T>
Result<void> PlantPreviewActor::EnsureComponents(Array<ObjectHandle>& components,
                                                 usize count) noexcept {
    if (auto reserved = components.TryReserve(count); !reserved) {
        return reserved;
    }

    while (components.Size() < count) {
        auto added = AddPart<T>();
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        (void)components.TryPushBack(added.Value());
    }

    return Result<void>::Success();
}

Result<void> PlantPreviewActor::ShowTrunk(ObjectHandle component,
                                          PlantPreviewTrunk& trunk) noexcept {
    return world_->With<ProceduralMeshComponent>(
        component, [&trunk](ProceduralMeshComponent& value) noexcept -> Result<void> {
            Allocator& allocator = trunk.section.vertices.GetAllocator();
            Array<ProceduralMeshSection> sections(allocator);
            Array<ProceduralCollisionConvex> convexes(allocator);
            if (auto added = sections.TryPushBack(Move(trunk.section)); !added) {
                return added;
            }

            if (auto set = value.SetMaterial(0, trunk.material); !set) {
                return set;
            }

            return value.ReplaceContents(Move(sections), Move(convexes));
        });
}

Result<void> PlantPreviewActor::ShowLeaves(ObjectHandle component,
                                           const PlantPreviewLeaves& leaves) noexcept {
    return world_->With<InstancedStaticMeshComponent>(
        component, [&leaves](InstancedStaticMeshComponent& value) noexcept -> Result<void> {
            if (auto cleared = value.ClearInstances(); !cleared) {
                return cleared;
            }

            if (auto set = value.SetStaticMesh(leaves.mesh); !set) {
                return set;
            }

            return value.AddInstances(leaves.transforms.View());
        });
}

} // namespace rocks::plant
