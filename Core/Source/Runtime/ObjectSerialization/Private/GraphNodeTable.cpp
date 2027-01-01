#include "GraphInternal.h"

// registry 없는 NodeTable 읽기다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4절 — 프리팹
// 노드 정보 검증·해석이 Stage 없이 노드 종류·SubobjectGuid·outer를 본다).
namespace rocks {

using namespace graph_detail;

Result<void> ReadGraphNodeTable(Allocator& allocator, Span<const uint8> bytes,
                                const ObjectGraphLimits& limits,
                                Array<GraphNodeTableEntry>& out) noexcept {
    out.Clear();
    if (limits.maxObjects > MaxNodeCount || limits.maxExternalReferences > MaxExternalCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto budget = Budget::Create(allocator, limits);
    if (!budget) {
        return Result<void>::Failure(budget.Error());
    }

    auto envelope = ReadEnvelope(allocator, bytes, budget.Value());
    if (!envelope) {
        return Result<void>::Failure(envelope.Error());
    }

    if ((envelope.Value().flags & NodeTableFlag) == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Array<LoadNode>& nodes = envelope.Value().nodes;
    if (auto reserved = out.TryReserve(nodes.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < nodes.Size(); ++index) {
        const LoadNode& node = nodes[index];
        // Outer는 앞 노드만 가리킨다(0 = 그래프 밖 — Stage Validate의 노드 순서 규칙과 같다).
        if (node.outer > index) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        GraphNodeTableEntry entry;
        entry.type = node.type;
        entry.outer = node.outer;
        entry.kind = node.kind;
        entry.subobject = node.subobjectId;
        entry.record = node.source;
        entry.name = node.name;
        (void)out.TryPushBack(entry);
    }

    return Result<void>::Success();
}

Result<uint32> ReadGraphExternalCount(Allocator& allocator, Span<const uint8> bytes,
                                      const ObjectGraphLimits& limits) noexcept {
    if (limits.maxObjects > MaxNodeCount || limits.maxExternalReferences > MaxExternalCount) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    auto budget = Budget::Create(allocator, limits);
    if (!budget) {
        return Result<uint32>::Failure(budget.Error());
    }

    auto envelope = ReadEnvelope(allocator, bytes, budget.Value());
    if (!envelope) {
        return Result<uint32>::Failure(envelope.Error());
    }

    return Result<uint32>::Success(envelope.Value().externalCount);
}

Result<uint32> ReadGraphFormatVersion(Span<const uint8> bytes) noexcept {
    constexpr usize HeadBytes = sizeof(Magic) + sizeof(uint32);
    if (bytes.Size() < HeadBytes) {
        return Result<uint32>::Failure(ErrorCode::CorruptData);
    }

    auto head = ArchiveReader::Create(bytes.Slice(0, HeadBytes), ArchiveLimits{});
    if (!head) {
        return Result<uint32>::Failure(head.Error());
    }

    auto magic = head.Value().ReadRaw(sizeof(Magic));
    if (!magic) {
        return Result<uint32>::Failure(magic.Error());
    }

    for (usize index = 0; index < sizeof(Magic); ++index) {
        if (magic.Value()[index] != Magic[index]) {
            return Result<uint32>::Failure(ErrorCode::CorruptData);
        }
    }

    auto version = head.Value().ReadU32();
    if (!version) {
        return Result<uint32>::Failure(version.Error());
    }

    if (version.Value() != FormatVersion && version.Value() != PackedFormatVersion) {
        return Result<uint32>::Failure(ErrorCode::Unsupported);
    }

    return version;
}

} // namespace rocks
