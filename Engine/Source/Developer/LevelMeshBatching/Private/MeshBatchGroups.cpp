#include <LevelMeshBatching/MeshBatchGroups.h>

#include "MeshBatchLog.h"

#include <Base/NumericLimits.h>
#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Serialization/Archive.h>

namespace rocks::mesh_batch {

namespace {

// 묶음 노드 번호의 도메인이다.
constexpr StringView BatchNodeDomain = "Rocks.LevelMeshBatching.Batch.v1";
constexpr StringView BatchKeyDomain = "Rocks.LevelMeshBatching.Key.v1";
// 묶는 규칙의 버전이다. 규칙을 바꾸면 올린다. 그러면 모든 묶음이 다시 저장된다(MB13).
constexpr uint32 BatchRuleVersion = 1;
constexpr usize ShortNameDigits = 8;
constexpr usize GuidDigits = 32;

int32 CompareBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    const usize shared = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < shared; ++index) {
        if (left[index] != right[index]) {
            return left[index] < right[index] ? -1 : 1;
        }
    }

    if (left.Size() == right.Size()) {
        return 0;
    }

    return left.Size() < right.Size() ? -1 : 1;
}

Span<const uint8> NameBytes(const String& name) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(name.View().Data()),
                             name.View().ByteCount());
}

// 원본의 순서다: World 안 Actor, 컴포넌트 이름.
int32 CompareSource(const SourceMesh& left, const SourceMesh& right) noexcept {
    if (left.actor.high != right.actor.high) {
        return left.actor.high < right.actor.high ? -1 : 1;
    }

    if (left.actor.low != right.actor.low) {
        return left.actor.low < right.actor.low ? -1 : 1;
    }

    return CompareBytes(NameBytes(left.name), NameBytes(right.name));
}

// 한 묶음이 되는 것끼리 0이다. 혼자 남는 것은 자기 자신하고만 같다.
int32 CompareGroup(const SourceMesh& left, const SourceMesh& right) noexcept {
    if (const int32 order = CompareBytes(left.record.View(), right.record.View()); order != 0) {
        return order;
    }

    if (left.standsAlone != right.standsAlone) {
        return left.standsAlone ? 1 : -1;
    }

    return left.standsAlone ? CompareSource(left, right) : 0;
}

// 이어 붙인 묶음의 표시 순서다: 기준의 해시, 같으면 기준 자체.
struct GroupRange {
    ContentHash hash;
    usize first = 0;
    usize count = 0;
};

ContentHash GroupHash(const SourceMesh& mesh) noexcept {
    ContentHasher hasher;
    hasher.Update(mesh.record.View());
    if (mesh.standsAlone) {
        hasher.Update(GuidBytes(mesh.actor).View());
        hasher.Update(NameBytes(mesh.name));
    }

    return hasher.Finish();
}

Result<void> AppendHex(String& out, const Guid& value, usize digits) noexcept {
    constexpr char Hex[] = "0123456789abcdef";
    constexpr usize WordDigits = GuidDigits / 2;
    char text[GuidDigits] = {};
    for (usize index = 0; index < digits; ++index) {
        const uint64 word = index < WordDigits ? value.high : value.low;
        const usize shift = (WordDigits - 1 - index % WordDigits) * 4;
        text[index] = Hex[(word >> shift) & 0xF];
    }

    return out.TryAppend(StringView(text, digits));
}

