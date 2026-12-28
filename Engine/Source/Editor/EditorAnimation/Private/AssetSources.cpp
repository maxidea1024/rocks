#include "AssetSources.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/NumericLimits.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace asset_sources {

// 풀리지 않는 객체의 표지다. 진짜 표지는 1씩 오르므로 이 값에 닿지 않는다.
constexpr uint64 GoneStamp = NumericLimits<uint64>::Max();

uint64 StampValue(const Result<uint64>& stamp) noexcept {
    return stamp ? stamp.Value() : GoneStamp;
}

} // namespace asset_sources

Result<void> AssetSources::Add(EditorPackageSet& packages, ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return Result<void>::Success();
    }

    const auto stamp = packages.Registry().MutationStamp(packages.Access(), object);
    return sources_.TryPushBack({object, asset_sources::StampValue(stamp)});
}

bool AssetSources::HaveChanged(EditorPackageSet& packages) const noexcept {
    for (const Source& source : sources_) {
        const auto stamp = packages.Registry().MutationStamp(packages.Access(), source.object);
        if (!stamp && stamp.Error() == ErrorCode::Busy) {
            return false;
        }

        if (asset_sources::StampValue(stamp) != source.stamp) {
            return true;
        }
    }

    // 하나도 적지 못했으면(할당 실패) 다시 읽는다.
    return sources_.IsEmpty();
}

} // namespace rocks::editor
