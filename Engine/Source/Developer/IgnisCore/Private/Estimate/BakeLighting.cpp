#include <IgnisCore/Estimate/BakeLighting.h>

namespace rocks::ignis {

Result<BakeLighting> BakeLighting::TryMake(const BakeScene& scene, Allocator& allocator) noexcept {
    BakeLighting out(scene, allocator);
    if (!out.lights_.TryReserve(scene.lights.Size())) {
        return Result<BakeLighting>::Failure(ErrorCode::OutOfMemory);
    }

    for (const BakeLight& light : scene.lights) {
        if (!out.lights_.TryPushBack(MakeBakeLightEmitter(light))) {
            return Result<BakeLighting>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (scene.sky.HasValue()) {
        auto sky = BakeSkyEmitter::TryMake(scene.sky.Value(), scene.portals.View(), allocator);
        if (!sky) {
            return Result<BakeLighting>::Failure(sky.Error());
        }

        out.sky_.Emplace(static_cast<BakeSkyEmitter&&>(sky.Value()));
    }

    return Result<BakeLighting>::Success(static_cast<BakeLighting&&>(out));
}

bool BakeLighting::IsUsed(uint32 emitter, BakeLightUse use) const noexcept {
    return use == BakeLightUse::Indirect || IsSky(emitter) ||
           scene_->lights[emitter].mobility == BakeLightMobility::Static;
}

bool BakeLighting::CastsShadow(uint32 emitter) const noexcept {
    return IsSky(emitter) ? scene_->sky.Value().castShadow : scene_->lights[emitter].castShadow;
}

float BakeLighting::Weight(uint32 emitter, const Vec3& point, BakeLightUse use) const noexcept {
    if (!IsUsed(emitter, use)) {
        return 0.0f;
    }

    return IsSky(emitter) ? sky_.Value().Estimate(point, use)
                          : EstimateBakeLight(lights_[emitter], point, use);
}

double BakeLighting::TotalWeight(const Vec3& point, BakeLightUse use) const noexcept {
    double total = 0.0;
    for (uint32 emitter = 0; emitter < EmitterCount(); ++emitter) {
        total += Weight(emitter, point, use);
    }

    return total;
}

BakeLighting::Pick BakeLighting::Choose(const Vec3& point, float u, double totalWeight,
                                        BakeLightUse use) const noexcept {
    Pick out;
    if (!(totalWeight > 0.0)) {
        return out;
    }

    const double target = u * totalWeight;
    double sum = 0.0;
    for (uint32 emitter = 0; emitter < EmitterCount(); ++emitter) {
        const float weight = Weight(emitter, point, use);
        if (weight <= 0.0f) {
            continue;
        }

        // 반올림으로 끝까지 넘지 못하면 가중이 있는 마지막 광원이다.
        out.emitter = emitter;
        out.probability = weight / totalWeight;
        sum += weight;
        if (target < sum) {
            break;
        }
    }

    return out;
}

double BakeLighting::Probability(uint32 emitter, const Vec3& point, double totalWeight,
                                 BakeLightUse use) const noexcept {
    return totalWeight > 0.0 ? Weight(emitter, point, use) / totalWeight : 0.0;
}

BakeLightSample BakeLighting::Sample(uint32 emitter, const Vec3& point, float u, float v,
                                     BakeLightUse use) const noexcept {
    return IsSky(emitter) ? sky_.Value().Sample(point, u, v, use)
                          : SampleBakeLight(lights_[emitter], point, u, v, use);
}

BakeLightHit BakeLighting::Evaluate(uint32 emitter, const Vec3& point, const Vec3& direction,
                                    BakeLightUse use) const noexcept {
    return IsSky(emitter) ? sky_.Value().Evaluate(point, direction, use)
                          : EvaluateBakeLight(lights_[emitter], point, direction, use);
}

Vec3 BakeLighting::Environment(const Vec3& direction) const noexcept {
    return sky_.HasValue() ? Vec3(0.0f, 0.0f, 0.0f)
                           : BakeEnvironmentRadiance(scene_->settings, direction);
}

} // namespace rocks::ignis
