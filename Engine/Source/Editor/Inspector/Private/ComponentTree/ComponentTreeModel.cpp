#include "ComponentTreeModel.h"

#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <Localization/Loc.h>
#include <Object/EditorDisplayText.h>
#include <Object/ObjectOrigin.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 행 이름 꼴이다(UE GetActorDisplayText·GetDisplayString과 같은 순서).
constexpr TextLiteral ComponentTreeActorName =
    Loc("Inspector.ComponentTree.ActorName", "{Name} (Instance)");
constexpr TextLiteral ComponentTreeDeclaredName =
    Loc("Inspector.ComponentTree.DeclaredName", "{Type} ({Field})");

// 툴팁이다(UE CreateComponentTooltipWidget·CreateActorTooltipWidget의 줄).
constexpr TextLiteral ComponentTreeActorToolTip =
    Loc("Inspector.ComponentTree.ActorToolTip", "Class: {Class}");
constexpr TextLiteral ComponentTreeToolTip =
    Loc("Inspector.ComponentTree.ToolTip",
        "Class: {Class}\nSource: {Source}\nEditor Only: {EditorOnly}");
constexpr TextLiteral ComponentTreeSceneToolTip =
    Loc("Inspector.ComponentTree.SceneToolTip",
        "Class: {Class}\nSource: {Source}\nMobility: {Mobility}\nEditor Only: {EditorOnly}");

constexpr TextLiteral ComponentTreeSourceClass =
    Loc("Inspector.ComponentTree.Source.Class", "Inherited");
constexpr TextLiteral ComponentTreeSourcePrefab =
    Loc("Inspector.ComponentTree.Source.Prefab", "Prefab");
constexpr TextLiteral ComponentTreeSourceInstance =
    Loc("Inspector.ComponentTree.Source.Instance", "This actor instance");
constexpr TextLiteral ComponentTreeStatic =
    Loc("Inspector.ComponentTree.Mobility.Static", "Static");
constexpr TextLiteral ComponentTreeStationary =
    Loc("Inspector.ComponentTree.Mobility.Stationary", "Stationary");
constexpr TextLiteral ComponentTreeMovable =
    Loc("Inspector.ComponentTree.Mobility.Movable", "Movable");
constexpr TextLiteral ComponentTreeTrue = Loc("Inspector.ComponentTree.True", "True");
constexpr TextLiteral ComponentTreeFalse = Loc("Inspector.ComponentTree.False", "False");

Text ComponentTreeSourceText(ObjectOrigin origin) noexcept {
    switch (origin) {
    case ObjectOrigin::ClassSubobject:
        return Text(ComponentTreeSourceClass);
    case ObjectOrigin::PrefabNode:
        return Text(ComponentTreeSourcePrefab);
    case ObjectOrigin::Default:
    case ObjectOrigin::InstanceAdded:
    case ObjectOrigin::Runtime:
        break;
    }

    return Text(ComponentTreeSourceInstance);
}

Text ComponentTreeMobilityText(ComponentMobility mobility) noexcept {
    switch (mobility) {
    case ComponentMobility::Static:
        return Text(ComponentTreeStatic);
    case ComponentMobility::Stationary:
        return Text(ComponentTreeStationary);
    case ComponentMobility::Movable:
        break;
    }

    return Text(ComponentTreeMovable);
}

} // namespace

ComponentTreeModel::ComponentTreeModel(Allocator& allocator) noexcept
    : allocator_(&allocator), items_(allocator), keyIndex_(allocator), objectIndex_(allocator) {
}

void ComponentTreeModel::Clear() noexcept {
    items_.Clear();
    keyIndex_.Clear();
    objectIndex_.Clear();
}

uint32 ComponentTreeModel::FindByKey(uint64 key) const noexcept {
    const uint32* found = keyIndex_.Find(key);
    return found != nullptr ? *found : ComponentTreeNoItem;
}

uint32 ComponentTreeModel::FindByObject(ObjectHandle object) const noexcept {
    const uint32* found = objectIndex_.Find(object);
    return found != nullptr ? *found : ComponentTreeNoItem;
}

bool ComponentTreeModel::IsSame(const ComponentTreeModel& other) const noexcept {
    if (items_.Size() != other.items_.Size()) {
        return false;
    }

    for (usize index = 0; index < items_.Size(); ++index) {
        const ComponentTreeItem& left = items_[index];
        const ComponentTreeItem& right = other.items_[index];
        if (left.key != right.key || left.object != right.object || left.type != right.type ||
            left.parent != right.parent || left.renamable != right.renamable ||
            left.children.Size() != right.children.Size() || !left.name.IsIdentical(right.name) ||
            !left.toolTip.IsIdentical(right.toolTip)) {
            return false;
        }

        // 항목 순서가 같아도 보이는 순서는 다를 수 있다(루트가 바뀐 때).
        for (usize child = 0; child < left.children.Size(); ++child) {
            if (left.children[child] != right.children[child]) {
                return false;
            }
        }
    }

    return true;
}

uint64 ComponentTreeModel::UniqueKey(ObjectHandle object) const noexcept {
    uint64 key = Hash<ObjectHandle>{}(object);
    while (key == 0 || keyIndex_.Contains(key)) {
        ++key;
    }

    return key;
}

