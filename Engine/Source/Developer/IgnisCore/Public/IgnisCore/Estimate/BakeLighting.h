#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <IgnisCore/Estimate/BakeLightEmitter.h>
#include <IgnisCore/Estimate/BakeSkyEmitter.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks::ignis {

// 장면의 광원과 하늘을 번호 하나로 다룬다(Docs/Design/Ignis 7.4.1·14.10.7절). 번호 0부터가
// BakeScene::lights이고, 하늘이 있으면 마지막 번호다. 하늘이 없으면 환경색을 쓴다.
//
// 첫 정점(BakeLightUse::Direct)에는 Static 광원과 하늘만 있다. Stationary 광원의 직접광은
// 라이트맵에 들어가지 않기 때문이다(7.1절). 두 번째 정점부터는 모두 있다.
//
// 수명: BakeLightEmitter와 같다(scene이 더 오래 살아야 한다).
// 스레드: 만든 뒤에는 바뀌지 않아 여러 스레드가 함께 읽는다.
class BakeLighting {
public:
    // 광원 고르기의 결과다.
    struct Pick {
        uint32 emitter = 0;
        // 고른 확률이다. 0이면 고를 광원이 없다.
        double probability = 0.0;
    };

    // scene은 ValidateBakeScene을 통과한 장면이다. 실패: OutOfMemory.
    ROCKS_IGNISCORE_API static Result<BakeLighting> TryMake(const BakeScene& scene,
                                                            Allocator& allocator) noexcept;

    uint32 EmitterCount() const noexcept {
        return static_cast<uint32>(lights_.Size()) + (sky_.HasValue() ? 1u : 0u);
    }

    // 하늘을 뺀 광원 수다. 번호는 BakeScene::lights와 같다.
    uint32 LightCount() const noexcept {
        return static_cast<uint32>(lights_.Size());
    }

    bool IsSky(uint32 emitter) const noexcept {
        return emitter == lights_.Size();
    }

    // 하늘이 Stationary인지다. 하늘이 없으면 거짓이다.
    bool HasStationarySky() const noexcept {
        return scene_->sky.HasValue() &&
               scene_->sky.Value().mobility == BakeLightMobility::Stationary;
    }

    // 이 정점에서 빛을 내는 광원인지다.
    ROCKS_IGNISCORE_API bool IsUsed(uint32 emitter, BakeLightUse use) const noexcept;

    ROCKS_IGNISCORE_API bool CastsShadow(uint32 emitter) const noexcept;

    // 모든 광원의 고르기 가중 합이다. 정점마다 한 번 구해 Choose와 확률 계산에 쓴다.
    ROCKS_IGNISCORE_API double TotalWeight(const Vec3& point, BakeLightUse use) const noexcept;

    // u([0, 1))로 광원 하나를 고른다. totalWeight는 같은 점의 TotalWeight 값이다.
    ROCKS_IGNISCORE_API Pick Choose(const Vec3& point, float u, double totalWeight,
                                    BakeLightUse use) const noexcept;

    // Choose가 이 광원을 고를 확률이다.
    ROCKS_IGNISCORE_API double Probability(uint32 emitter, const Vec3& point, double totalWeight,
                                           BakeLightUse use) const noexcept;

    ROCKS_IGNISCORE_API BakeLightSample Sample(uint32 emitter, const Vec3& point, float u, float v,
                                               BakeLightUse use) const noexcept;

    ROCKS_IGNISCORE_API BakeLightHit Evaluate(uint32 emitter, const Vec3& point,
                                              const Vec3& direction,
                                              BakeLightUse use) const noexcept;

    // 하늘 광원이 없을 때 밖으로 나간 광선의 휘도다. 하늘이 있으면 0이다.
    ROCKS_IGNISCORE_API Vec3 Environment(const Vec3& direction) const noexcept;

private:
    explicit BakeLighting(const BakeScene& scene, Allocator& allocator) noexcept
        : scene_(&scene), lights_(allocator) {
    }

    float Weight(uint32 emitter, const Vec3& point, BakeLightUse use) const noexcept;

    const BakeScene* scene_;
    Array<BakeLightEmitter> lights_;
    Optional<BakeSkyEmitter> sky_;
};

} // namespace rocks::ignis
