#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Object/AssetId.h>

namespace rocks::plant {

// 패키지에서 무언가를 읽었을 때의 상태다. 지금 상태와 같으면 다시 읽지 않는다.
//
// 편집 세대만으로는 모자란다. 닫았다 열면 0부터 다시 세므로, 그사이에 바뀐 내용이 같은 세대로
// 보인다. 다시 연 패키지는 객체가 다르다.
struct PlantPackageState {
    AssetId asset{};
    ObjectHandle package{};
    uint64 generation = 0;
    PackageFingerprint fingerprint{};

    // info는 열린 패키지다.
    static PlantPackageState Of(const EditorPackageInfo& info) noexcept {
        return {.asset = info.id,
                .package = info.package,
                .generation = info.generation,
                .fingerprint = info.fingerprint};
    }

    // 그 패키지가 지금도 이 상태로 열려 있는지다.
    bool IsCurrent(const EditorPackageSet& packages) const noexcept {
        const EditorPackageInfo* const info = packages.Find(asset);
        return info != nullptr && Of(*info) == *this;
    }

    bool operator==(const PlantPackageState& other) const noexcept = default;
};

} // namespace rocks::plant