Result<uint32> ComponentTreeModel::Add(ObjectHandle object) noexcept {
    const uint32 index = ItemCount();
    ComponentTreeItem item(*allocator_);
    item.key = UniqueKey(object);
    item.object = object;
    if (auto added = keyIndex_.Insert(item.key, index); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    if (auto added = objectIndex_.Insert(object, index); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    if (auto pushed = items_.TryPushBack(Move(item)); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(index);
}

Result<void> ComponentTreeModel::Rebuild(World& world, ObjectHandle actor) noexcept {
    Clear();
    // 빈 handle은 소유 Actor도 비어 같다고 나오므로 따로 본다.
    if (actor.IsNull() || world.IsPendingDestroy(actor) || world.GetOwningActor(actor) != actor) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto built = Build(world, actor);
    if (!built) {
        Clear();
    }

    return built;
}

Result<void> ComponentTreeModel::Build(World& world, ObjectHandle actor) noexcept {
    Array<ObjectHandle> components(*allocator_);
    auto count = world.GetComponents(actor, {});
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (auto resized = components.TryResize(count.Value()); !resized) {
        return resized;
    }

    if (count = world.GetComponents(actor, components.View()); !count) {
        return Result<void>::Failure(count.Error());
    }

    auto root = world.With<rocks::Actor>(
        actor, [](rocks::Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    // 먼저 모두 더한다 — 부모가 뒤에 더해진 컴포넌트일 수 있다.
    if (auto added = Add(actor); !added) {
        return Result<void>::Failure(added.Error());
    }

    for (const ObjectHandle component : components) {
        if (world.IsPendingDestroy(component)) {
            continue;
        }

        if (auto added = Add(component); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    // Actor 행의 자식은 루트, 부착되지 않은 SceneComponent, 나머지 순이다(각각 더한 순서).
    Array<uint32> loose(*allocator_);
    Array<uint32> plain(*allocator_);
    for (uint32 index = ComponentTreeActorItem + 1; index < ItemCount(); ++index) {
        ComponentTreeItem& item = items_[index];
        auto parent = world.With<SceneComponent>(
            item.object, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        Result<void> placed = Result<void>::Success();
        const uint32 above = parent ? FindByObject(parent.Value()) : ComponentTreeNoItem;
        if (item.object != root.Value() && above != ComponentTreeNoItem) {
            item.parent = above;
            placed = items_[above].children.TryPushBack(index);
        } else {
            item.parent = ComponentTreeActorItem;
            if (item.object == root.Value()) {
                placed = items_[ComponentTreeActorItem].children.TryPushBack(index);
            } else {
                placed = (parent ? loose : plain).TryPushBack(index);
            }
        }

        if (!placed) {
            return placed;
        }
    }

    const Array<uint32>* const groups[] = {&loose, &plain};
    for (const Array<uint32>* group : groups) {
        for (const uint32 index : *group) {
            if (auto placed = items_[ComponentTreeActorItem].children.TryPushBack(index); !placed) {
                return placed;
            }
        }
    }

    for (ComponentTreeItem& item : items_) {
        if (auto described = Describe(world, item); !described) {
            return described;
        }
    }

    return Result<void>::Success();
}

Result<void> ComponentTreeModel::Describe(World& world, ComponentTreeItem& item) const noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), item.object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const TypeSchema& schema = lease.Value().Schema();
    item.type = schema.id;
    auto typeName = TypeDisplayName(schema);
    if (!typeName) {
        return Result<void>::Failure(typeName.Error());
    }

    if (item.parent == ComponentTreeNoItem) {
        String label(*allocator_);
        auto read = world.With<rocks::Actor>(item.object, [&label](rocks::Actor& value) noexcept {
            return label.TryAssign(value.Label());
        });
        if (!read) {
            return read;
        }

        const Text name =
            label.View().IsEmpty() ? typeName.Value().Clone() : Text::FromValue(label.View());
        item.name = Text::Format(ComponentTreeActorName, {{"Name", name.Clone()}});
        item.toolTip =
            Text::Format(ComponentTreeActorToolTip, {{"Class", typeName.Value().Clone()}});
        return Result<void>::Success();
    }

    auto origin = world.Objects().GetOrigin(world.Access(), item.object);
    if (!origin) {
        return Result<void>::Failure(origin.Error());
    }

    if (origin.Value() == ObjectOrigin::ClassSubobject) {
        // 선언 subobject의 객체 이름은 필드 도구 이름이다.
        String field(*allocator_);
        if (auto named = world.Objects().GetName(world.Access(), item.object, field); !named) {
            return named;
        }

        item.name =
            Text::Format(ComponentTreeDeclaredName, {{"Type", typeName.Value().Clone()},
                                                     {"Field", Text::FromValue(field.View())}});
    } else {
        // 이름 겹침을 보는 이름과 같은 것을 보인다(47.6.1절 3).
        String name(*allocator_);
        if (auto named = ComponentActions::NameOf(world, item.object, name); !named) {
            return named;
        }

        item.name = Text::FromValue(name.View());
        item.renamable = true;
    }

    const Text source = ComponentTreeSourceText(origin.Value());
    const Text editorOnly =
        Text(HasFlag(schema.flags, TypeFlags::EditorOnly) ? ComponentTreeTrue : ComponentTreeFalse);
    auto mobility = world.With<SceneComponent>(
        item.object, [](SceneComponent& scene) noexcept { return scene.Mobility(); });
    if (mobility) {
        item.toolTip = Text::Format(ComponentTreeSceneToolTip,
                                    {{"Class", typeName.Value().Clone()},
                                     {"Source", source.Clone()},
                                     {"Mobility", ComponentTreeMobilityText(mobility.Value())},
                                     {"EditorOnly", editorOnly.Clone()}});
        return Result<void>::Success();
    }

    // SceneComponent가 아니면 이동성이 없다.
    item.toolTip = Text::Format(ComponentTreeToolTip, {{"Class", typeName.Value().Clone()},
                                                       {"Source", source.Clone()},
                                                       {"EditorOnly", editorOnly.Clone()}});
    return Result<void>::Success();
}

} // namespace rocks::editor