// 이름은 번호의 앞자리다. 다른 묶음과 겹치면 자리를 늘린다.
Result<void> NameBatch(Span<const MeshBatch> earlier, MeshBatch& batch) noexcept {
    for (usize digits = ShortNameDigits; digits <= GuidDigits; digits *= 2) {
        auto named = batch.name.TryAssign(BatchNamePrefix);
        if (named) {
            named = AppendHex(batch.name, batch.node, digits);
        }

        if (!named) {
            return named;
        }

        bool taken = false;
        for (const MeshBatch& other : earlier) {
            taken = taken || other.name.View() == batch.name.View();
        }

        if (!taken) {
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::AlreadyExists);
}

// 한 묶음의 인스턴스를 원본 순서대로 잇는다.
Result<void> JoinInstances(Span<SourceMesh> sources, MeshBatch& batch) noexcept {
    usize instances = 0;
    for (const SourceMesh& source : sources) {
        instances += source.transforms.Size();
        batch.customFloats =
            source.customFloats > batch.customFloats ? source.customFloats : batch.customFloats;
    }

    if (instances > static_cast<usize>(NumericLimits<int32>::Max())) {
        Log::Error(LogMeshBatch, "One mesh batch would hold {Count} instances, more than {Limit}",
                   instances, NumericLimits<int32>::Max());
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const auto floats = static_cast<usize>(batch.customFloats);
    if (!batch.transforms.TryReserve(instances) ||
        !batch.customData.TryReserve(instances * floats)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const SourceMesh& source : sources) {
        if (!batch.transforms.TryAppend(source.transforms.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const auto own = static_cast<usize>(source.customFloats);
        for (usize instance = 0; instance < source.transforms.Size(); ++instance) {
            for (usize index = 0; index < floats; ++index) {
                const float value = index < own ? source.customData[instance * own + index] : 0.0f;
                if (!batch.customData.TryPushBack(value)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> WriteTransform(ArchiveWriter& writer, const Transform& value) noexcept {
    const double parts[] = {value.rotation.x,    value.rotation.y,    value.rotation.z,
                            value.rotation.w,    value.translation.x, value.translation.y,
                            value.translation.z, value.scale.x,       value.scale.y,
                            value.scale.z};
    for (const double part : parts) {
        if (auto written = writer.WriteF64(part); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

// 묶음 하나의 내용을 해시에 더한다. 길이를 앞에 적어 경계를 옮긴 다른 내용과 겹치지 않게 한다.
Result<void> HashBatch(ArchiveWriter& writer, const MeshBatch& batch,
                       ContentHasher& hasher) noexcept {
    writer.Clear();
    if (auto written = writer.WriteGuid(batch.node); !written) {
        return written;
    }

    const uint64 sizes[] = {batch.record.Size(), batch.transforms.Size(),
                            static_cast<uint64>(batch.customFloats)};
    for (const uint64 size : sizes) {
        if (auto written = writer.WriteU64(size); !written) {
            return written;
        }
    }

    hasher.Update(writer.View());
    hasher.Update(batch.record.View());
    for (const Transform& transform : batch.transforms) {
        writer.Clear();
        if (auto placed = WriteTransform(writer, transform); !placed) {
            return placed;
        }

        hasher.Update(writer.View());
    }

    for (const float value : batch.customData) {
        writer.Clear();
        if (auto stored = writer.WriteF32(value); !stored) {
            return stored;
        }

        hasher.Update(writer.View());
    }

    return Result<void>::Success();
}

Result<Guid> KeyOf(Allocator& allocator, Span<const MeshBatch> batches) noexcept {
    // 입력이 이미 메모리에 있으므로 쓰기 한도를 두지 않는다.
    ArchiveLimits unbounded;
    unbounded.maxTotalBytes = NumericLimits<usize>::Max();
    unbounded.maxValueBytes = NumericLimits<usize>::Max();
    unbounded.maxOperations = NumericLimits<uint64>::Max();
    unbounded.maxWork = NumericLimits<uint64>::Max();
    ArchiveWriter writer(allocator, unbounded);
    ContentHasher hasher;
    auto started = writer.WriteU32(BatchRuleVersion);
    if (!started) {
        return Result<Guid>::Failure(started.Error());
    }

    hasher.Update(writer.View());
    for (const MeshBatch& batch : batches) {
        if (auto added = HashBatch(writer, batch, hasher); !added) {
            return Result<Guid>::Failure(added.Error());
        }
    }

    const ContentHash hash = hasher.Finish();
    const Span<const uint8> parts[] = {Span<const uint8>(hash.bytes)};
    return Result<Guid>::Success(DeriveGuid(BatchKeyDomain, parts));
}

} // namespace

Result<void> GroupMeshes(Allocator& allocator, Array<SourceMesh>& meshes,
                         MeshBatchSet& out) noexcept {
    out.batches.Clear();
    out.instances = 0;
    algo::Sort(meshes.View(), [](const SourceMesh& left, const SourceMesh& right) noexcept {
        const int32 group = CompareGroup(left, right);
        return group != 0 ? group < 0 : CompareSource(left, right) < 0;
    });

    Array<GroupRange> ranges(allocator);
    for (usize index = 0; index < meshes.Size(); ++index) {
        if (index > 0 && CompareGroup(meshes[index - 1], meshes[index]) == 0) {
            ++ranges[ranges.Size() - 1].count;
            continue;
        }

        if (!ranges.TryPushBack(GroupRange{GroupHash(meshes[index]), index, 1})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 해시가 같으면 앞의 정렬(기준 byte 순)을 지킨다.
    algo::Sort(ranges.View(), [](const GroupRange& left, const GroupRange& right) noexcept {
        const int32 order =
            CompareBytes(Span<const uint8>(left.hash.bytes), Span<const uint8>(right.hash.bytes));
        return order != 0 ? order < 0 : left.first < right.first;
    });
    if (!out.batches.TryReserve(ranges.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const GroupRange& range : ranges) {
        MeshBatch batch(allocator);
        const Span<const uint8> parts[] = {Span<const uint8>(range.hash.bytes)};
        batch.node = DeriveGuid(BatchNodeDomain, parts);
        auto made = NameBatch(out.batches.View(), batch);
        if (made) {
            made = JoinInstances(meshes.View().Slice(range.first, range.count), batch);
        }

        if (!made) {
            return made;
        }

        const usize total = out.instances + batch.transforms.Size();
        if (total > NumericLimits<uint32>::Max()) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        out.instances = static_cast<uint32>(total);
        batch.record = Move(meshes[range.first].record);
        batch.firstActor = meshes[range.first].actor;
        batch.firstName = Move(meshes[range.first].name);
        batch.sources = static_cast<uint32>(range.count);
        if (auto added = out.batches.TryPushBack(Move(batch)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    auto key = KeyOf(allocator, out.batches.View());
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    out.key = key.Value();
    return Result<void>::Success();
}

} // namespace rocks::mesh_batch
