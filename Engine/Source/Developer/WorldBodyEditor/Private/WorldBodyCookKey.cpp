#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Guid.h>
#include <Core/Hash/TypeHash.h>
#include <WorldBodyEditor/WorldBodyCookKey.h>

// 본문 에셋 쿠킹 처리기의 유도 키 입력이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C8).
namespace rocks {

WorldBodyCookKeyRows::WorldBodyCookKeyRows(Allocator& allocator) noexcept
    : allocator_(&allocator), cached_(allocator) {
}

void WorldBodyCookKeyRows::Bind(TypeRegistry* types) noexcept {
    if (types_ != types) {
        cached_.Clear();
    }

    types_ = types;
}

Result<const WorldBodyCookKeyRows::Cached*> WorldBodyCookKeyRows::Find(TypeId type) const noexcept {
    usize low = 0;
    usize high = cached_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(cached_[middle].type, type)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low == cached_.Size() || cached_[low].type != type) {
        Cached row(*allocator_);
        row.type = type;
        auto made = WorldTypeFingerprints(*allocator_, *types_, type,
                                          ClassDefaultsConfiguration::Cooked, row.value);
        if (!made) {
            if (made.Error() == ErrorCode::OutOfMemory) {
                return Result<const Cached*>::Failure(made.Error());
            }

            row.error = made.Error();
        }

        if (auto inserted = cached_.TryInsert(Move(row), low); !inserted) {
            return Result<const Cached*>::Failure(inserted.Error());
        }
    }

    return Result<const Cached*>::Success(&cached_[low]);
}

Result<void> WorldBodyCookKeyRows::Write(NuggetKeyWriter& writer,
                                         Array<TypeId>& types) const noexcept {
    if (types_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    algo::Sort(types.View(), &GuidLess);
    usize unique = 0;
    for (usize at = 0; at < types.Size(); ++at) {
        if (unique == 0 || types[unique - 1] != types[at]) {
            types[unique++] = types[at];
        }
    }

    // 부른 쪽이 이어서 타입마다 키를 쓴다. 겹친 꼬리를 남기지 않는다.
    if (auto trimmed = types.TryRemoveAt(unique, types.Size() - unique); !trimmed) {
        return trimmed;
    }

    writer.WriteList(unique);
    for (usize at = 0; at < unique; ++at) {
        auto cached = Find(types[at]);
        if (!cached) {
            return Result<void>::Failure(cached.Error());
        }

        const Cached& row = *cached.Value();
        writer.WriteGuid(row.type);
        if (row.error != ErrorCode::None) {
            writer.WriteU32(1);
            writer.WriteU32(static_cast<uint32>(row.error));
            continue;
        }

        writer.WriteU32(0);
        writer.WriteU32(row.value.schemaVersion);
        writer.WriteDigest(row.value.classDefaults);
        writer.WriteList(row.value.subobjects.Size());
        for (const ContentHash& subobject : row.value.subobjects) {
            writer.WriteDigest(subobject);
        }

        writer.WriteU32(row.value.editorOnly ? 1 : 0);
    }

    return Result<void>::Success();
}

Result<uint32> AppendWorldBodyTagTypes(const AssetIndexEntry& entry, StringView tagKey,
                                       Array<TypeId>& out) noexcept {
    uint32 invalid = 0;
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != tagKey) {
            continue;
        }

        auto parsed = TryParseGuid(tag.value.View());
        if (!parsed) {
            ++invalid;
            continue;
        }

        if (auto pushed = out.TryPushBack(parsed.Value()); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    return Result<uint32>::Success(invalid);
}

Result<void> CollectIndexHardClosure(const AssetIndex& index, Span<const AssetId> starts,
                                     TypeId representative, usize limit,
                                     Array<AssetId>& out) noexcept {
    out.Clear();
    HashSet<AssetId, SeededHash<AssetId>> seen(out.GetAllocator());
    const bool filtered = !(representative == TypeId{});
    // asset을 처음 만나면 담는다(대표 타입이 다르면 담지 않는다).
    auto visit = [&](AssetId asset) noexcept -> Result<void> {
        if (seen.Contains(asset)) {
            return Result<void>::Success();
        }

        if (filtered) {
            auto found = index.FindById(asset);
            if (!found) {
                return found.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                            : Result<void>::Failure(found.Error());
            }

            if (!(found.Value()->type == representative)) {
                return Result<void>::Success();
            }
        }

        if (out.Size() >= limit) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto added = seen.Add(asset); !added) {
            return Result<void>::Failure(added.Error());
        }

        return out.TryPushBack(asset);
    };

    for (const AssetId start : starts) {
        if (auto visited = visit(start); !visited) {
            return visited;
        }
    }

    // out이 곧 걷기 줄이다(처음 만난 순).
    for (usize cursor = 0; cursor < out.Size(); ++cursor) {
        auto found = index.FindById(out[cursor]);
        if (!found) {
            if (found.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Result<void>::Failure(found.Error());
        }

        for (const PackageDependencyEntry& dependency : found.Value()->dependencies) {
            if (dependency.kind != PackageDependencyKind::Hard) {
                continue;
            }

            if (auto visited = visit(dependency.asset); !visited) {
                return visited;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
