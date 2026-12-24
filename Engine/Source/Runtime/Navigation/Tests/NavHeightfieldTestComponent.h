#pragma once

// heightfield 원소 하나를 내는 World 시험 컴포넌트와 그 주인 Actor다(Docs/Design/Navigation
// 10.6절). 넣는 .cpp가 World 타입의 생성 헤더를 먼저 넣는다.
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <World/Actor.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks::test::nav_heightfield {

class NavFieldActor final : public Actor {
    ROCKS_NATIVE_TYPE(NavFieldActor, Actor, 0x6e61766669656c64ull, 0x5d1c0a7e93f24b68ull)

public:
    explicit NavFieldActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// heightfield 원소 하나를 내는 컴포넌트다.
class NavFieldComponent final : public PrimitiveComponent {
    ROCKS_NATIVE_TYPE(NavFieldComponent, PrimitiveComponent, 0x6e61766669656c65ull,
                      0xa84f17d2c6035be9ull)

public:
    explicit NavFieldComponent(Allocator& allocator) noexcept : PrimitiveComponent(allocator) {
        SetCanEverAffectNavigation(true);
    }

    // 샘플을 바꾸고 알린다. 앞 샘플은 고치지 않는다.
    void SetSamples(SharedPtr<HeightfieldData>&& samples) noexcept {
        samples_ = Move(samples);
        NotifyNavigationDataChanged();
    }

    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override {
        return samples_ ? geometry.Add(BodyShapeElement::Heightfield(samples_))
                        : Result<void>::Success();
    }

private:
    ROCKS_NATIVE() SharedPtr<HeightfieldData> samples_;
};

} // namespace rocks::test::nav_heightfield
