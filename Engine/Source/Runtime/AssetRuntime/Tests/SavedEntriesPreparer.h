#pragma once

#include "LoaderTestSupport.h"

#include <AssetRuntime/AssetPackagePreparer.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>

// 매니페스트 항목만으로 도는 패키지 준비자다. 실제 에셋(텍스처·머티리얼 등)을 쿠킹해 두고 다시
// 저장하는 시험이 쓴다(Docs/Design/RocksStrata 49.7절). 준비는 다음 Pump에서 끝난다. 준비 순서와
// 실패를 손으로 돌리는 시험은 TestPreparer(PrepareTestSupport.h)를 쓴다.
//
// 사용 예:
//   SavedEntriesPreparer preparer(allocator);
//   for (const CookedManifestEntry& entry : manifest.entries) { preparer.Save(entry); }
//   config.preparer = &preparer;
//   ...
//   preparer.Save(changedEntry);                  // 디스크의 파일이 바뀌었다
//   manager.RefreshAssets(ids);
namespace rocks::asset_test {

class SavedEntriesPreparer final : public AssetPackagePreparer {
public:
    explicit SavedEntriesPreparer(Allocator& allocator) noexcept
        : allocator_(allocator), saved_(allocator), handles_(allocator) {
    }

    // 디스크의 항목을 entry로 한다(다음 준비부터 이 항목을 넘긴다).
    bool Save(const CookedManifestEntry& entry) noexcept {
        CookedManifestEntry copy(allocator_);
        if (!CopyCookedManifestEntry(entry, copy)) {
            return false;
        }

        for (CookedManifestEntry& existing : saved_) {
            if (existing.asset == entry.asset) {
                existing = Move(copy);
                return true;
            }
        }

        return saved_.TryPushBack(Move(copy)).IsOk();
    }

