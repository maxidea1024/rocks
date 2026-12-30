#include "Nodes/RigNameText.h"

#include <ControlRig/ControlRigModuleOrder.h>
#include <ControlRig/RigHierarchy.h>

namespace rocks {

Result<void> OrderControlRigModules(Span<uint32> parents, Array<uint32>& order,
                                    Array<uint32>& cycles) noexcept {
    constexpr uint32 NoModule = RigHierarchy::NoModule;
    const auto count = static_cast<uint32>(parents.Size());
    order.Clear();
    cycles.Clear();
    Array<bool> isPlaced(order.GetAllocator());
    if (auto resized = isPlaced.TryResize(count); !resized) {
        return resized;
    }

    if (auto reserved = order.TryReserve(count); !reserved) {
        return reserved;
    }

    for (bool& placed : isPlaced) {
        placed = false;
    }

    const auto visit = [&](uint32 entry) noexcept {
        isPlaced[entry] = true;
        (void)order.TryPushBack(uint32(entry));
    };
    // 방금 온 모듈에서 아직 가지 않은 첫 자식으로 내려가고, 없으면 부모로 돌아간다. 모듈이 256개를
    // 넘지 않아 훑어도 된다.
    const auto descend = [&](uint32 root) noexcept {
        visit(root);
        uint32 current = root;
        while (current != NoModule) {
            uint32 child = 0;
            while (child < count && (parents[child] != current || isPlaced[child])) {
                ++child;
            }

            if (child < count) {
                visit(child);
                current = child;
            } else {
                current = current == root ? NoModule : parents[current];
            }
        }
    };
    for (uint32 entry = 0; entry < count; ++entry) {
        if (parents[entry] == NoModule) {
            descend(entry);
        }
    }

    // 뿌리에서 닿지 못했으면 부모를 따라 올라가다 돌고 있다. 도는 것에 매달리기만 한 것은 그
    // 자손으로 놓이므로 넘어간다.
    const auto isInCycle = [&](uint32 entry) noexcept {
        uint32 above = parents[entry];
        for (uint32 step = 1; step < count && above != entry; ++step) {
            above = parents[above];
        }

        return above == entry;
    };
    for (uint32 entry = 0; entry < count; ++entry) {
        if (isPlaced[entry] || !isInCycle(entry)) {
            continue;
        }

        if (auto pushed = cycles.TryPushBack(uint32(entry)); !pushed) {
            return pushed;
        }

        parents[entry] = NoModule;
        descend(entry);
    }

    return Result<void>::Success();
}

StringView RigModuleNameOf(StringView fullName) noexcept {
    const usize count = fullName.ByteCount();
    usize end = 0;
    while (end < count && fullName.Data()[end] != rig_nodes::ModuleSeparator) {
        ++end;
    }

    return end == count ? StringView() : StringView(fullName.Data(), end);
}

} // namespace rocks
