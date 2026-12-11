#pragma once

#include <Meta/Annotations.h>
#include <World/Component.h>

namespace foundationtemplate {

// A game component: Actors in a level carry it, so the Rocks Strata Inspector shows its Edit fields
// when the Actor is selected (Docs/Design/RocksStrata section 30.4 9, ST7e2). Replace it with the
// components of your game.
ROCKS_CLASS()
class GameHealthComponent final : public rocks::Component {
    ROCKS_GENERATED_BODY()

public:
    explicit GameHealthComponent(rocks::Allocator& allocator) noexcept : Component(allocator) {
    }

    ROCKS_PROPERTY(ReadOnly, Edit, Category = "Game", DisplayName = "Health")
    rocks::int32 health = 100;
};

} // namespace foundationtemplate