    Result<AssetPrepareHandle> Begin(AssetId asset, LoadPriority) noexcept override {
        if (Find(asset) == nullptr) {
            return Result<AssetPrepareHandle>::Failure(ErrorCode::NotFound);
        }

        Handle handle;
        handle.asset = asset;
        // 칸을 다시 쓰지 않는다(놓은 handle을 쓰면 used가 거짓이라 드러난다).
        if (!handles_.TryPushBack(handle)) {
            return Result<AssetPrepareHandle>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<AssetPrepareHandle>::Success(
            AssetPrepareHandle{static_cast<uint32>(handles_.Size() - 1), 1});
    }

    // 준비는 모두 다음 Pump에서 끝나므로 순서가 없다.
    Result<void> SetPriority(AssetPrepareHandle, LoadPriority) noexcept override {
        return Result<void>::Success();
    }

    AssetPrepareStatus Status(AssetPrepareHandle handle) const noexcept override {
        CHECK(handle.index < handles_.Size() && handles_[handle.index].used);
        return handles_[handle.index].status;
    }

    void Release(AssetPrepareHandle handle) noexcept override {
        CHECK(handle.index < handles_.Size() && handles_[handle.index].used);
        handles_[handle.index].used = false;
    }

    Result<void> Pump(AssetEntrySink& sink, AssetPrepareWork) noexcept override {
        for (Handle& handle : handles_) {
            if (handle.used && handle.status.state == AssetPrepareState::Pending &&
                handle.asset != held) {
                if (handle.asset == broken) {
                    Fail(handle, ErrorCode::CorruptData);
                } else {
                    Deliver(handle, sink);
                }
            }
        }

        return Result<void>::Success();
    }

    Result<AssetId> FindByPath(StringView path) const noexcept override {
        for (const CookedManifestEntry& entry : saved_) {
            if (entry.pathHint.View() == path) {
                return Result<AssetId>::Success(entry.asset);
            }
        }

        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    Result<TypeId> AssetType(AssetId asset) const noexcept override {
        const CookedManifestEntry* entry = Find(asset);
        return entry != nullptr ? Result<TypeId>::Success(entry->type)
                                : Result<TypeId>::Failure(ErrorCode::NotFound);
    }

    Result<void> PrimaryInfo(AssetId asset, AssetPrimaryInfo& out) const noexcept override {
        out.primary = false;
        out.bundles.Clear();
        const CookedManifestEntry* const entry = Find(asset);
        if (entry == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!IsPrimary(*entry)) {
            return Result<void>::Success();
        }

        if (!CopyBundles(*entry, out)) {
            out.bundles.Clear();
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        out.primary = true;
        return Result<void>::Success();
    }

    // 대표 타입이 정확히 type인 것만 답한다. 순서는 처음 Save한 순서이므로 AssetId 순으로 넣는다.
    Result<void> ListPrimaryAssets(TypeId type, Array<AssetId>& out) const noexcept override {
        if (type == TypeId{}) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const CookedManifestEntry& entry : saved_) {
            if (entry.type != type || !IsPrimary(entry)) {
                continue;
            }

            if (auto added = out.TryPushBack(entry.asset); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 준비를 끝내지 않을 에셋이다. 쿠킹이 오래 걸리는 에셋을 흉내 낸다. 비우면 다음 Pump에 끝난다.
    AssetId held{};
    // 준비가 CorruptData로 실패할 에셋이다. 쿠킹하지 못하는 에셋을 흉내 낸다.
    AssetId broken{};

private:
    struct Handle {
        bool used = true;
        AssetId asset;
        AssetPrepareStatus status;
    };

    static bool IsPrimary(const CookedManifestEntry& entry) noexcept {
        return (entry.flags & static_cast<uint32>(CookedManifestFlags::PrimaryAsset)) != 0;
    }

    static bool CopyBundles(const CookedManifestEntry& entry, AssetPrimaryInfo& out) noexcept {
        for (const CookedManifestBundle& bundle : entry.bundles) {
            AssetPrimaryBundle copy(out.bundles.GetAllocator());
            if (!copy.name.TryAssign(bundle.name.View())) {
                return false;
            }

            for (const AssetId member : bundle.members) {
                if (!copy.members.TryPushBack(member)) {
                    return false;
                }
            }

            if (!out.bundles.TryPushBack(Move(copy))) {
                return false;
            }
        }

        return true;
    }

    const CookedManifestEntry* Find(AssetId asset) const noexcept {
        for (const CookedManifestEntry& entry : saved_) {
            if (entry.asset == asset) {
                return &entry;
            }
        }

        return nullptr;
    }

    static void Fail(Handle& handle, ErrorCode error) noexcept {
        handle.status.state = AssetPrepareState::Failed;
        handle.status.error = error;
        handle.status.diagnostic.error = error;
        handle.status.diagnostic.asset = handle.asset;
    }

    // handle 에셋과 그 Hard 의존(전이)의 항목을 넘긴다. 내려가는 중인 것이 있으면 다음 Pump로
    // 미룬다.
    void Deliver(Handle& handle, AssetEntrySink& sink) noexcept {
        Array<AssetId> closure(allocator_);
        if (!closure.TryPushBack(handle.asset)) {
            Fail(handle, ErrorCode::OutOfMemory);
            return;
        }

        Array<CookedManifestEntry> add(allocator_);
        for (usize index = 0; index < closure.Size(); ++index) {
            const AssetId asset = closure[index];
            const CookedManifestEntry* entry = Find(asset);
            if (entry == nullptr) {
                Fail(handle, ErrorCode::NotFound);
                return;
            }

            for (const CookedManifestDependency& dependency : entry->dependencies) {
                bool listed = dependency.kind != PackageDependencyKind::Hard;
                for (const AssetId member : closure) {
                    listed = listed || member == dependency.asset;
                }

                if (!listed && !closure.TryPushBack(dependency.asset)) {
                    Fail(handle, ErrorCode::OutOfMemory);
                    return;
                }
            }

            const AssetEntryReplaceState state = sink.EntryReplaceState(asset);
            if (state == AssetEntryReplaceState::Draining) {
                return;
            }

            const CookedManifestEntry* current = sink.FindEntry(asset);
            if (state == AssetEntryReplaceState::Held ||
                (current != nullptr && SameCookedManifestEntry(*current, *entry))) {
                continue;
            }

            CookedManifestEntry copy(allocator_);
            if (!CopyCookedManifestEntry(*entry, copy) || !add.TryPushBack(Move(copy))) {
                Fail(handle, ErrorCode::OutOfMemory);
                return;
            }
        }

        if (!add.IsEmpty()) {
            AssetDiagnostic diagnostic;
            if (auto added = sink.AddEntries(add.View(), {}, &diagnostic); !added) {
                Fail(handle, added.Error());
                handle.status.diagnostic = diagnostic;
                return;
            }
        }

        handle.status.state = AssetPrepareState::Ready;
    }

    Allocator& allocator_;
    Array<CookedManifestEntry> saved_;
    Array<Handle> handles_;
};

} // namespace rocks::asset_test
