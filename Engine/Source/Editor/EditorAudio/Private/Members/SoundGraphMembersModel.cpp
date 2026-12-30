#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphMembersModel.h"

#include <Core/Containers/HashSet.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace {

using soundgraph::SoundGraphMember;
using soundgraph::SoundGraphMemberKind;
using soundgraph::SoundGraphMemberList;
using soundgraph::SoundGraphMemberNode;

bool SameNodes(Span<const SoundGraphMemberNode> left,
               Span<const SoundGraphMemberNode> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (!(left[at].graph == right[at].graph) || !(left[at].node == right[at].node) ||
            left[at].role != right[at].role || left[at].connected != right[at].connected) {
            return false;
        }
    }

    return true;
}

bool SameMembers(const SoundGraphMemberList& left, const SoundGraphMemberList& right) noexcept {
    if (left.members.Size() != right.members.Size()) {
        return false;
    }

    for (usize at = 0; at < left.members.Size(); ++at) {
        const SoundGraphMember& before = left.members[at];
        const SoundGraphMember& after = right.members[at];
        if (before.kind != after.kind || before.type != after.type ||
            before.name.View() != after.name.View() ||
            !SameNodes(left.NodesOf(before), right.NodesOf(after))) {
            return false;
        }
    }

    return true;
}

} // namespace

SoundGraphMembersModel::SoundGraphMembersModel(Allocator& allocator) noexcept
    : allocator_(allocator), list_(allocator), keys_(allocator), rows_(allocator),
      nodeKeys_(allocator) {
}

Result<bool>
SoundGraphMembersModel::Rebuild(const nodegraph::GraphDocument& document,
                                const soundgraph::SoundGraphCatalog& catalog) noexcept {
    SoundGraphMemberList list(allocator_);
    if (auto collected = soundgraph::CollectSoundGraphMembers(document, catalog, allocator_, list);
        !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    if (SameMembers(list, list_)) {
        return Result<bool>::Success(false);
    }

    Array<uint64> keys(allocator_);
    HashMap<uint64, uint32> rows(allocator_);
    HashMap<Guid, uint64> nodeKeys(allocator_);
    uint64 next = nextKey_;
    uint32 first[soundgraph::SoundGraphMemberKindCount + 1] = {};
    for (uint32 row = 0; row < list.members.Size(); ++row) {
        const SoundGraphMember& member = list.members[row];
        const Span<const SoundGraphMemberNode> nodes = list.NodesOf(member);
        // 앞 목록에서 노드를 나눠 가진 멤버의 키를 잇는다. 한 멤버가 둘로 갈리면 앞 줄이 가진다.
        uint64 key = NoSoundGraphMemberKey;
        for (usize at = 0; at < nodes.Size() && key == NoSoundGraphMemberKey; ++at) {
            const uint64* known = nodeKeys_.Find(nodes[at].node);
            key = known != nullptr && !rows.Contains(*known) ? *known : NoSoundGraphMemberKey;
        }

        if (key == NoSoundGraphMemberKey) {
            key = next++;
        }

        if (auto kept = keys.TryPushBack(key); !kept) {
            return Result<bool>::Failure(kept.Error());
        }

        if (auto mapped = rows.InsertOrAssign(key, row); !mapped) {
            return Result<bool>::Failure(mapped.Error());
        }

        for (const SoundGraphMemberNode& node : nodes) {
            if (auto mapped = nodeKeys.InsertOrAssign(node.node, key); !mapped) {
                return Result<bool>::Failure(mapped.Error());
            }
        }

        for (uint32 later = static_cast<uint32>(member.kind) + 1;
             later <= soundgraph::SoundGraphMemberKindCount; ++later) {
            ++first[later];
        }
    }

    list_ = Move(list);
    keys_ = Move(keys);
    rows_ = Move(rows);
    nodeKeys_ = Move(nodeKeys);
    nextKey_ = next;
    for (uint32 kind = 0; kind <= soundgraph::SoundGraphMemberKindCount; ++kind) {
        first_[kind] = first[kind];
    }

    return Result<bool>::Success(true);
}

void SoundGraphMembersModel::Clear() noexcept {
    list_.members.Clear();
    list_.nodes.Clear();
    keys_.Clear();
    rows_.Clear();
    nodeKeys_.Clear();
    for (uint32& first : first_) {
        first = 0;
    }
}

uint64 SoundGraphMembersModel::SectionKey(SoundGraphMemberKind kind) noexcept {
    return static_cast<uint64>(kind) + 1;
}

Optional<SoundGraphMemberKind> SoundGraphMembersModel::SectionOf(uint64 key) noexcept {
    if (key == NoSoundGraphMemberKey || key > soundgraph::SoundGraphMemberKindCount) {
        return {};
    }

    return static_cast<SoundGraphMemberKind>(key - 1);
}

uint32 SoundGraphMembersModel::Count(SoundGraphMemberKind kind) const noexcept {
    const uint32 at = static_cast<uint32>(kind);
    return first_[at + 1] - first_[at];
}

uint64 SoundGraphMembersModel::KeyAt(SoundGraphMemberKind kind, uint32 index) const noexcept {
    return index < Count(kind) ? keys_[first_[static_cast<uint32>(kind)] + index]
                               : NoSoundGraphMemberKey;
}

const SoundGraphMember* SoundGraphMembersModel::Find(uint64 key) const noexcept {
    const uint32* row = rows_.Find(key);
    return row != nullptr ? &list_.members[*row] : nullptr;
}

Span<const SoundGraphMemberNode> SoundGraphMembersModel::NodesOf(uint64 key) const noexcept {
    const SoundGraphMember* member = Find(key);
    return member != nullptr ? list_.NodesOf(*member) : Span<const SoundGraphMemberNode>();
}

uint64 SoundGraphMembersModel::KeyOfNode(Guid node) const noexcept {
    const uint64* key = nodeKeys_.Find(node);
    return key != nullptr ? *key : NoSoundGraphMemberKey;
}

uint64 SoundGraphMembersModel::KeyBeside(uint64 key) const noexcept {
    const uint32* row = rows_.Find(key);
    if (row == nullptr) {
        return NoSoundGraphMemberKey;
    }

    const uint32 kind = static_cast<uint32>(list_.members[*row].kind);
    if (*row + 1 < first_[kind + 1]) {
        return keys_[*row + 1];
    }

    return *row > first_[kind] ? keys_[*row - 1] : NoSoundGraphMemberKey;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
