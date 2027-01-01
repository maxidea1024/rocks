#include <AssetRuntime/AssetBoundsDataExtension.h>
#include <AssetRuntime/AssetBoundsExtension.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <LevelAssetsEditor/AssetBoundsReader.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

// 이만큼 읽을 때마다 연 패키지를 닫는다. 큰 레벨의 메시 원본을 한꺼번에 들고 있지 않으면서, 메시가
// 함께 쓰는 의존 에셋을 메시마다 다시 열지 않는다.
constexpr usize AssetBoundsPerClose = 16;

bool AssetBoundsBefore(const AssetId& left, const AssetId& right) noexcept {
    return left.value.high != right.value.high ? left.value.high < right.value.high
                                               : left.value.low < right.value.low;
}

} // namespace

bool AssetBoundsReader::Find(const AssetId& asset, ComponentBounds& local) noexcept {
    const Row* const row = FindRow(asset);
    if (row == nullptr || !row->hasBounds) {
        return false;
    }

    local = row->bounds;
    return true;
}

const AssetBoundsData* AssetBoundsReader::FindData(const AssetId& asset, TypeId type) noexcept {
    const Row* const row = FindRow(asset);
    return row != nullptr && row->type == type ? row->data.Get() : nullptr;
}

const AssetBoundsReader::Row* AssetBoundsReader::FindRow(const AssetId& asset) noexcept {
    if (gathering_) {
        Row row;
        row.asset = asset;
        failed_ = failed_ || !rows_.TryPushBack(Move(row));
        return nullptr;
    }

    usize low = 0;
    usize high = rows_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (AssetBoundsBefore(rows_[middle].asset, asset)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < rows_.Size() && rows_[low].asset == asset ? &rows_[low] : nullptr;
}

Result<void> AssetBoundsReader::GatherResult() const noexcept {
    return failed_ ? Result<void>::Failure(ErrorCode::OutOfMemory) : Result<void>::Success();
}

Result<void> AssetBoundsReader::Read(EditorPackageSet& packages,
                                     const AssetTypeHookTable* hooks) noexcept {
    gathering_ = false;
    if (failed_) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (rows_.IsEmpty()) {
        return Result<void>::Success();
    }

    algo::Sort(rows_.View(), [](const Row& left, const Row& right) noexcept {
        return AssetBoundsBefore(left.asset, right.asset);
    });
    usize kept = 1;
    for (usize index = 1; index < rows_.Size(); ++index) {
        if (rows_[index].asset != rows_[kept - 1].asset) {
            rows_[kept++].asset = rows_[index].asset;
        }
    }

    if (auto cut = rows_.TryResize(kept); !cut) {
        return cut;
    }

    Array<AssetId> before(allocator_);
    if (auto listed = packages.CollectOpen(before); !listed) {
        return listed;
    }

    for (usize start = 0; start < rows_.Size();) {
        const usize end = math::Min(start + AssetBoundsPerClose, rows_.Size());
        auto read = Result<void>::Success();
        for (; start < end && read; ++start) {
            read = ReadRow(packages, hooks, rows_[start]);
        }

        auto closed = packages.CloseTemporary(before.View());
        if (!read) {
            return read;
        }

        if (!closed) {
            return closed;
        }
    }

    return Result<void>::Success();
}

AssetBoundsReader::Missing AssetBoundsReader::FindMissing() const noexcept {
    Missing missing;
    for (const Row& row : rows_) {
        if (row.hasBounds || row.data) {
            continue;
        }

        if (missing.count == 0) {
            missing.first = row.asset;
            missing.error = row.error;
        }

        ++missing.count;
    }

    return missing;
}

Result<void> AssetBoundsReader::ReadRow(EditorPackageSet& packages, const AssetTypeHookTable* hooks,
                                        Row& row) noexcept {
    auto read = ReadExtensions(packages, hooks, row);
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        return read;
    }

    row.error = read ? ErrorCode::NotFound : read.Error();
    return Result<void>::Success();
}

Result<void> AssetBoundsReader::ReadExtensions(EditorPackageSet& packages,
                                               const AssetTypeHookTable* hooks, Row& row) noexcept {
    auto opened = packages.Open(row.asset);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const ObjectAccessContext access = packages.Access();
    ObjectAccessScope scope(access);
    auto object = packages.Registry().FindChild(access, opened.Value(), StringView());
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto type = packages.Registry().AcquireType(access, object.Value());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    row.type = type.Value().Id();
    const auto find = [&](Guid kind) noexcept {
        return hooks != nullptr ? hooks->FindExtension(row.type, kind) : nullptr;
    };
    const auto* const box = static_cast<const AssetBoundsHook*>(find(AssetBoundsExtension));
    const auto* const data =
        static_cast<const AssetBoundsDataHook*>(find(AssetBoundsDataExtension));
    if (box == nullptr && data == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (data != nullptr) {
        auto copied = data->read(allocator_, packages.Registry(), access, object.Value());
        if (!copied) {
            return Result<void>::Failure(copied.Error());
        }

        row.data = Move(copied.Value());
    }

    return box != nullptr ? ReadBox(*box, packages.Registry(), access, object.Value(), row)
                          : Result<void>::Success();
}

Result<void> AssetBoundsReader::ReadBox(const AssetBoundsHook& hook, ObjectRegistry& registry,
                                        const ObjectAccessContext& access, ObjectHandle object,
                                        Row& row) noexcept {
    Box<double> box;
    auto read = hook.read(allocator_, registry, access, object, box);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (!read.Value()) {
        return Result<void>::Success();
    }

    const Vec3d extent = (box.max - box.min) * 0.5;
    row.bounds.origin = (box.min + box.max) * 0.5;
    row.bounds.boxExtent = extent;
    row.bounds.sphereRadius =
        math::Sqrt(extent.x * extent.x + extent.y * extent.y + extent.z * extent.z);
    row.hasBounds = true;
    return Result<void>::Success();
}

} // namespace rocks
