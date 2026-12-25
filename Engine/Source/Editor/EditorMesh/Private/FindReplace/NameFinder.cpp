#include "NameFinder.h"

#include <AnimationTools/NameReplacePlan.h>
#include <AnimationTools/NameText.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/HashSet.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace name_finder_file {

namespace {

using NameTextSet = HashSet<Name, NameTextHash, NameTextEqual>;

Result<void> AddNew(NameTextSet& known, Span<const Name> names, Array<Name>& out) noexcept {
    for (const Name name : names) {
        if (known.Contains(name)) {
            continue;
        }

        if (!known.Add(name)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto added = out.TryPushBack(name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 대소문자를 먼저 무시하고, 같으면 byte 차례다.
int CompareText(StringView left, StringView right) noexcept {
    const int folded = CompareIgnoringAsciiCase(left, right);
    return folded != 0 ? folded : StringView::CompareBytes(left, right);
}

} // namespace

} // namespace name_finder_file

using namespace name_finder_file;

NameFinder::NameFinder(Allocator& allocator, EditorPackageSet& packages) noexcept
    : allocator_(allocator), packages_(packages), reader_(allocator, packages), closed_(allocator),
      open_(allocator), parameters_(allocator) {
}

NamePool& NameFinder::Names() const noexcept {
    return *packages_.Registry().Names();
}

void NameFinder::Clear() noexcept {
    closed_.Clear();
    open_.Clear();
    parameters_.Clear();
    closedReady_ = false;
    openReady_ = false;
}

void NameFinder::Invalidate() noexcept {
    Clear();
}

uint64 NameFinder::OpenStamp() const noexcept {
    uint64 stamp = Hash<uint64>{}(packages_.Count());
    for (usize index = 0; index < packages_.Count(); ++index) {
        const EditorPackageInfo& info = packages_.At(index);
        stamp = HashCombine(stamp, SeededHash<AssetId>{}(info.id));
        stamp = HashCombine(stamp, Hash<uint64>{}(info.generation));
    }

    return stamp;
}

uint64 NameFinder::SourceStamp() const noexcept {
    const AssetIndex* const index = packages_.Index();
    return HashCombine(OpenStamp(), Hash<uint64>{}(index != nullptr ? index->Revision() : 0));
}

Result<bool> NameFinder::Update(AnimationNameKind kind) noexcept {
    const AssetIndex* const index = packages_.Index();
    if (index == nullptr) {
        Clear();
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    if (kind != kind_) {
        Clear();
        kind_ = kind;
    }

    const uint64 revision = index->Revision();
    const uint64 stamp = OpenStamp();
    const bool closed = !closedReady_ || indexRevision_ != revision;
    // 색인이 바뀌면 열린 메시의 머티리얼과 열린 에셋의 경로도 달라질 수 있다.
    const bool open = closed || !openReady_ || openStamp_ != stamp;
    if (!open) {
        return Result<bool>::Success(false);
    }

    parameters_.Clear();
    auto read = closed ? ReadClosed() : Result<void>::Success();
    if (read) {
        read = ReadOpen();
    }

    if (!read) {
        Clear();
        return Result<bool>::Failure(read.Error());
    }

    indexRevision_ = revision;
    openStamp_ = stamp;
    closedReady_ = true;
    openReady_ = true;
    return Result<bool>::Success(true);
}

Result<void> NameFinder::ReadClosed() noexcept {
    closed_.Clear();
    const AssetIndex& index = *packages_.Index();
    for (usize at = 0; at < index.Count(); ++at) {
        const AssetIndexEntry& entry = index.At(at);
        // id가 겹친 것은 열 수 없고, 고칠 수 없는 마운트의 것은 보이지 않는다.
        if (entry.duplicateId || packages_.ProtectsMount(entry.mount)) {
            continue;
        }

        NamedAsset asset(allocator_);
        if (auto read = reader_.ReadIndexed(entry, kind_, asset); !read) {
            return read;
        }

        if (!asset.HoldsNames()) {
            continue;
        }

        if (auto added = closed_.TryPushBack(Move(asset)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NameFinder::ReadOpen() noexcept {
    open_.Clear();
    for (usize at = 0; at < packages_.Count(); ++at) {
        const EditorPackageInfo& info = packages_.At(at);
        if (packages_.ProtectsMount(info.mount)) {
            continue;
        }

        NamedAsset asset(allocator_);
        if (auto read = reader_.ReadOpen(info, kind_, asset); !read) {
            return read;
        }

        if (!asset.HoldsNames()) {
            continue;
        }

        if (auto added = open_.TryPushBack(Move(asset)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

template <class Fn>
Result<void> NameFinder::ForEach(Fn&& fn) noexcept {
    for (const NamedAsset& asset : closed_) {
        if (packages_.Find(asset.id) != nullptr) {
            continue;
        }

        if (auto visited = fn(asset); !visited) {
            return visited;
        }
    }

    for (const NamedAsset& asset : open_) {
        if (auto visited = fn(asset); !visited) {
            return visited;
        }
    }

    return Result<void>::Success();
}

Result<const Array<Name>*> NameFinder::Parameters(AssetId material) noexcept {
    using NamesResult = Result<const Array<Name>*>;
    if (const Array<Name>* const known = parameters_.Find(material)) {
        return NamesResult::Success(known);
    }

    Array<Name> names(allocator_);
    if (auto read = reader_.ReadParameters(material, names); !read) {
        return NamesResult::Failure(read.Error());
    }

    if (auto added = parameters_.InsertOrAssign(material, Move(names)); !added) {
        return NamesResult::Failure(ErrorCode::OutOfMemory);
    }

    return NamesResult::Success(parameters_.Find(material));
}

Result<void> NameFinder::AddParameters(const NamedAsset& asset, Array<Name>& out) noexcept {
    NameTextSet known(allocator_);
    for (const AssetId material : asset.materials) {
        const auto names = Parameters(material);
        if (!names) {
            return Result<void>::Failure(names.Error());
        }

        if (auto added = AddNew(known, names.Value()->View(), out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NameFinder::SetPath(NameFindResult& result) const noexcept {
    // 저장한 패키지의 경로는 색인이 안다. 아직 저장하지 않은 것은 첫 저장의 경로다.
    if (const auto entry = packages_.Index()->FindById(result.id)) {
        return result.path.TryAssign(entry.Value()->path.View());
    }

    const EditorPackageInfo* const info = packages_.Find(result.id);
    if (info == nullptr) {
        return Result<void>::Success();
    }

    return result.path.TryAssign(info->logicalPath.IsEmpty() ? info->fileName.View()
                                                             : info->logicalPath.View());
}

Result<void> NameFinder::FindIn(const NamedAsset& asset, const NameFindSettings& settings,
                                Array<NameFindResult>& out) noexcept {
    if (!settings.skeleton.IsNull() && asset.skeleton != settings.skeleton) {
        return Result<void>::Success();
    }

    NameFindResult result(allocator_);
    const NameMatch match = settings.Match();
    auto found = CollectMatchingNames(Names(), asset.names.View(), match, result.names);
    if (found && settings.morphTargets) {
        found = CollectMatchingNames(Names(), asset.morphs.View(), match, result.morphs);
    }

    if (found && settings.materials) {
        Array<Name> parameters(allocator_);
        found = AddParameters(asset, parameters);
        if (found) {
            found = CollectMatchingNames(Names(), parameters.View(), match, result.parameters);
        }
    }

    if (!found) {
        return found;
    }

    if (result.names.IsEmpty() && result.morphs.IsEmpty() && result.parameters.IsEmpty()) {
        return Result<void>::Success();
    }

    result.id = asset.id;
    result.type = asset.type;
    if (auto path = SetPath(result); !path) {
        return path;
    }

    return out.TryPushBack(Move(result));
}

Result<void> NameFinder::Find(const NameFindSettings& settings,
                              Array<NameFindResult>& out) noexcept {
    out.Clear();
    if (settings.find.IsEmpty()) {
        return Result<void>::Success();
    }

    auto found =
        ForEach([&](const NamedAsset& asset) noexcept { return FindIn(asset, settings, out); });
    if (!found) {
        out.Clear();
        return found;
    }

    out.Sort([](const NameFindResult& left, const NameFindResult& right) noexcept {
        const int names = CompareText(left.Name(), right.Name());
        return names != 0 ? names < 0 : CompareText(left.path.View(), right.path.View()) < 0;
    });
    return Result<void>::Success();
}

Result<void> NameFinder::CollectNames(Array<Name>& out) noexcept {
    out.Clear();
    NameTextSet known(allocator_);
    auto collected = ForEach([&](const NamedAsset& asset) noexcept -> Result<void> {
        auto added = AddNew(known, asset.names.View(), out);
        if (added) {
            added = AddNew(known, asset.morphs.View(), out);
        }

        for (const AssetId material : asset.materials) {
            if (!added) {
                break;
            }

            const auto names = Parameters(material);
            added = names ? AddNew(known, names.Value()->View(), out)
                          : Result<void>::Failure(names.Error());
        }

        return added;
    });
    if (!collected) {
        out.Clear();
        return collected;
    }

    // 비교마다 이름을 푸는 대신 글을 한 번만 붙잡는다.
    struct Named {
        Name name{};
        NameLease lease{};
    };

    Array<Named> sorted(allocator_);
    for (const Name name : out) {
        auto lease = Names().Acquire(name);
        if (!lease) {
            out.Clear();
            return Result<void>::Failure(lease.Error());
        }

        if (auto added = sorted.TryPushBack(Named{name, Move(lease.Value())}); !added) {
            out.Clear();
            return added;
        }
    }

    sorted.Sort([](const Named& left, const Named& right) noexcept {
        return CompareText(left.lease.View(), right.lease.View()) < 0;
    });
    for (usize index = 0; index < sorted.Size(); ++index) {
        out[index] = sorted[index].name;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
