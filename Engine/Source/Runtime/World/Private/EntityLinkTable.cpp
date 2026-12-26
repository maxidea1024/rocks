#include <Platform/Fatal.h>
#include <World/EntityLinkTable.h>

namespace rocks::detail {

Result<void> EntityLinkTable::Add(EntityLink&& link) noexcept {
    if (auto reserved = links_.TryReserve(links_.Size() + 1); !reserved) {
        return reserved;
    }

    const uint32 index = static_cast<uint32>(links_.Size());
    link.next = None;
    if (uint32* head = heads_.Find(link.entity)) {
        link.next = *head;
        *head = index;
    } else if (auto inserted = heads_.Insert(link.entity, index); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    // 자리를 확보했다.
    return links_.TryPushBack(Move(link));
}

uint32 EntityLinkTable::First(const Guid& entity) const noexcept {
    const uint32* head = heads_.Find(entity);
    return head != nullptr ? *head : None;
}

void EntityLinkTable::Compact() noexcept {
    usize kept = 0;
    for (usize index = 0; index < links_.Size(); ++index) {
        if (links_[index].referrer.IsNull()) {
            continue;
        }

        if (kept != index) {
            links_[kept] = Move(links_[index]);
        }

        ++kept;
    }

    if (kept == links_.Size()) {
        return;
    }

    // 지운 뒤의 키는 모두 전에 있던 것이라 색인의 용량이 남는다.
    heads_.Clear();
    if (!links_.TryRemoveAt(kept, links_.Size() - kept)) {
        platform::Fatal("The entity link table could not drop its unused links");
    }

    for (usize index = 0; index < links_.Size(); ++index) {
        EntityLink& link = links_[index];
        link.next = None;
        if (uint32* head = heads_.Find(link.entity)) {
            link.next = *head;
            *head = static_cast<uint32>(index);
        } else if (!heads_.Insert(link.entity, static_cast<uint32>(index))) {
            platform::Fatal("The entity link table could not rebuild its index");
        }
    }
}

void EntityLinkTable::Clear() noexcept {
    links_.Clear();
    heads_.Clear();
}

} // namespace rocks::detail
