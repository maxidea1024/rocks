#pragma once

#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <World/Volume.h>

namespace rocks::world_fixture {

// 배치 목록 fixture다(Docs/Design/RocksStrata 36.3절 14·36.4절
// PlacementCatalog 시험): 추상 기반과 그 보통 파생(아이콘이 없어 Actor 아이콘), 고르기 숨김·배치
// 불가·Deprecated Actor(All에서 빠진다), 보통 볼륨(Volumes에 든다 — Volume 아이콘).
ROCKS_CLASS(Abstract)
class PlacementFixtureBaseActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;
};

ROCKS_CLASS(DisplayName = "Placement Plain", Help = "A plain actor to place.")
class PlacementFixturePlainActor final : public PlacementFixtureBaseActor {
    ROCKS_GENERATED_BODY()

public:
    using PlacementFixtureBaseActor::PlacementFixtureBaseActor;
};

ROCKS_CLASS(HiddenInPicker)
class PlacementFixtureHiddenActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;
};

ROCKS_CLASS(NotPlaceable)
class PlacementFixtureFixedActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;
};

ROCKS_CLASS(Deprecated)
class PlacementFixtureOldActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;
};

ROCKS_CLASS(DisplayName = "Placement Zone")
class PlacementFixtureZoneVolume final : public Volume {
    ROCKS_GENERATED_BODY()

public:
    using Volume::Volume;
};

} // namespace rocks::world_fixture
