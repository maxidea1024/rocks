#include "EditorAssetSourceImpl.h"

#include <AssetDatabase/AssetIndex.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>

// 저장하지 않은 편집본의 쿠킹이다(Docs/Design/AssetSystem 22.10절 — AS5h).
namespace rocks {

namespace {

// 편집본 목록을 바꿀 수 있는지다(SetEditedCopy·ClearEditedCopy의 공통 검사).
Result<void> CheckEditedCopyCall(const EditorAssetSource::Impl* impl, AssetId asset) noexcept {
    if (impl == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!detail::OnEditorSourceThread(*impl)) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (impl->inListener) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return detail::EditorPrepareThreaded(*impl) ? Result<void>::Success()
                                                : Result<void>::Failure(ErrorCode::Unsupported);
}

const EditedCopy* FindCopy(const EditorAssetSource::Impl& impl, AssetId asset) noexcept {
    for (const EditedCopy& copy : impl.editedCopies) {
        if (copy.asset == asset) {
            return &copy;
        }
    }

    return nullptr;
}

// 같은 에셋의 편집본을 made로 바꾸거나 더한다. 실패하면 앞의 상태다.
Result<void> StoreCopy(EditorAssetSource::Impl& impl, EditedCopy&& made) noexcept {
    for (EditedCopy& copy : impl.editedCopies) {
        if (copy.asset == made.asset) {
            copy = Move(made);
            impl.editedCopiesChanged = true;
            return Result<void>::Success();
        }
    }

    if (auto pushed = impl.editedCopies.TryPushBack(Move(made)); !pushed) {
        return pushed;
    }

    impl.editedCopiesChanged = true;
    return Result<void>::Success();
}

// 스냅숏의 편집본 항목을 사본으로 다시 읽는다. 읽지 못한 사본은 Error로 남긴다 — 그 항목이
// 스냅숏에서 빠지므로 그 에셋을 쓰는 준비가 실패한다(저장된 내용으로 몰래 바꾸지 않는다).
Result<void> OverlayEditedCopies(EditorAssetSource::Impl& impl) noexcept {
    for (const EditedCopyFileSystem::Row& row : impl.editedFiles->Rows()) {
        if (auto read = impl.snapshot->Refresh(*impl.editedFiles, row.mount, row.fileName.View(),
                                               PackageReadOptions{});
            !read) {
            return read;
        }

        auto found = impl.snapshot->FindById(row.asset);
        if (!found) {
            Log::Error(detail::LogEditorAssetSource,
                       "The unsaved copy {Path} of {Asset} could not be read ({Error}); the asset "
                       "cannot be shown until it changes again",
                       row.to.View(), row.asset, ErrorCodeName(found.Error()));
            continue;
        }

        // 미리보기 사본은 원본의 용도로 쿠킹한다(EPS20).
        const EditedCopy* copy = FindCopy(impl, row.asset);
        if (copy != nullptr && !copy->original.IsNull()) {
            if (auto marked = impl.snapshot->MarkCopy(row.asset, copy->original, copy->use);
                !marked) {
                return marked;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> detail::RefreshEditorSnapshot(EditorAssetSource::Impl& impl) noexcept {
    const AssetIndex& index = *impl.config.index;
    const uint64 revision = index.Revision();
    const uint64 derived = index.DerivedRevision();
    if (impl.snapshotSource == revision && !impl.editedCopiesChanged) {
        if (impl.snapshotDerived == derived) {
            return Result<void>::Success();
        }

        // 파생 에셋의 가상 항목만 바뀌었으면 그 부분만 복사한다(24.7절).
        const uint64 copying = EditorSourceNow(impl);
        if (auto copied = index.CopyDerivedTo(*impl.snapshot); !copied) {
            return copied;
        }

        impl.snapshotDerived = derived;
        ++impl.totals.snapshotCopies;
        impl.totals.lastSnapshotNanoseconds = EditorSourceNow(impl) - copying;
        return Result<void>::Success();
    }

    EditedCopyFileSystem::Table table(impl.allocator);
    if (auto made = EditedCopyFileSystem::MakeTable(impl.allocator, impl.editedCopies.View(),
                                                    *impl.config.index, table);
        !made) {
        return made;
    }

    const uint64 copying = EditorSourceNow(impl);
    // 복사에 실패하면 스냅숏과 표가 옛 판 그대로다. 같은 layout이라 복사 실패는 할당 실패뿐이다.
    if (auto copied = index.CopyTo(*impl.snapshot); !copied) {
        return copied;
    }

    // 덮다가 실패하면 스냅숏이 반쯤 바뀌었다 — 끝날 때까지 바뀐 것으로 두어 다음 넘기기가 다시
    // 만든다.
    impl.editedCopiesChanged = true;
    impl.snapshotSource = revision;
    impl.snapshotDerived = derived;
    impl.editedFiles->SetTable(Move(table));
    if (auto overlaid = OverlayEditedCopies(impl); !overlaid) {
        return overlaid;
    }

    impl.editedCopiesChanged = false;
    ++impl.totals.snapshotCopies;
    impl.totals.lastSnapshotNanoseconds = EditorSourceNow(impl) - copying;
    return Result<void>::Success();
}

Result<detail::EditorSourceEntry> detail::FindEditorSourceEntry(const EditorAssetSource::Impl& impl,
                                                                AssetId asset) noexcept {
    auto found = impl.config.index->FindById(asset);
    if (found) {
        return Result<EditorSourceEntry>::Success({found.Value(), found.Value()->path.View()});
    }

    const EditedCopy* copy = found.Error() == ErrorCode::NotFound ? FindCopy(impl, asset) : nullptr;
    if (copy == nullptr || copy->original.IsNull()) {
        return Result<EditorSourceEntry>::Failure(found.Error());
    }

    auto original = impl.config.index->FindById(copy->original);
    if (!original) {
        return Result<EditorSourceEntry>::Failure(original.Error());
    }

    return Result<EditorSourceEntry>::Success({original.Value(), copy->previewPath.View()});
}

Result<void> EditorAssetSource::SetEditedCopy(AssetId asset, StringView absolutePath) noexcept {
    if (auto allowed = CheckEditedCopyCall(impl_.Get(), asset); !allowed) {
        return allowed;
    }

    if (absolutePath.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (const EditedCopy* before = FindCopy(*impl_, asset);
        before != nullptr && !before->original.IsNull()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    EditedCopy made(impl_->allocator);
    made.asset = asset;
    if (auto assigned = made.path.TryAssign(absolutePath); !assigned) {
        return assigned;
    }

    return StoreCopy(*impl_, Move(made));
}

Result<void> EditorAssetSource::SetPreviewCopy(AssetId preview, AssetId original,
                                               StringView absolutePath,
                                               const AssetCopyUse& use) noexcept {
    if (auto allowed = CheckEditedCopyCall(impl_.Get(), preview); !allowed) {
        return allowed;
    }

    if (absolutePath.IsEmpty() || original.IsNull() || original == preview) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto indexed = impl_->config.index->FindById(preview);
    if (indexed || indexed.Error() == ErrorCode::AlreadyExists) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (const EditedCopy* before = FindCopy(*impl_, preview);
        before != nullptr && before->original.IsNull()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto found = impl_->config.index->FindById(original); !found) {
        return Result<void>::Failure(found.Error());
    }

    EditedCopy made(impl_->allocator);
    made.asset = preview;
    made.original = original;
    made.use = use;
    if (auto assigned = made.path.TryAssign(absolutePath); !assigned) {
        return assigned;
    }

    if (auto named = MakePreviewCopyPath(preview, made.previewPath); !named) {
        return named;
    }

    return StoreCopy(*impl_, Move(made));
}

Result<void> EditorAssetSource::ClearEditedCopy(AssetId asset) noexcept {
    if (auto allowed = CheckEditedCopyCall(impl_.Get(), asset); !allowed) {
        return allowed;
    }

    for (usize at = 0; at < impl_->editedCopies.Size(); ++at) {
        if (impl_->editedCopies[at].asset == asset) {
            // 줄이기라 할당하지 않는다.
            (void)impl_->editedCopies.TryRemoveAt(at);
            impl_->editedCopiesChanged = true;
            break;
        }
    }

    return Result<void>::Success();
}

bool EditorAssetSource::IsReadingEditedCopy(StringView absolutePath) const noexcept {
    if (impl_ == nullptr) {
        platform::Fatal("EditorAssetSource used before Initialize");
    }

    detail::RequireEditorSourceThread(*impl_);
    for (const EditedCopy& copy : impl_->editedCopies) {
        if (copy.path.View() == absolutePath) {
            return true;
        }
    }

    // 넘긴 일은 거둘 때까지 넘길 때의 표로 읽는다.
    return impl_->job.active && impl_->editedFiles && impl_->editedFiles->ReadsCopy(absolutePath);
}

} // namespace rocks
