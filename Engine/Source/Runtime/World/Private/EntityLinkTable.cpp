#include <Platform/Fatal.h>
#include <World/EntityLinkTable.h>

namespace rocks::detail {

namespace entity_link_table {

constexpr uint32 None = EntityLinkTable::None;

// index번째를 그 key의 앞에 넣는다. link는 아직 표에 없어도 된다.
template <class Key>
Result<void> LinkFront(Span<EntityLink> links, HashMap<Key, uint32>& heads, const Key& key,
                       EntityLinkChain EntityLink::* chain, EntityLink& link,
                       uint32 index) noexcept {
    link.*chain = EntityLinkChain{};
    if (uint32* head = heads.Find(key)) {
        (link.*chain).next = *head;
        (links[*head].*chain).previous = index;
        *head = index;
        return Result<void>::Success();
    }

    auto inserted = heads.Insert(key, index);
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

template <class Key>
void Unlink(Span<EntityLink> links, HashMap<Key, uint32>& heads, const Key& key,
            EntityLinkChain EntityLink::* chain, uint32 index) noexcept {
    const EntityLinkChain own = links[index].*chain;
    if (own.next != None) {
        (links[own.next].*chain).previous = own.previous;
    }

    if (own.previous != None) {
        (links[own.previous].*chain).next = own.next;
    } else if (own.next != None) {
        *heads.Find(key) = own.next;
    } else {
        heads.Erase(key);
    }
}

// index 자리로 옮겨 온 것을 가리키던 번호를 고친다.
template <class Key>
void Relink(Span<EntityLink> links, HashMap<Key, uint32>& heads, const Key& key,
            EntityLinkChain EntityLink::* chain, uint32 index) noexcept {
    const EntityLinkChain own = links[index].*chain;
    if (own.next != None) {
        (links[own.next].*chain).previous = index;
    }

    if (own.previous != None) {
        (links[own.previous].*chain).next = index;
    } else {
        *heads.Find(key) = index;
    }
}

} // namespace entity_link_table

Result<void> EntityLinkTable::Add(EntityLink&& link) noexcept {
    using namespace entity_link_table;
    if (auto reserved = links_.TryEnsureCapacity(links_.Size() + 1); !reserved) {
        return reserved;
    }

    const uint32 index = static_cast<uint32>(links_.Size());
    if (auto linked =
            LinkFront(links_.View(), entities_, link.entity, &EntityLink::byEntity, link, index);
        !linked) {
        return linked;
    }

    auto linked = LinkFront(links_.View(), actors_, link.actor, &EntityLink::byActor, link, index);
    // 자리를 확보했다.
    (void)links_.TryPushBack(Move(link));
    if (!linked) {
        Unlink(links_.View(), entities_, links_[index].entity, &EntityLink::byEntity, index);
        (void)links_.TryPopBack();
    }

    return linked;
}

uint32 EntityLinkTable::First(const Guid& entity) const noexcept {
    const uint32* head = entities_.Find(entity);
    return head != nullptr ? *head : None;
}

uint32 EntityLinkTable::FirstOf(ObjectHandle actor) const noexcept {
    const uint32* head = actors_.Find(actor);
    return head != nullptr ? *head : None;
}

uint32 EntityLinkTable::Remove(uint32 index, uint32 follow) noexcept {
    using namespace entity_link_table;
    Unlink(links_.View(), entities_, links_[index].entity, &EntityLink::byEntity, index);
    Unlink(links_.View(), actors_, links_[index].actor, &EntityLink::byActor, index);
    const uint32 last = static_cast<uint32>(links_.Size() - 1);
    if (index != last) {
        links_[index] = Move(links_[last]);
        const EntityLink& moved = links_[index];
        Relink(links_.View(), entities_, moved.entity, &EntityLink::byEntity, index);
        Relink(links_.View(), actors_, moved.actor, &EntityLink::byActor, index);
    }

    (void)links_.TryPopBack();
    return follow == last ? index : follow;
}

void EntityLinkTable::RemoveOf(ObjectHandle actor) noexcept {
    for (uint32 at = FirstOf(actor); at != None; at = FirstOf(actor)) {
        (void)Remove(at);
    }
}

void EntityLinkTable::Compact() noexcept {
    // 뒤에서부터 보면 옮겨 오는 것은 이미 본 것이다.
    for (usize index = links_.Size(); index > 0; --index) {
        if (links_[index - 1].referrer.IsNull()) {
            (void)Remove(static_cast<uint32>(index - 1));
        }
    }
}

void EntityLinkTable::ReindexActors() noexcept {
    // 비운 뒤에 넣는 key의 수는 전에 있던 것보다 많지 않아 색인의 용량이 남는다.
    actors_.Clear();
    for (usize index = 0; index < links_.Size(); ++index) {
        EntityLink& link = links_[index];
        if (!entity_link_table::LinkFront(links_.View(), actors_, link.actor, &EntityLink::byActor,
                                          link, static_cast<uint32>(index))) {
            platform::Fatal("The entity link table could not rebuild its actor index");
        }
    }
}

void EntityLinkTable::Clear() noexcept {
    links_.Clear();
    entities_.Clear();
    actors_.Clear();
}

} // namespace rocks::detail
