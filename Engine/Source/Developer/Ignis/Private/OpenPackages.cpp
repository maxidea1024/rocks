#include "OpenPackages.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Guid.h>
#include <Core/Algorithms.h>

// 잠깐 여는 읽기의 되돌릴 목록이다.
namespace rocks::detail {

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

} // namespace rocks::detail
