#include <AssetRuntime/DerivedAssetRecipes.h>
#include <AssetRuntime/DerivedAssetUse.h>

// 저장하지 않은 레시피의 사용 표시다(Docs/Design/AssetSystem 23.7절).
namespace rocks {

DerivedAssetUse::~DerivedAssetUse() {
    Reset();
}

DerivedAssetUse::DerivedAssetUse(DerivedAssetUse&& other) noexcept
    : owner_(other.owner_), id_(other.id_) {
    other.owner_ = nullptr;
    other.id_ = AssetId{};
}

DerivedAssetUse& DerivedAssetUse::operator=(DerivedAssetUse&& other) noexcept {
    if (this != &other) {
        Reset();
        owner_ = other.owner_;
        id_ = other.id_;
        other.owner_ = nullptr;
        other.id_ = AssetId{};
    }

    return *this;
}

void DerivedAssetUse::Reset() noexcept {
    if (owner_ == nullptr) {
        return;
    }

    DerivedAssetRecipes& owner = *owner_;
    const AssetId id = id_;
    owner_ = nullptr;
    id_ = AssetId{};
    owner.Release(id);
}

} // namespace rocks
