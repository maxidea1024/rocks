#include "PlumePortFieldCopy.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>

// 메시 포트 칸
// 비교·복사다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.2절).
namespace rocks::plume_port_fields {

bool SameActor(const SoftEntityId& a, const SoftEntityId& b) noexcept {
    return a.entity == b.entity && a.subPath.View() == b.subPath.View();
}

Result<void> CopyActor(const SoftEntityId& from, SoftEntityId& to) noexcept {
    if (auto copied = to.subPath.TryAssign(from.subPath.View()); !copied) {
        return copied;
    }

    to.entity = from.entity;
    return Result<void>::Success();
}

Result<void> NameText(NamePool* names, Name name, String& out) noexcept {
    out.Clear();
    if (name.IsNone()) {
        return Result<void>::Success();
    }

    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = names->Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    return out.TryAssign(lease.Value().View());
}

Result<void> NameTexts(NamePool* names, Span<const Name> from, Array<String>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(from.Size()); !reserved) {
        return reserved;
    }

    for (const Name name : from) {
        String text(out.GetAllocator());
        if (auto copied = NameText(names, name, text); !copied) {
            return copied;
        }

        // 용량을 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(Move(text));
    }

    return Result<void>::Success();
}

} // namespace rocks::plume_port_fields
