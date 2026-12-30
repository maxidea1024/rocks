#include <AssetRuntime/AssetDuplicateGroup.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Fatal.h>

// 묶음 복제 문맥 구현이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G1).
namespace rocks {

namespace {

constexpr LogCategory LogAssetDuplicateGroup{"AssetDuplicateGroup"};

} // namespace

AssetDuplicateGroup::AssetDuplicateGroup(Allocator& allocator, ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         const AssetTypeHookTable& hooks,
                                         Span<const PackageAssetRemap> table,
                                         AssetDuplicateSourceLookup lookup, void* user,
                                         AssetDuplicateBulkReader readBulk) noexcept
    : registry_(&registry), access_(&access), hooks_(&hooks), table_(table), lookup_(lookup),
      user_(user), readBulk_(readBulk), entries_(allocator) {
}

AssetId AssetDuplicateGroup::CopyOf(AssetId original) const noexcept {
    if (original.IsNull()) {
        return AssetId{};
    }

    const AssetId mapped = RemapPackageAssetId(table_, original);
    return mapped == original ? AssetId{} : mapped;
}

Result<ObjectHandle> AssetDuplicateGroup::Source(AssetId original) const noexcept {
    if (CopyOf(original).IsNull()) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    return lookup_(user_, original);
}

Result<Span<const uint8>>
AssetDuplicateGroup::ReadSourceBulk(AssetId original, const BulkDataRef& ref) const noexcept {
    if (CopyOf(original).IsNull()) {
        return Result<Span<const uint8>>::Failure(ErrorCode::InvalidArgument);
    }

    if (readBulk_ == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return readBulk_(user_, original, ref);
}

usize AssetDuplicateGroup::FindEntry(AssetId original, Guid kind) const noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].original == original && entries_[index].kind == kind) {
            return index;
        }
    }

    return entries_.Size();
}

Result<const AssetDuplicateRecord*> AssetDuplicateGroup::Record(AssetId original,
                                                                Guid kind) noexcept {
    using Out = const AssetDuplicateRecord*;
    const AssetId copy = CopyOf(original);
    if (copy.IsNull()) {
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    usize at = FindEntry(original, kind);
    if (at < entries_.Size()) {
        if (entries_[at].building) {
            Log::Error(LogAssetDuplicateGroup,
                       "Duplicate record {Kind} of asset {Asset} was requested while it was being "
                       "built; the group duplicate has a cycle",
                       kind, original);
            return Result<Out>::Failure(ErrorCode::Unsupported);
        }

        return Result<Out>::Success(entries_[at].record.Get());
    }

    auto source = lookup_(user_, original);
    if (!source) {
        return Result<Out>::Failure(source.Error());
    }

    // 타입 lease는 id만 읽고 hook을 부르기 전에 놓는다(hook이 같은 객체를 다시 조회한다).
    TypeId typeId{};
    {
        auto type = registry_->AcquireType(*access_, source.Value());
        if (!type) {
            return Result<Out>::Failure(type.Error());
        }

        typeId = type.Value().Id();
    }

    Entry entry;
    entry.original = original;
    entry.kind = kind;
    entry.building = true;
    if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
        return Result<Out>::Failure(pushed.Error());
    }

    at = entries_.Size() - 1;
    auto made = hooks_->MakeDuplicateRecord(*registry_, *access_, source.Value(), typeId, copy,
                                            *this, kind);
    // 재귀 기록은 at 뒤에만 항목을 더하므로 at은 그대로다. 실패하면 이 항목만 지운다(뒤 항목은
    // 성공한 재귀 기록이라 남긴다 — 열쇠로 찾으므로 번호가 당겨져도 된다).
    if (!made || made.Value().Get() == nullptr) {
        const ErrorCode error = made ? ErrorCode::InvalidArgument : made.Error();
        if (made) {
            Log::Error(LogAssetDuplicateGroup,
                       "Duplicate record hook returned no record {Kind} for asset {Asset}", kind,
                       original);
        }

        // at은 위에서 더한 항목이라 지우기가 실패할 수 없다(실패면 표가 깨졌다).
        if (!entries_.TryRemoveAt(at)) {
            platform::Fatal("AssetDuplicateGroup lost its building record entry");
        }

        return Result<Out>::Failure(error);
    }

    entries_[at].record = Move(made.Value());
    entries_[at].building = false;
    return Result<Out>::Success(entries_[at].record.Get());
}

} // namespace rocks
