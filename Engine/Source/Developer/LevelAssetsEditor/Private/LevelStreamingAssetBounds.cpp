#include "LevelStreamingAssetBounds.h"

#include <AssetRuntime/AssetBoundsExtension.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks::level_detail {
namespace level_streaming_bounds {

constexpr LogCategory LogLevelStreamingBounds{"LevelAssets"};
// 이만큼 읽을 때마다 연 패키지를 닫는다. 큰 레벨의 메시 원본을 한꺼번에 들고 있지 않으면서, 메시가
// 함께 쓰는 의존 에셋을 메시마다 다시 열지 않는다.
constexpr usize AssetsReadPerClose = 16;

bool AssetBefore(const AssetId& left, const AssetId& right) noexcept {
    return left.value.high != right.value.high ? left.value.high < right.value.high
                                               : left.value.low < right.value.low;
}

} // namespace level_streaming_bounds

bool LevelStreamingAssetBounds::Find(const AssetId& asset, ComponentBounds& local) noexcept {
    if (gathering_) {
        Row row;
        row.asset = asset;
        failed_ = failed_ || !rows_.TryPushBack(row);
        return false;
    }

    usize low = 0;
    usize high = rows_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (level_streaming_bounds::AssetBefore(rows_[middle].asset, asset)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low == rows_.Size() || rows_[low].asset != asset || !rows_[low].found) {
        return false;
    }

    local = rows_[low].bounds;
    return true;
}

Result<void> LevelStreamingAssetBounds::GatherResult() const noexcept {
    return failed_ ? Result<void>::Failure(ErrorCode::OutOfMemory) : Result<void>::Success();
}

Result<void> LevelStreamingAssetBounds::Read(EditorPackageSet& packages,
                                             const AssetTypeHookTable* hooks,
                                             AssetId level) noexcept {
    gathering_ = false;
    if (rows_.IsEmpty()) {
        return Result<void>::Success();
    }

    algo::Sort(rows_.View(), [](const Row& left, const Row& right) noexcept {
        return level_streaming_bounds::AssetBefore(left.asset, right.asset);
    });
    usize kept = 1;
    for (usize index = 1; index < rows_.Size(); ++index) {
        if (rows_[index].asset != rows_[kept - 1].asset) {
            rows_[kept++] = rows_[index];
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
        const usize end =
            math::Min(start + level_streaming_bounds::AssetsReadPerClose, rows_.Size());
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

    ReportMissing(level);
    return Result<void>::Success();
}

void LevelStreamingAssetBounds::ReportMissing(AssetId level) const noexcept {
    usize missing = 0;
    const Row* first = nullptr;
    for (const Row& row : rows_) {
        if (!row.found) {
            first = first != nullptr ? first : &row;
            ++missing;
        }
    }

    if (first != nullptr) {
        Log::Warning(level_streaming_bounds::LogLevelStreamingBounds,
                     "Level {Level} uses {Count} mesh assets whose size could not be read (first: "
                     "{Asset}, {Error}); their components do not widen the streaming bounds",
                     level.value, static_cast<uint64>(missing), first->asset.value,
                     ErrorCodeName(first->error));
    }
}

Result<void> LevelStreamingAssetBounds::ReadRow(EditorPackageSet& packages,
                                                const AssetTypeHookTable* hooks,
                                                Row& row) noexcept {
    auto read = ReadBounds(packages, hooks, row);
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(read.Error());
    }

    row.found = read && read.Value();
    row.error = read ? ErrorCode::NotFound : read.Error();
    return Result<void>::Success();
}

Result<bool> LevelStreamingAssetBounds::ReadBounds(EditorPackageSet& packages,
                                                   const AssetTypeHookTable* hooks,
                                                   Row& row) noexcept {
    auto opened = packages.Open(row.asset);
    if (!opened) {
        return Result<bool>::Failure(opened.Error());
    }

    const ObjectAccessContext access = packages.Access();
    ObjectAccessScope scope(access);
    auto object = packages.Registry().FindChild(access, opened.Value(), StringView());
    if (!object) {
        return Result<bool>::Failure(object.Error());
    }

    auto type = packages.Registry().AcquireType(access, object.Value());
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    const auto* hook = hooks != nullptr ? static_cast<const AssetBoundsHook*>(hooks->FindExtension(
                                              type.Value().Id(), AssetBoundsExtension))
                                        : nullptr;
    if (hook == nullptr) {
        return Result<bool>::Failure(ErrorCode::Unsupported);
    }

    Box<double> box;
    auto read = hook->read(allocator_, packages.Registry(), access, object.Value(), box);
    if (!read || !read.Value()) {
        return read;
    }

    const Vec3d extent = (box.max - box.min) * 0.5;
    row.bounds.origin = (box.min + box.max) * 0.5;
    row.bounds.boxExtent = extent;
    row.bounds.sphereRadius =
        math::Sqrt(extent.x * extent.x + extent.y * extent.y + extent.z * extent.z);
    return read;
}

} // namespace rocks::level_detail
