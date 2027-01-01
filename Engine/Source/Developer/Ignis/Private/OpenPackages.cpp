#include "OpenPackages.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Guid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>

// 잠깐 여는 읽기의 되돌릴 목록이다.
namespace rocks::detail {

namespace OpenPackages_cpp {

namespace {

constexpr LogCategory LogIgnisPackages{"Ignis"};

} // namespace

} // namespace OpenPackages_cpp

Result<void> ListOpenPackages(const EditorPackageSet& packages, Array<AssetId>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(packages.Count()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < packages.Count(); ++index) {
        (void)out.TryPushBack(packages.At(index).id);
    }

    algo::Sort(out.View(), [](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    });
    return Result<void>::Success();
}

Result<ObjectHandle> OpenPackageBriefly(EditorPackageSet& packages, AssetId asset,
                                        Array<AssetId>& before, bool& wasOpen) noexcept {
    const EditorPackageInfo* info = packages.Find(asset);
    wasOpen = info != nullptr;
    if (wasOpen) {
        return Result<ObjectHandle>::Success(info->package);
    }

    auto listed = ListOpenPackages(packages, before);
    return listed ? packages.Open(asset) : Result<ObjectHandle>::Failure(listed.Error());
}

void CloseBriefPackages(EditorPackageSet& packages, Span<const AssetId> before) noexcept {
    if (auto closed = packages.CloseTemporary(before); !closed) {
        Log::Warning(OpenPackages_cpp::LogIgnisPackages,
                     "A package opened to check the baked lighting could not be closed: {Error}; "
                     "it stays open",
                     ErrorCodeName(closed.Error()));
    }
}

} // namespace rocks::detail
