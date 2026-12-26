#include "NetOriginWire.h"

#include <Core/Assert.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {
namespace net_origin_wire {

void WriteGuid(NetBitWriter& writer, const Guid& id) noexcept {
    writer.WriteBits(id.high, NetMaxFieldBits);
    writer.WriteBits(id.low, NetMaxFieldBits);
}

// 빈 것은 앞의 bit로 온다.
Guid ReadGuid(NetBitReader& reader) noexcept {
    Guid id;
    id.high = reader.ReadBits(NetMaxFieldBits);
    id.low = reader.ReadBits(NetMaxFieldBits);
    if (id == Guid{}) {
        reader.MarkFailed();
    }

    return id;
}

// first부터 last까지의 번호가 커지는 차례로 있는지다.
bool AreRemovedValid(Span<const uint32> removed, uint32 first, uint32 last) noexcept {
    uint32 next = first;
    for (const uint32 index : removed) {
        if (index < next || index > last) {
            return false;
        }

        next = index + 1;
    }

    return true;
}

void WriteRemoved(NetBitWriter& writer, Span<const uint32> removed) noexcept {
    writer.WriteBool(!removed.IsEmpty());
    if (removed.IsEmpty()) {
        return;
    }

    writer.WriteVarUInt(removed.Size());
    for (const uint32 index : removed) {
        writer.WriteVarUInt(index);
    }
}

Result<void> ReadRemoved(NetBitReader& reader, uint32 first, uint32 last,
                         Array<uint32>& removed) noexcept {
    if (!reader.ReadBool()) {
        return Result<void>::Success();
    }

    const uint64 count = reader.ReadVarUInt();
    // 번호 하나는 적어도 한 byte다. 잡기 전에 본다.
    if (reader.HasFailed() || count == 0 || count > last - first + 1 ||
        count > reader.RemainingBits() / NetBitsPerByte) {
        reader.MarkFailed();
        return Result<void>::Success();
    }

    if (auto reserved = removed.TryReserve(static_cast<usize>(count)); !reserved) {
        return reserved;
    }

    for (uint64 at = 0; at < count; ++at) {
        const uint64 index = reader.ReadVarUInt();
        if (reader.HasFailed() || index > last) {
            reader.MarkFailed();
            return Result<void>::Success();
        }

        (void)removed.TryPushBack(static_cast<uint32>(index));
    }

    if (!AreRemovedValid(removed.View(), first, last)) {
        reader.MarkFailed();
    }

    return Result<void>::Success();
}

bool AreSame(Span<const uint32> left, Span<const uint32> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize at = 0; same && at < left.Size(); ++at) {
        same = left[at] == right[at];
    }

    return same;
}

Result<void> TryCopy(Span<const uint32> from, Array<uint32>& to) noexcept {
    ROCKS_ASSERT(to.IsEmpty());
    return to.TryAppend(from);
}

} // namespace net_origin_wire

bool NetObjectOrigin::IsValid() const noexcept {
    if (IsNull()) {
        return *this == NetObjectOrigin{};
    }

    if (root >= MaxRoots ||
        (instance == Guid{} && (levelInstance != Guid{} || !removedRoots.IsEmpty())) ||
        !net_origin_wire::AreRemovedValid(removedRoots, 0, MaxRoots - 1) ||
        !net_origin_wire::AreRemovedValid(removed, 1, MaxPlacedIndex)) {
        return false;
    }

    // 뺀 루트를 만들 수는 없다.
    for (const uint32 index : removedRoots) {
        if (index == root) {
            return false;
        }
    }

    return true;
}

bool operator==(const NetObjectOrigin& left, const NetObjectOrigin& right) noexcept {
    return left.prefab == right.prefab && left.layout == right.layout && left.root == right.root &&
           left.companion == right.companion && left.instance == right.instance &&
           left.levelInstance == right.levelInstance &&
           net_origin_wire::AreSame(left.removedRoots, right.removedRoots) &&
           net_origin_wire::AreSame(left.removed, right.removed);
}

