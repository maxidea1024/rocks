#include "EditorAssetSourceImpl.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>

// 에디터 소스 client다(Docs/Design/AssetSystem 22.4절 5 "client"·"AS5d2 세부" — AS5d2a).
namespace rocks {

namespace {

// bundle을 호출자 allocator의 out으로 옮긴다.
Result<void> CopyPrimaryBundles(Span<const CookTargetBundle> bundles,
                                AssetPrimaryInfo& out) noexcept {
    Allocator& allocator = out.bundles.GetAllocator();
    if (auto reserved = out.bundles.TryReserve(bundles.Size()); !reserved) {
        return reserved;
    }

    for (const CookTargetBundle& bundle : bundles) {
        AssetPrimaryBundle copy(allocator);
        if (auto assigned = copy.name.TryAssign(bundle.name.View()); !assigned) {
            return assigned;
        }

        if (auto copied = copy.members.TryAppend(bundle.members.View()); !copied) {
            return copied;
        }

        (void)out.bundles.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

Result<void> FillPrimaryInfo(EditorAssetSource::Impl& impl, AssetId asset,
                             AssetPrimaryInfo& out) noexcept {
    auto found = detail::FindEditorSourceEntry(impl, asset);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const AssetIndexEntry& entry = *found.Value().entry;
    auto primary = impl.judge.Judge(entry);
    if (!primary) {
        return Result<void>::Failure(primary.Error());
    }

    if (!primary.Value()) {
        return Result<void>::Success();
    }

    // 조회와 쿠킹 둘 다 실패로 답한다(조용히 빼지 않는다 — 22.4절 5 판정 helper).
    if (!CookBundleTagsValid(entry)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<CookTargetBundle> bundles(impl.allocator);
    if (auto collected = CollectCookBundles(impl.allocator, entry, bundles); !collected) {
        return collected;
    }

    if (auto copied = CopyPrimaryBundles(bundles.View(), out); !copied) {
        return copied;
    }

    out.primary = true;
    return Result<void>::Success();
}

// 조회 앞에서 색인의 가상 항목을 맞춘다. 지연 명령은 Begin보다 먼저 AssetType을 묻는다. 준비 통지
// 안에서는 색인을 바꾸지 않는다.
Result<void> RefreshForQuery(EditorAssetSource::Impl& impl) noexcept {
    return impl.inListener ? Result<void>::Success() : impl.derived.Refresh();
}

} // namespace

EditorAssetSourceClient::EditorAssetSourceClient(CreationKey,
                                                 EditorAssetSource::Impl& source) noexcept
    : source_(&source), delivered_(source.allocator), deliveredOrder_(source.allocator),
      superseded_(source.allocator), warned_(source.allocator), notify_(source.allocator) {
}

EditorAssetSourceClient::~EditorAssetSourceClient() = default;

Result<AssetPrepareHandle> EditorAssetSourceClient::Begin(AssetId asset,
                                                          LoadPriority priority) noexcept {
    return detail::BeginEditorPrepare(*source_, *this, asset, priority);
}

Result<void> EditorAssetSourceClient::SetPriority(AssetPrepareHandle handle,
                                                  LoadPriority priority) noexcept {
    return detail::SetEditorPreparePriority(*source_, *this, handle, priority);
}

AssetPrepareStatus EditorAssetSourceClient::Status(AssetPrepareHandle handle) const noexcept {
    return detail::EditorPrepareStatus(*source_, *this, handle);
}

void EditorAssetSourceClient::Release(AssetPrepareHandle handle) noexcept {
    detail::ReleaseEditorPrepare(*source_, *this, handle);
}

DerivedAssetRecipes* EditorAssetSourceClient::DerivedRecipes() noexcept {
    return &source_->derived;
}

Result<AssetId> EditorAssetSourceClient::FindByPath(StringView path) const noexcept {
    if (!detail::OnEditorSourceThread(*source_)) {
        return Result<AssetId>::Failure(ErrorCode::WrongThread);
    }

    auto parsed = ParseLogicalPath(source_->allocator, path, nullptr);
    if (!parsed) {
        return Result<AssetId>::Failure(
            parsed.Error() == ErrorCode::OutOfMemory ? parsed.Error() : ErrorCode::InvalidArgument);
    }

    auto found = source_->config.index->FindByPath(parsed.Value());
    if (!found) {
        return Result<AssetId>::Failure(found.Error());
    }

    return Result<AssetId>::Success(found.Value()->id);
}

Result<TypeId> EditorAssetSourceClient::AssetType(AssetId asset) const noexcept {
    if (!detail::OnEditorSourceThread(*source_)) {
        return Result<TypeId>::Failure(ErrorCode::WrongThread);
    }

    if (auto refreshed = RefreshForQuery(*source_); !refreshed) {
        return Result<TypeId>::Failure(refreshed.Error());
    }

    auto found = detail::FindEditorSourceEntry(*source_, asset);
    if (!found) {
        return Result<TypeId>::Failure(found.Error());
    }

    return Result<TypeId>::Success(found.Value().entry->type);
}

Result<void> EditorAssetSourceClient::PrimaryInfo(AssetId asset,
                                                  AssetPrimaryInfo& out) const noexcept {
    out.primary = false;
    out.bundles.Clear();
    if (!detail::OnEditorSourceThread(*source_)) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (auto refreshed = RefreshForQuery(*source_); !refreshed) {
        return refreshed;
    }

    auto filled = FillPrimaryInfo(*source_, asset, out);
    if (!filled) {
        out.primary = false;
        out.bundles.Clear();
    }

    return filled;
}

Result<void> EditorAssetSourceClient::ListPrimaryAssets(TypeId type,
                                                        Array<AssetId>& out) const noexcept {
    if (!detail::OnEditorSourceThread(*source_)) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    Array<const AssetIndexEntry*> entries(source_->allocator);
    if (auto listed = source_->config.index->ListByType(type, source_->config.types, entries);
        !listed) {
        return listed;
    }

    Array<AssetId> found(source_->allocator);
    for (const AssetIndexEntry* entry : entries) {
        if (entry->duplicateId) {
            continue;
        }

        auto primary = source_->judge.Judge(*entry);
        if (!primary) {
            return Result<void>::Failure(primary.Error());
        }

        if (primary.Value()) {
            if (auto added = found.TryPushBack(entry->id); !added) {
                return added;
            }
        }
    }

    algo::Sort(found.View(), [](AssetId left, AssetId right) noexcept {
        return GuidLess(left.value, right.value);
    });
    return out.TryAppend(found.View());
}

} // namespace rocks
