#include <InputActions/ActionNameDictionary.h>

#include <Core/Algorithms.h>
#include <Platform/Fatal.h>

namespace rocks::input {

ActionNameDictionary::ActionNameDictionary(Allocator& allocator) noexcept
    : entries_(allocator), entriesById_(allocator), text_(allocator) {
}

const ActionNameDictionary::Entry&
ActionNameDictionary::EntryAt(ActionNameIndex index) const noexcept {
    if (!Contains(index)) {
        platform::Fatal("ActionNameDictionary: the index is not an action of this dictionary");
    }

    return entries_[index - 1];
}

StringView ActionNameDictionary::NameOf(const Entry& entry) const noexcept {
    return StringView(text_.View().Data() + entry.nameOffset, entry.nameBytes);
}

ActionNameIndex ActionNameDictionary::Find(StringView name) const noexcept {
    const usize at = algo::LowerBound(entries_.View(), name,
                                      [this](const Entry& entry, StringView key) noexcept {
                                          return StringView::CompareBytes(NameOf(entry), key) < 0;
                                      });
    if (at < entries_.Size() && NameOf(entries_[at]) == name) {
        return static_cast<ActionNameIndex>(at + 1);
    }

    return NoActionName;
}

ActionNameIndex ActionNameDictionary::FindById(const Guid& id) const noexcept {
    if (id == Guid{}) {
        return NoActionName;
    }

    const usize at =
        algo::LowerBound(entriesById_.View(), id, [this](uint32 index, const Guid& key) noexcept {
            return GuidLess(entries_[index].id, key);
        });
    if (at < entriesById_.Size() && entries_[entriesById_[at]].id == id) {
        return static_cast<ActionNameIndex>(entriesById_[at] + 1);
    }

    return NoActionName;
}

StringView ActionNameDictionary::Name(ActionNameIndex index) const noexcept {
    return NameOf(EntryAt(index));
}

Guid ActionNameDictionary::IdOf(ActionNameIndex index) const noexcept {
    return EntryAt(index).id;
}

} // namespace rocks::input

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::input::ActionNameDictionary)
