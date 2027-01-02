#include "PolyteVoxelMeasure.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

#include "PolyteVoxelSurroundings.h"

namespace rocks::polyte_build {

namespace {

namespace polyte_voxel_measure {

constexpr double FractionScale = 1.0 / 4294967296.0;
// 칸을 지나지 않는 표본을 버리고 다시 뽑는 횟수의 상한이다(광선 수의 배수).
constexpr uint32 MaxSamplesPerRay = 8;
constexpr uint32 PickSeed = 0x9E3779B9u;

// 정육면체의 가운데에서 꼭짓점까지의 길이다(한 변이 1).
constexpr double HalfDiagonal = 0.86602540378443865;

// 저불일치 수열의 걸음이다(R4: x⁵ = x + 1의 해 g로 1/g, 1/g², 1/g³, 1/g⁴ — 32 bit 소수).
constexpr uint32 Steps[4] = {0xDB4F0B91u, 0xBBE05633u, 0xA0F2EC76u, 0x89E18285u};
// 두 차원만 쓸 때의 걸음이다(R2: x³ = x + 1).
constexpr uint32 PlaneSteps[2] = {0xC13FA9A9u, 0x91E10DA6u};

uint32 CellHash(const VoxelCell& cell, uint32 seed) noexcept {
    const uint64 xy = static_cast<uint64>(static_cast<uint32>(cell.x)) |
                      static_cast<uint64>(static_cast<uint32>(cell.y)) << 32;
    const uint64 zs = static_cast<uint64>(static_cast<uint32>(cell.z)) | static_cast<uint64>(seed)
                                                                             << 32;
    return static_cast<uint32>(MixHash(MixHash(xy) ^ zs) >> 32);
}

double Get(const Vec3d& vector, uint32 axis) noexcept {
    return axis == 0 ? vector.x : axis == 1 ? vector.y : vector.z;
}

struct Ray {
    Vec3d origin{};
    // 칸에 들어가고 나가는 거리다.
    double enter = 0.0;
    double leave = 0.0;
    Vec3d direction{};
};

// origin에서 direction으로 가는 직선이 칸을 지나는 구간이다. 지나지 않으면 거짓이다.
bool ClipToCell(const Vec3d& center, double size, Ray& ray) noexcept {
    double enter = -NumericLimits<double>::Max();
    double leave = NumericLimits<double>::Max();
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double slope = Get(ray.direction, axis);
        const double offset = Get(center, axis) - Get(ray.origin, axis);
        if (slope == 0.0) {
            if (math::Abs(offset) >= size * 0.5) {
                return false;
            }

            continue;
        }

        const double first = (offset - size * 0.5) / slope;
        const double second = (offset + size * 0.5) / slope;
        enter = math::Max(enter, math::Min(first, second));
        leave = math::Min(leave, math::Max(first, second));
    }

    ray.enter = enter;
    ray.leave = leave;
    return leave > enter;
}

class Measurer {
public:
    Measurer(const VoxelSource& source, const PolyteVoxelSettings& settings, const VoxelCell& cell,
             double size) noexcept
        : source_(source), settings_(settings), cell_(cell), size_(size),
          center_((cell.x + 0.5) * size, (cell.y + 0.5) * size, (cell.z + 0.5) * size),
          surroundings_(source, center_, Reach(settings) * size) {
    }

    VoxelMeasure Run() noexcept {
        // 어떤 광선도 맞을 것이 없다.
        if (surroundings_.IsEmpty()) {
            return {};
        }

        if (settings_.separable) {
            if (settings_.rayCount > 1) {
                TraceAxes();
            }

            // 가는 막대가 광선 사이로 빠져도 가운데를 지나는 선은 맞을 수 있다.
            if (settings_.rayCount == 1 || filledAxis_) {
                const bool crossed = TraceCross();
                if (settings_.rayCount == 1) {
                    return Finish(crossed ? 1.0 : 0.0);
                }

                if (crossed) {
                    return Finish(1.0);
                }
            }
        } else {
            TraceSphere();
        }

        return Finish(counted_ != 0 ? static_cast<double>(hits_) / counted_ : 0.0);
    }

private:
    // 칸의 가운데에서 광선이 세 축으로 닿는 거리다(칸 크기의 배수).
    static double Reach(const PolyteVoxelSettings& settings) noexcept {
        return 0.5 + (settings.separable ? 1.0 : static_cast<double>(settings.rayBackUp));
    }

    VoxelMeasure Finish(double coverage) noexcept {
        if (hits_ == 0) {
            return {};
        }

        VoxelMeasure result = measure_;
        result.coverage = coverage;
        result.shape = {};
        result.shape.AddScaled(measure_.shape, 1.0 / math::Max(counted_, 1u));
        return result;
    }

