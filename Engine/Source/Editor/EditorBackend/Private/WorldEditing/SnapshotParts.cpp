#include "SnapshotParts.h"

#include "RemapHandles.h"

#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

bool IsAlive(World& world, ObjectHandle object) noexcept {
    auto state = world.Objects().InspectLifecycle(world.Access(), object);
    return state && state.Value() == ObjectLifecycle::Alive;
}

} // namespace

bool IsReclaimed(World& world, ObjectHandle node) noexcept {
    auto state = world.Objects().InspectLifecycle(world.Access(), node);
    return state && state.Value() == ObjectLifecycle::Retired;
}

ChildOrders::ChildOrders(Allocator& allocator) noexcept : orders_(allocator), children_(allocator) {
}

Result<void> ChildOrders::Capture(World& world, Span<const ObjectHandle> nodes) noexcept {
    orders_.Clear();
    children_.Clear();
    for (const ObjectHandle node : nodes) {
        // SceneComponent가 아닌 노드(Actor·일반 Component)는 TypeMismatch로 건너뛴다.
        auto captured = world.With<SceneComponent>(node, [&](SceneComponent& scene) noexcept {
            const Span<const ObjectHandle> children = scene.Children();
            if (children.Size() < 2) {
                return Result<void>::Success();
            }

            if (auto room = orders_.TryReserve(orders_.Size() + 1); !room) {
                return room;
            }

            Order order;
            order.parent = node;
            order.start = static_cast<uint32>(children_.Size());
            order.count = static_cast<uint32>(children.Size());
            if (auto appended = children_.TryAppend(children); !appended) {
                return appended;
            }

            (void)orders_.TryPushBack(order);
            return Result<void>::Success();
        });
        if (!captured && captured.Error() != ErrorCode::TypeMismatch) {
            return captured;
        }
    }

    return Result<void>::Success();
}

void ChildOrders::Restore(World& world) const noexcept {
    for (const Order& order : orders_) {
        if (!IsAlive(world, order.parent)) {
            continue;
        }

        usize place = 0;
        for (uint32 index = 0; index < order.count; ++index) {
            const ObjectHandle child = children_[order.start + index];
            if (!IsAlive(world, child)) {
                continue;
            }

            auto placed = world.With<SceneComponent>(
                order.parent, [child, place](SceneComponent& scene) noexcept {
                    return scene.ReorderChild(child, place);
                });
            if (!placed) {
                Log::Warning(LogEditorBackend,
                             "The order of the children of scene component #{Slot} could not be "
                             "restored ({Error})",
                             order.parent.slot, ErrorCodeName(placed.Error()));
                break;
            }

            ++place;
        }
    }
}

void ChildOrders::Empty() noexcept {
    orders_.Empty();
    children_.Empty();
}

bool ChildOrders::RemapObjects(const ObjectRemapTable& table) noexcept {
    bool changed = MapHandles(children_, table);
    for (Order& order : orders_) {
        changed = MapHandle(order.parent, table) || changed;
    }

    return changed;
}

ImportPins::ImportPins(Allocator& allocator) noexcept : targets_(allocator), pins_(allocator) {
}

PinFailures ImportPins::Pin(World& world, Span<const GraphExternal> externals) noexcept {
    pins_.Clear();
    targets_.Clear();
    usize strong = 0;
    for (const GraphExternal& external : externals) {
        strong += external.weakOnly ? 0 : 1;
    }

    PinFailures failures;
    Result<void> reserved = pins_.TryReserve(strong);
    if (reserved) {
        reserved = targets_.TryReserve(strong);
    }

    if (!reserved) {
        failures.count = strong;
        failures.error = reserved.Error();
        return failures;
    }

    for (const GraphExternal& external : externals) {
        if (external.weakOnly) {
            continue;
        }

        (void)targets_.TryPushBack(external.target);
        auto pin = world.Objects().TryPin<Object>(world.Access(), external.target);
        if (!pin) {
            ++failures.count;
            failures.error = failures.error == ErrorCode::None ? pin.Error() : failures.error;
            continue;
        }

        (void)pins_.TryPushBack(Move(pin.Value()));
    }

    return failures;
}

void ImportPins::ReleaseCovered(const StructuralStep& covering) noexcept {
    for (usize index = pins_.Size(); index > 0; --index) {
        if (covering.Covers(pins_[index - 1].Handle())) {
            (void)pins_.TryRemoveAtSwap(index - 1, 1);
        }
    }
}

PinFailures ImportPins::Refresh(World& world, const TransactionHistory& history) noexcept {
    pins_.Clear();
    PinFailures failures;
    if (auto reserved = pins_.TryReserve(targets_.Size()); !reserved) {
        failures.count = targets_.Size();
        failures.error = reserved.Error();
        return failures;
    }

    for (const ObjectHandle target : targets_) {
        // remap이 끝난 대상을 null로 바꿨을 수 있다.
        if (target.IsNull() || history.IsCovered(target)) {
            continue;
        }

        auto pin = world.Objects().TryPin<Object>(world.Access(), target);
        if (!pin) {
            ++failures.count;
            failures.error = failures.error == ErrorCode::None ? pin.Error() : failures.error;
            continue;
        }

        (void)pins_.TryPushBack(Move(pin.Value()));
    }

    return failures;
}

void ImportPins::ReleaseAll() noexcept {
    pins_.Clear();
}

void ImportPins::Empty() noexcept {
    targets_.Empty();
    pins_.Empty();
}

bool ImportPins::RemapObjects(const ObjectRemapTable& table) noexcept {
    return MapHandles(targets_, table);
}

} // namespace rocks::editor::detail
