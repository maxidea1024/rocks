#include "ControlRigModuleDraftEntry.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRigModuleConnection.generated.h>
#include <ControlRig/ControlRigModuleValue.generated.h>
#include <Object/ValueCopy.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {
namespace control_rig_module_draft_entry {

template <typename T>
Result<void> Copy(Span<const T> source, Array<T>& out, Allocator& allocator) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(source.Size()); !reserved) {
        return reserved;
    }

    for (const T& each : source) {
        T copy(allocator);
        if (auto copied = detail::TryCopyValue(copy, each, allocator); !copied) {
            return copied;
        }

        (void)out.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

} // namespace control_rig_module_draft_entry

Result<void> ControlRigModuleDraftEntry::CopyFrom(const ControlRigModuleView& view,
                                                  ObjectHandle target,
                                                  Allocator& allocator) noexcept {
    name = view.name;
    parent = view.parent;
    rig = target;
    bindings.Clear();
    if (auto copied = bindings.TryAppend(view.bindings); !copied) {
        return copied;
    }

    if (auto copied = control_rig_module_draft_entry::Copy(view.values, values, allocator);
        !copied) {
        return copied;
    }

    return control_rig_module_draft_entry::Copy(view.connections, connections, allocator);
}

ControlRigModuleView ControlRigModuleDraftEntry::View() const noexcept {
    ControlRigModuleView view;
    view.name = name;
    view.parent = parent;
    view.values = values.View();
    view.bindings = bindings.View();
    view.connections = connections.View();
    return view;
}

usize ControlRigModuleDraftEntry::FindConnection(Name connector) const noexcept {
    usize index = 0;
    while (index < connections.Size() &&
           (connections[index].connector != connector || connections[index].targets.IsEmpty())) {
        ++index;
    }

    return index;
}

bool ControlRigModuleDraftEntry::Mentions(Name connector) const noexcept {
    for (const ControlRigModuleConnection& connection : connections) {
        if (connection.connector == connector) {
            return true;
        }
    }

    return false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
