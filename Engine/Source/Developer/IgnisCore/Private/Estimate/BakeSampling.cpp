#include <IgnisCore/Estimate/BakeSampling.h>

#include <DeterministicMath/DeterministicMath.h>

namespace rocks::ignis {

Vec3d SampleBakeCone(double u, double v, double sinSquared) noexcept {
    const double cosine = 1.0 - BakeOneMinusCos(sinSquared) * v;
    const double sine = math::Sqrt(math::Max(1.0 - cosine * cosine, 0.0));
    return Vec3d(sine * deterministic::CosPi(2.0 * u), sine * deterministic::SinPi(2.0 * u),
                 cosine);
}

BakeDirectionSample SampleBakeCosineHemisphere(float u, float v, const Vec3& normal) noexcept {
    const double x = 2.0 * u - 1.0;
    const double y = 2.0 * v - 1.0;
    double radius = 0.0;
    // 각도 / π다.
    double turn = 0.0;
    if (math::Abs(x) > math::Abs(y)) {
        radius = x;
        turn = 0.25 * (y / x);
    } else if (y != 0.0) {
        radius = y;
        turn = 0.5 - 0.25 * (x / y);
    }

    const double cosine = math::Sqrt(math::Max(1.0 - radius * radius, 0.0));
    const Vec3d local(radius * deterministic::CosPi(turn), radius * deterministic::SinPi(turn),
                      cosine);
    const Vec3d world = BakeTangentToWorld(local, Vec3d(normal));
    BakeDirectionSample out;
    out.direction = Vec3(world.NormalizedOr(Vec3d(normal)));
    out.pdf = static_cast<float>(cosine / BakePi);
    return out;
}

BakeDirectionSample SampleBakeUniformHemisphere(float u, float v, bool isUp) noexcept {
    const double z = isUp ? v : v - 1.0;
    const double sine = math::Sqrt(math::Max(1.0 - z * z, 0.0));
    BakeDirectionSample out;
    out.direction =
        Vec3(Vec3d(sine * deterministic::CosPi(2.0 * u), sine * deterministic::SinPi(2.0 * u), z));
    out.pdf = static_cast<float>(0.5 / BakePi);
    return out;
}

} // namespace rocks::ignis
