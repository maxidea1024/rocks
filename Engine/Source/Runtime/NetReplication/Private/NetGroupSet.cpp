#include <NetReplication/NetGroupSet.h>

#include <Core/Assert.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {

namespace {

constexpr uint32 MemberWordBits = 64;
constexpr uint32 GroupIndexBits = 16;
constexpr uint32 GroupIndexMask = (uint32{1} << GroupIndexBits) - 1;

constexpr NetGroupId MakeGroupId(usize index, uint16 generation) noexcept {
    return NetGroupId{static_cast<uint32>(index) | uint32{generation} << GroupIndexBits};
}

} // namespace

NetGroupSet::Group::Group() noexcept
    : name(NetAllocator()), members(NetAllocator()), users(NetAllocator()) {
}

NetGroupSet::NetGroupSet() noexcept : groups_(NetAllocator()) {
}

const NetGroupSet::Group* NetGroupSet::At(NetGroupId group) const noexcept {
    const uint32 index = group.value & GroupIndexMask;
    return index < groups_.Size() && !groups_[index].name.IsEmpty() &&
                   MakeGroupId(index, groups_[index].generation) == group
               ? &groups_[index]
               : nullptr;
}

NetGroupSet::Group* NetGroupSet::At(NetGroupId group) noexcept {
    return const_cast<Group*>(static_cast<const NetGroupSet*>(this)->At(group));
}

StringView NetGroupSet::Name(NetGroupId group) const noexcept {
    const Group* found = At(group);
    return found != nullptr ? found->name.View() : StringView();
}

Result<NetGroupId> NetGroupSet::TryAdd(StringView name, uint32 limit) noexcept {
    using Added = Result<NetGroupId>;
    if (name.IsEmpty()) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    if (!Find(name).IsNull()) {
        return Added::Failure(ErrorCode::AlreadyExists);
    }

    usize index = 0;
    while (index < groups_.Size() && !groups_[index].name.IsEmpty()) {
        ++index;
    }

    if (index >= limit || index > GroupIndexMask) {
        return Added::Failure(ErrorCode::CapacityExceeded);
    }

    if (index == groups_.Size()) {
        if (auto grown = groups_.TryResize(index + 1); !grown) {
            return Added::Failure(grown.Error());
        }
    }

    Group& group = groups_[index];
    if (auto named = group.name.TryAssign(name); !named) {
        group.name.Clear();
        return Added::Failure(named.Error());
    }

    // 세대 0은 쓰지 않는다. 그래서 번호 0이 null이다.
    group.generation = static_cast<uint16>(group.generation == 0xFFFF ? 1 : group.generation + 1);
    return Added::Success(MakeGroupId(index, group.generation));
}

Result<void> NetGroupSet::Remove(NetGroupId group) noexcept {
    Group* removed = At(group);
    if (removed == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!removed->users.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    removed->name.Clear();
    removed->members.Empty();
    removed->users.Reset();
    return Result<void>::Success();
}

NetGroupId NetGroupSet::Find(StringView name) const noexcept {
    for (usize index = 0; index < groups_.Size(); ++index) {
        if (!name.IsEmpty() && groups_[index].name.View() == name) {
            return MakeGroupId(index, groups_[index].generation);
        }
    }

    return NetGroupId{};
}

bool NetGroupSet::Contains(NetGroupId group) const noexcept {
    return At(group) != nullptr;
}

bool NetGroupSet::IsMember(NetGroupId group, uint32 connection) const noexcept {
    const Group* found = At(group);
    const uint32 word = connection / MemberWordBits;
    return found != nullptr && word < found->members.Size() &&
           (found->members[word] >> (connection % MemberWordBits) & 1) != 0;
}

Result<void> NetGroupSet::SetMember(NetGroupId group, uint32 connection, bool member) noexcept {
    Group* found = At(group);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 word = connection / MemberWordBits;
    const uint64 bit = uint64{1} << (connection % MemberWordBits);
    if (word >= found->members.Size()) {
        if (!member) {
            return Result<void>::Success();
        }

        if (auto grown = found->members.TryResize(word + 1); !grown) {
            return grown;
        }
    }

    uint64& bits = found->members[word];
    bits = member ? bits | bit : bits & ~bit;
    return Result<void>::Success();
}

void NetGroupSet::RemoveConnection(uint32 connection) noexcept {
    const uint32 word = connection / MemberWordBits;
    for (Group& group : groups_) {
        if (word < group.members.Size()) {
            group.members[word] &= ~(uint64{1} << (connection % MemberWordBits));
        }
    }
}

Result<void> NetGroupSet::TryAddUser(NetGroupId group, uint32 object) noexcept {
    Group* found = At(group);
    ROCKS_ASSERT(found != nullptr);
    auto added = found->users.Add(object);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

void NetGroupSet::RemoveUser(NetGroupId group, uint32 object) noexcept {
    Group* found = At(group);
    ROCKS_ASSERT(found != nullptr);
    (void)found->users.Erase(object);
}

const HashSet<uint32>& NetGroupSet::Users(NetGroupId group) const noexcept {
    const Group* found = At(group);
    ROCKS_ASSERT(found != nullptr);
    return found->users;
}

} // namespace rocks::net
