#include "NameFinder.h"

#include "../EditorMeshLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

namespace name_finder_file {

namespace {

using NameTextSet = HashSet<NameTextId>;

Result<void> AddNew(NameTextSet& known, Span<const NameTextId> names,
                    Array<NameTextId>& out) noexcept {
    for (const NameTextId name : names) {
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
    : allocator_(allocator), packages_(packages), texts_(allocator),
      reader_(allocator, packages, texts_), closed_(allocator), open_(allocator),
      parameters_(allocator), matches_(allocator), skipped_(allocator) {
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
    skipped_.Clear();
}

uint64 NameFinder::OpenStamp() const noexcept {
    uint64 stamp = Hash<uint64>{}(packages_.Count());
    for (usize index = 0; index < packages_.Count(); ++index) {
        const EditorPackageInfo& info = packages_.At(index);
        stamp = HashCombine(stamp, SeededHash<AssetId>{}(info.id));
        // 다시 연 패키지는 세대가 처음 값으로 돌아간다.
        stamp = HashCombine(stamp, Hash<ObjectHandle>{}(info.package));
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
            if (auto skipped = Skip(info.id, read.Error()); !skipped) {
                return skipped;
            }

            continue;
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

Result<void> NameFinder::Skip(AssetId asset, ErrorCode error) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(error);
    }

    if (skipped_.Contains(asset)) {
        return Result<void>::Success();
    }

    Log::Warning(LogEditorMesh, "Find/Replace leaves out the asset {Asset}: {Error}", asset,
                 ErrorCodeName(error));
    return skipped_.Add(asset) ? Result<void>::Success()
                               : Result<void>::Failure(ErrorCode::OutOfMemory);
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

Result<const Array<NameTextId>*> NameFinder::Parameters(AssetId material) noexcept {
    using NamesResult = Result<const Array<NameTextId>*>;
    if (const Array<NameTextId>* const known = parameters_.Find(material)) {
        return NamesResult::Success(known);
    }

    Array<NameTextId> names(allocator_);
    if (auto read = reader_.ReadParameters(material, names); !read) {
        if (auto skipped = Skip(material, read.Error()); !skipped) {
            return NamesResult::Failure(skipped.Error());
        }

        names.Clear();
    }

    if (auto added = parameters_.InsertOrAssign(material, Move(names)); !added) {
        return NamesResult::Failure(ErrorCode::OutOfMemory);
    }

    return NamesResult::Success(parameters_.Find(material));
}

Result<void> NameFinder::AddParameters(const NamedAsset& asset, const NameFindSettings& settings,
                                       NameFindResult& out) noexcept {
    NameTextSet known(allocator_);
    for (const AssetId material : asset.materials) {
        const auto names = Parameters(material);
        if (!names) {
            return Result<void>::Failure(names.Error());
        }

        // 머티리얼은 처음 물을 때 읽으므로 테이블에 새 글이 들 수 있다.
        Array<NameTextId> matching(allocator_);
        auto added = MatchTexts(settings);
        if (added) {
            added = AddMatches(names.Value()->View(), matching);
        }

        if (added && !matching.IsEmpty()) {
            added = AddNew(known, matching.View(), out.parameters);
            // 읽지 못하는 부모면 위에서 이름이 비었다.
            const auto base = reader_.FindBaseMaterial(material);
            if (added && base && !out.materials.Contains(base.Value())) {
                added = out.materials.TryPushBack(base.Value());
            }
        }

        if (!added) {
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

Result<void> NameFinder::MatchTexts(const NameFindSettings& settings) noexcept {
    if (auto reserved = matches_.TryReserve(texts_.Count()); !reserved) {
        return reserved;
    }

    const NameMatch match = settings.Match();
    for (usize id = matches_.Size(); id < texts_.Count(); ++id) {
        (void)matches_.TryPushBack(match.Matches(texts_.At(static_cast<NameTextId>(id))));
    }

    return Result<void>::Success();
}

Result<void> NameFinder::AddMatches(Span<const NameTextId> names,
                                    Array<NameTextId>& out) const noexcept {
    for (const NameTextId name : names) {
        if (!matches_[name]) {
            continue;
        }

        if (auto added = out.TryPushBack(name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NameFinder::FindIn(const NamedAsset& asset, const NameFindSettings& settings,
                                Array<NameFindResult>& out) noexcept {
    if (!settings.skeleton.IsNull() && asset.skeleton != settings.skeleton) {
        return Result<void>::Success();
    }

    NameFindResult result(allocator_);
    auto found = AddMatches(asset.names.View(), result.names);
    if (found && settings.morphTargets) {
        found = AddMatches(asset.morphs.View(), result.morphs);
    }

    if (found && settings.materials) {
        found = AddParameters(asset, settings, result);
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

    matches_.Clear();
    auto found = MatchTexts(settings);
    if (found) {
        found =
            ForEach([&](const NamedAsset& asset) noexcept { return FindIn(asset, settings, out); });
    }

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

Result<void> NameFinder::CollectNames(Array<NameTextId>& out) noexcept {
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

    out.Sort([this](NameTextId left, NameTextId right) noexcept {
        return CompareText(texts_.At(left), texts_.At(right)) < 0;
    });
    return Result<void>::Success();
}

} // namespace rocks::editor
