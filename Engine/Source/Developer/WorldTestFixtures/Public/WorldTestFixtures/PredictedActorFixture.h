#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <WorldTestFixtures/PlacedActorFixture.h>

namespace rocks::world_fixture {

// 조종하는 쪽이 예측하는 필드를 둔 Actor다(Docs/Design/GameNetworking 9.22절). 시험이 이것에서
// 파생해 스텝을 넣는다. place는 무엇의 자리인지 정하지 않는다.
ROCKS_CLASS()
class PredictedActor : public PlacedActor {
    ROCKS_GENERATED_BODY()

public:
    explicit PredictedActor(Allocator& allocator) noexcept : PlacedActor(allocator) {
    }

    // 0.01 cm로 줄여 보낸다.
    ROCKS_PROPERTY(Replicated, Predicted, NetPrecision = 0.01) Vec3d place;
    ROCKS_PROPERTY(Replicated, Predicted, Notify, OnReplicated = "OnCharge") int32 charge = 0;

    ROCKS_NATIVE() int32 chargeCalls = 0;

private:
    void OnCharge() noexcept {
        ++chargeCalls;
    }
};

// 예측하는 상태가 한 패킷보다 큰 Actor다.
ROCKS_CLASS()
class LargePredictedActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit LargePredictedActor(Allocator& allocator) noexcept
        : Actor(allocator), bytes(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    ROCKS_PROPERTY(Replicated, Predicted, NetMaxCount = 1000) Array<uint8> bytes;
};

// 예측하는 상태를 자기 형식의 byte로 담는 Actor다.
ROCKS_CLASS()
class BytePredictedActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit BytePredictedActor(Allocator& allocator) noexcept
        : Actor(allocator), bytes(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    ROCKS_PROPERTY(Replicated, Predicted, NetMaxCount = 8) Array<uint8> bytes;
};

} // namespace rocks::world_fixture