    // 구의 고른 방향으로, 그 방향에 수직인 원판의 고른 자리에서 쏜다.
    void TraceSphere() noexcept {
        uint32 state[4] = {};
        for (uint32 axis = 0; axis < 4; ++axis) {
            state[axis] = CellHash(cell_, axis);
        }

        uint32 fired = 0;
        for (uint32 sample = 0;
             fired < settings_.rayCount && sample < settings_.rayCount * MaxSamplesPerRay;
             ++sample) {
            double values[4] = {};
            for (uint32 axis = 0; axis < 4; ++axis) {
                state[axis] += Steps[axis];
                values[axis] = state[axis] * FractionScale;
            }

            Ray ray;
            const double height = 1.0 - 2.0 * values[0];
            const double side = math::Sqrt(math::Max(1.0 - height * height, 0.0));
            const deterministic::SinCos turn = deterministic::SinCosPi(2.0 * values[1]);
            const deterministic::SinCos around = deterministic::SinCosPi(2.0 * values[3]);
            ray.direction = Vec3d(side * turn.cosine, side * turn.sine, height);
            // 방향에서 바로 만든 직교 축이다(Duff 외 2017).
            const Vec3d& d = ray.direction;
            const double sign = d.z < 0.0 ? -1.0 : 1.0;
            const double a = -1.0 / (sign + d.z);
            const double b = d.x * d.y * a;
            const Vec3d right(1.0 + sign * d.x * d.x * a, sign * b, -sign * d.x);
            const Vec3d up(b, sign + d.y * d.y * a, -d.y);
            const double radius = math::Sqrt(values[2]) * HalfDiagonal * size_;
            ray.origin = center_ + right * (radius * around.cosine) + up * (radius * around.sine);
            if (!ClipToCell(center_, size_, ray)) {
                continue;
            }

            ++fired;
            Trace(ray, static_cast<double>(settings_.rayBackUp) * size_, 0.0);
        }
    }

    // 세 축마다 단면에 고르게 쏜다. 칸의 앞뒤로 한 칸씩 늘려, 바깥 면에 가려진 것을 세지 않는다.
    void TraceAxes() noexcept {
        const uint32 perAxis = (settings_.rayCount + 2) / 3;
        for (uint32 axis = 0; axis < 3; ++axis) {
            const uint32 countedBefore = counted_;
            const uint32 hitsBefore = hits_;
            uint32 u = CellHash(cell_, axis * 2);
            uint32 v = CellHash(cell_, axis * 2 + 1);
            for (uint32 index = 0; index < perAxis; ++index) {
                u += PlaneSteps[0];
                v += PlaneSteps[1];
                Trace(AxisRay(axis, u * FractionScale - 0.5, v * FractionScale - 0.5), size_,
                      size_);
            }

            const uint32 counted = counted_ - countedBefore;
            filledAxis_ = filledAxis_ || (counted != 0 && hits_ - hitsBefore == counted);
        }
    }

    // 칸의 가운데를 지나는 세 선 가운데 하나라도 맞는지다.
    bool TraceCross() noexcept {
        bool crossed = false;
        for (uint32 axis = 0; axis < 3; ++axis) {
            crossed = Trace(AxisRay(axis, 0.0, 0.0), 0.0, 0.0) || crossed;
        }

        return crossed;
    }

    Ray AxisRay(uint32 axis, double u, double v) const noexcept {
        double place[3] = {};
        place[axis] = -0.5;
        place[(axis + 1) % 3] = u;
        place[(axis + 2) % 3] = v;
        Ray ray;
        ray.direction = axis == 0 ? Vec3d::UnitX() : axis == 1 ? Vec3d::UnitY() : Vec3d::UnitZ();
        ray.origin = center_ + Vec3d(place[0], place[1], place[2]) * size_;
        ray.leave = size_;
        return ray;
    }

    // 칸보다 before만큼 앞에서 after만큼 뒤까지 쏜다. 칸 안에서 맞았으면 참이다.
    bool Trace(const Ray& ray, double before, double after) noexcept {
        const double start = ray.enter - before;
        const double length = ray.leave + after - start;
        const Vec3d origin = ray.origin + ray.direction * start;
        const VoxelSourceHit hit = surroundings_.Trace(origin, ray.direction * length);
        const bool found = hit.found;
        const double distance = start + hit.distance * length;
        if (found && before > 0.0 && distance < ray.enter) {
            return false;
        }

        ++counted_;
        if (!found || distance > ray.leave) {
            return false;
        }

        ++hits_;
        const SurfacePoint point = source_.PointAt(hit, ray.origin + ray.direction * distance);
        measure_.shape.AddNormal(source_.NormalAt(point));
        // 앞의 것을 1 / hits의 확률로 바꾸면 맞은 것마다 뽑힐 확률이 같다.
        if (hits_ == 1 || VoxelRandom(cell_, PickSeed + hits_) * hits_ < 1.0) {
            measure_.point = point;
        }

        return true;
    }

    const VoxelSource& source_;
    const PolyteVoxelSettings& settings_;
    VoxelCell cell_;
    double size_ = 0.0;
    Vec3d center_{};
    VoxelSurroundings surroundings_;
    VoxelMeasure measure_;
    uint32 counted_ = 0;
    uint32 hits_ = 0;
    // 한 축의 센 광선이 모두 맞았다.
    bool filledAxis_ = false;
};

} // namespace polyte_voxel_measure

} // namespace

VoxelMeasure MeasureVoxel(const VoxelSource& source, const PolyteVoxelSettings& settings,
                          const VoxelCell& cell, double size) noexcept {
    return polyte_voxel_measure::Measurer(source, settings, cell, size).Run();
}

double VoxelRandom(const VoxelCell& cell, uint32 seed) noexcept {
    return polyte_voxel_measure::CellHash(cell, seed) * polyte_voxel_measure::FractionScale;
}

} // namespace rocks::polyte_build