Result<void> NetKeptOrigin::TryAssign(const NetObjectOrigin& origin) noexcept {
    if (auto roots = net_origin_wire::TryCopy(origin.removedRoots, removedRoots_); !roots) {
        return roots;
    }

    if (auto components = net_origin_wire::TryCopy(origin.removed, removed_); !components) {
        return components;
    }

    origin_ = origin;
    origin_.removedRoots = removedRoots_.View();
    origin_.removed = removed_.View();
    return Result<void>::Success();
}

void WriteOriginPlace(NetBitWriter& writer, const NetObjectOrigin& origin) noexcept {
    writer.WriteVarUInt(origin.root);
    writer.WriteBool(origin.companion);
    writer.WriteBool(origin.instance != Guid{});
    if (origin.instance != Guid{}) {
        net_origin_wire::WriteGuid(writer, origin.instance);
        writer.WriteBool(origin.levelInstance != Guid{});
        if (origin.levelInstance != Guid{}) {
            net_origin_wire::WriteGuid(writer, origin.levelInstance);
        }

        net_origin_wire::WriteRemoved(writer, origin.removedRoots);
    }

    net_origin_wire::WriteRemoved(writer, origin.removed);
}

Result<UniquePtr<NetKeptOrigin>> ReadOriginPlace(NetBitReader& reader,
                                                 const NetToken& prefab) noexcept {
    using Read = Result<UniquePtr<NetKeptOrigin>>;
    if (reader.HasFailed() || prefab.kind != NetTokenKind::Prefab) {
        reader.MarkFailed(); // 출처가 없으면 앞의 bit로 온다
        return Read::Success(UniquePtr<NetKeptOrigin>());
    }

    NetObjectOrigin origin{.prefab = prefab.id, .layout = prefab.layout};
    const uint64 root = reader.ReadVarUInt();
    if (root >= NetObjectOrigin::MaxRoots) {
        reader.MarkFailed();
    }

    origin.root = static_cast<uint32>(root);
    origin.companion = reader.ReadBool();
    Array<uint32> removedRoots(NetAllocator());
    if (reader.ReadBool()) {
        origin.instance = net_origin_wire::ReadGuid(reader);
        if (reader.ReadBool()) {
            origin.levelInstance = net_origin_wire::ReadGuid(reader);
        }

        if (auto read = net_origin_wire::ReadRemoved(reader, 0, NetObjectOrigin::MaxRoots - 1,
                                                     removedRoots);
            !read) {
            return Read::Failure(read.Error());
        }
    }

    Array<uint32> removed(NetAllocator());
    if (auto read =
            net_origin_wire::ReadRemoved(reader, 1, NetObjectOrigin::MaxPlacedIndex, removed);
        !read) {
        return Read::Failure(read.Error());
    }

    origin.removedRoots = removedRoots.View();
    origin.removed = removed.View();
    if (!reader.HasFailed() && !origin.IsValid()) {
        reader.MarkFailed();
    }

    if (reader.HasFailed()) {
        return Read::Success(UniquePtr<NetKeptOrigin>());
    }

    auto kept = UniquePtr<NetKeptOrigin>::TryMake(NetAllocator(), NetAllocator());
    if (!kept) {
        return Read::Failure(kept.Error());
    }

    if (auto assigned = kept.Value()->TryAssign(origin); !assigned) {
        return Read::Failure(assigned.Error());
    }

    return kept;
}

void AppendOrigin(StringBuilderBase& out, const NetObjectOrigin& origin) noexcept {
    if (origin.IsNull()) {
        return;
    }

    out.AppendFormat("  from prefab {} (layout {}), root {}", origin.prefab, origin.layout,
                     origin.root);
    out.Append(origin.companion ? ", companion" : "");
    if (origin.instance != Guid{}) {
        out.AppendFormat(", instance {}", origin.instance);
    }

    if (origin.levelInstance != Guid{}) {
        out.AppendFormat(" in level instance {}", origin.levelInstance);
    }

    const auto append = [&out](StringView title, Span<const uint32> removed) noexcept {
        out.Append(removed.IsEmpty() ? StringView("") : title);
        for (const uint32 index : removed) {
            out.AppendFormat(" {}", index);
        }
    };
    append(", without roots", origin.removedRoots);
    append(", without components", origin.removed);
    out.Append("\n");
}

} // namespace rocks::net
