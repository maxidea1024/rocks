#pragma once

#include <Object/AssetId.h>

namespace rocks {

class DerivedAssetRecipes;

// 저장하지 않은 레시피 하나를 쓰고 있다는 표시다(Docs/Design/AssetSystem 23.7절).
// DerivedAssetRecipes::Acquire가 주고, 없어지거나 Reset하면 사용을 놓는다. 이동만 된다. 같은
// 스레드에서, 준 쪽(에디터 소스)이 파괴되기 전에 놓는다. 에셋 요청과 놓는 순서는 상관없다.
class ROCKS_ASSETRUNTIME_API DerivedAssetUse final {
public:
    DerivedAssetUse() noexcept = default;
    ~DerivedAssetUse();
    DerivedAssetUse(DerivedAssetUse&& other) noexcept;
    DerivedAssetUse& operator=(DerivedAssetUse&& other) noexcept;
    DerivedAssetUse(const DerivedAssetUse&) = delete;
    DerivedAssetUse& operator=(const DerivedAssetUse&) = delete;

    // 파생 에셋의 id다(DerivedAssetId와 같은 값). 빈 값이면 null이다.
    AssetId Id() const noexcept {
        return id_;
    }

    bool IsValid() const noexcept {
        return owner_ != nullptr;
    }

    // 사용을 놓고 빈 값이 된다. 빈 값이면 아무것도 하지 않는다.
    void Reset() noexcept;

private:
    friend class DerivedAssetRecipes;

    DerivedAssetUse(DerivedAssetRecipes& owner, AssetId id) noexcept : owner_(&owner), id_(id) {
    }

    DerivedAssetRecipes* owner_ = nullptr;
    AssetId id_{};
};

} // namespace rocks
