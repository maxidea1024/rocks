#pragma once

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AssetKindRegistry;

} // namespace rocks::editor

namespace rocks::plant {

// 식물 그래프와 그 안의 노드다. node가 0이면 그래프만이다.
struct PlantGraphPlace {
    AssetId asset{};
    Guid graph{};
    Guid node{};
};

// 다른 식물 그래프의 창을 열고 노드로 간다(Docs/Design/Foliage 21.10절). 등록이 하나를 갖고 창이
// 빌려 쓴다.
//
// 사용 예:
//   if (navigator.CanOpen(place.asset)) { navigator.Open(place); }
//
// UI 스레드 전용이다.
class PlantGraphNavigator final {
public:
    // 열린 창에서 노드를 보인다. 그 그래프의 창이 없으면 거짓이다.
    using Reveal = Delegate<bool(const PlantGraphPlace& place)>;

    // kinds는 Stop까지 산다.
    void Start(editor::AssetKindRegistry& kinds, Reveal&& reveal) noexcept;
    void Stop() noexcept;

    bool CanOpen(AssetId asset) const noexcept;
    // 열지 못한 까닭은 여는 쪽이 사용자에게 알린다.
    void Open(const PlantGraphPlace& place) const noexcept;

private:
    editor::AssetKindRegistry* kinds_ = nullptr;
    Reveal reveal_;
};

} // namespace rocks::plant
