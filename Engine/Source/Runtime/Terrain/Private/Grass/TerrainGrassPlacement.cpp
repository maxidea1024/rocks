// grass 인스턴스의 배치 계산(Docs/Design/Terrain 6.8.3절).
#include <Core/Algorithms.h>
#include <Core/Hash/Crc32.h>
#include <Core/Math/Halton.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/RandomStream.h>
#include <Core/Move.h>
#include <Terrain/Grass/TerrainGrassPlacement.h>
#include <Terrain/Grass/TerrainGrassVariety.h>
#include <Terrain/TerrainHeightCodec.h>

namespace rocks {

namespace {

// 밀도의 기준 넓이(10 m × 10 m)다. 단위는 cm²다.
constexpr double GrassDensityArea = 1.0e6;
// 이웃 칸의 자리가 한 점에 겹치지 않게 하는 상한이다(UE와 같다).
constexpr double MaxGrassJitter = 0.99;
constexpr uint32 GrassHaltonBaseX = 2;
constexpr uint32 GrassHaltonBaseY = 3;
// 공간 순서를 정하는 격자의 축마다 bit 수다.
constexpr uint32 GrassOrderBits = 16;
constexpr float MaxGrassWeight = 255.0f;

// 자리 하나를 지형에서 읽은 값이다.
struct GrassGroundPoint {
    // 컴포넌트 공간의 위치(cm)다.
    Vec3d position;
    // 지형 삼각형의 법선이다. 늘 위를 본다.
    Vec3d normal;
    float weight = 0.0f;
    bool hole = false;
};

struct GrassCandidate {
    GrassGroundPoint ground;
    // 배율에 쓰는 축마다의 난수와 회전 난수다([0, 1)).
    float scale[3] = {};
    float turn = 0.0f;
    bool keep = false;
};

// component의 grass map에서 이름 하나를 읽는다. 좌표는 quad 단위다.
class GrassGround {
public:
    GrassGround(const TerrainGrassMap& map, Span<const uint8> weights, const Vec3d& scale) noexcept
        : map_(map), heights_(map.Heights()), weights_(weights), scale_(scale),
          quads_(map.ComponentSizeQuads()) {
    }

    GrassGroundPoint Sample(double x, double y) const noexcept {
        const int32 quadX = math::Clamp(static_cast<int32>(math::Floor(x)), 0, quads_ - 1);
        const int32 quadY = math::Clamp(static_cast<int32>(math::Floor(y)), 0, quads_ - 1);
        const double fractionX = math::Clamp(x - static_cast<double>(quadX), 0.0, 1.0);
        const double fractionY = math::Clamp(y - static_cast<double>(quadY), 0.0, 1.0);
        const usize side = static_cast<usize>(quads_) + 1;
        const usize corner = static_cast<usize>(quadY) * side + static_cast<usize>(quadX);

        const double height11 = Height(corner);
        const double height21 = Height(corner + 1);
        const double height12 = Height(corner + side);
        const double height22 = Height(corner + side + 1);

        // 칸의 대각선은 (0, 0)–(1, 1)이다. 삼각형 안에서 높이는 두 방향의 기울기로 정해진다(충돌,
        // 렌더와 같은 면이다).
        const bool lowerTriangle = fractionX >= fractionY;
        const double slopeX = lowerTriangle ? height21 - height11 : height22 - height12;
        const double slopeY = lowerTriangle ? height22 - height21 : height12 - height11;

        GrassGroundPoint point;
        point.position = Vec3d(x * scale_.x, y * scale_.y,
                               (height11 + slopeX * fractionX + slopeY * fractionY) * scale_.z);
        point.normal = Vec3d(-slopeX * scale_.z / scale_.x, -slopeY * scale_.z / scale_.y, 1.0)
                           .NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        const double low = math::Lerp(Weight(corner), Weight(corner + 1), fractionX);
        const double high = math::Lerp(Weight(corner + side), Weight(corner + side + 1), fractionX);
        point.weight = static_cast<float>(math::Lerp(low, high, fractionY));
        point.hole = map_.IsHole(quadX, quadY);
        return point;
    }

private:
    double Height(usize vertex) const noexcept {
        return static_cast<double>(TerrainHeightCodec::ToLocalHeight(heights_[vertex]));
    }

    double Weight(usize vertex) const noexcept {
        return static_cast<double>(static_cast<float>(weights_[vertex]) / MaxGrassWeight);
    }

    const TerrainGrassMap& map_;
    Span<const uint16> heights_;
    Span<const uint8> weights_;
    Vec3d scale_;
    int32 quads_;
};

// 아래 16 bit를 한 칸씩 벌린다(…abcd → …0a0b0c0d).
uint32 SpreadGrassOrderBits(uint32 value) noexcept {
    value &= 0x0000ffffu;
    value = (value | (value << 8)) & 0x00ff00ffu;
    value = (value | (value << 4)) & 0x0f0f0f0fu;
    value = (value | (value << 2)) & 0x33333333u;
    value = (value | (value << 1)) & 0x55555555u;
    return value;
}

uint32 QuantizeGrassOrder(double fraction) noexcept {
    constexpr double Steps = static_cast<double>(1u << GrassOrderBits);
    return static_cast<uint32>(math::Clamp(math::Floor(fraction * Steps), 0.0, Steps - 1.0));
}

float GrassScaleOf(const Interval<float>& range, float fraction) noexcept {
    return range.min + (range.max - range.min) * fraction;
}

Vec3d PickGrassScale(const TerrainGrassRules& rules, const GrassCandidate& candidate) noexcept {
    float attenuation = 1.0f;
    if (rules.weightAttenuatesMaxScale) {
        const float floor = rules.maxScaleWeightAttenuation;
        attenuation = floor < 1.0f ? math::Clamp((candidate.ground.weight - floor) / (1.0f - floor),
                                                 0.0f, 1.0f)
                                   : 0.0f;
    }

    const double x =
        static_cast<double>(GrassScaleOf(rules.scaleX, candidate.scale[0] * attenuation));
    if (rules.scaling == TerrainGrassScaling::Uniform) {
        return Vec3d(x, x, x);
    }

    const double z =
        static_cast<double>(GrassScaleOf(rules.scaleZ, candidate.scale[2] * attenuation));
    if (rules.scaling == TerrainGrassScaling::LockXY) {
        return Vec3d(x, x, z);
    }

    return Vec3d(
        x, static_cast<double>(GrassScaleOf(rules.scaleY, candidate.scale[1] * attenuation)), z);
}

// 위쪽 축을 normal에 맞추는 회전이다. UE와 같은 축을 고른다: X = (0, −1, 0) × Z라서 평평한 땅에서도
// 메시가 위쪽 축 둘레로 180도 돈다.
Quatd AlignGrass(const Vec3d& normal) noexcept {
    const Vec3d axisZ = normal;
    const Vec3d axisX = Cross(Vec3d(0.0, -1.0, 0.0), axisZ).NormalizedOr(Vec3d(-1.0, 0.0, 0.0));
    const Vec3d axisY = Cross(axisZ, axisX);
    Mat4d matrix = Mat4d::Identity();
    const Vec3d axes[] = {axisX, axisY, axisZ};
    for (int32 row = 0; row < 3; ++row) {
        matrix.At(row, 0) = axes[row].x;
        matrix.At(row, 1) = axes[row].y;
        matrix.At(row, 2) = axes[row].z;
    }

    auto rotation = Quatd::TryFromRotationMatrix(matrix);
    return rotation ? rotation.Value() : Quatd::Identity();
}

bool IsGrassExcluded(const TerrainGrassPlacement& placement, const Vec3d& position) noexcept {
    if (placement.exclusionBoxes.IsEmpty()) {
        return false;
    }

    const Vec3d world = placement.componentToWorld.TransformPoint(position);
    for (const Box<double>& box : placement.exclusionBoxes) {
        if (box.Contains(world)) {
            return true;
        }
    }

    return false;
}

// 구역의 모든 자리를 읽고 남길 자리를 고른다. 남긴 수를 돌려준다.
usize ChooseGrassCandidates(const TerrainGrassPlacement& placement, const GrassGround& ground,
                            Array<GrassCandidate>& candidates) noexcept {
    const TerrainGrassRules& rules = placement.rules;
    const int32 side = placement.layout.candidatesPerSide;
    const double sectionQuads = static_cast<double>(placement.map->ComponentSizeQuads()) /
                                static_cast<double>(placement.layout.sectionsPerSide);
    const double originX = sectionQuads * static_cast<double>(placement.section.x);
    const double originY = sectionQuads * static_cast<double>(placement.section.y);
    const double cell = sectionQuads / static_cast<double>(side);
    const double jitter =
        math::Clamp(static_cast<double>(rules.placementJitter), 0.0, MaxGrassJitter) * 0.5 * cell;
    RandomStream random(static_cast<uint64>(static_cast<uint32>(placement.seed)));
    usize kept = 0;
    for (usize index = 0; index < candidates.Size(); ++index) {
        // 자리마다 난수를 모두 뽑는다. 그래서 한 곳의 weight나 설정 하나를 바꿔도 다른 자리의
        // 배율과 회전이 바뀌지 않는다(UE는 남긴 자리만 뽑아 뒤가 모두 바뀐다).
        const float offsetX = random.NextFloat01();
        const float offsetY = random.NextFloat01();
        const float threshold = random.NextFloat01();
        GrassCandidate& candidate = candidates[index];
        for (float& value : candidate.scale) {
            value = random.NextFloat01();
        }

        candidate.turn = random.NextFloat01();
        double x = 0.0;
        double y = 0.0;
        if (rules.useGrid) {
            const double column = static_cast<double>(index / static_cast<usize>(side));
            const double row = static_cast<double>(index % static_cast<usize>(side));
            x = originX + (column + 0.5) * cell +
                (static_cast<double>(offsetX) * 2.0 - 1.0) * jitter;
            y = originY + (row + 0.5) * cell + (static_cast<double>(offsetY) * 2.0 - 1.0) * jitter;
        } else {
            const uint32 number = placement.haltonStart + static_cast<uint32>(index);
            x = originX + math::Halton(number, GrassHaltonBaseX) * sectionQuads;
            y = originY + math::Halton(number, GrassHaltonBaseY) * sectionQuads;
        }

        candidate.ground = ground.Sample(x, y);
        const float weight = candidate.ground.weight;
        candidate.keep = weight > rules.allowedDensityRange.min &&
                         weight <= rules.allowedDensityRange.max && weight >= threshold &&
                         !candidate.ground.hole &&
                         !IsGrassExcluded(placement, candidate.ground.position);
        kept += candidate.keep ? 1 : 0;
    }

    return kept;
}

// 격자의 이웃 자리에서 구한 매끈한 법선이다. 이웃이 겹쳐 구할 수 없으면 거짓이다(맞추지 않는다).
bool SmoothGrassNormal(Span<const GrassCandidate> candidates, usize index, usize side,
                       Vec3d& normal) noexcept {
    const usize column = index / side;
    const usize row = index % side;
    const auto at = [&candidates](usize where) noexcept -> const Vec3d& {
        return candidates[where].ground.position;
    };
    const Vec3d alongX =
        at(column + 1 < side ? index + side : index) - at(column > 0 ? index - side : index);
    const Vec3d alongY = at(row + 1 < side ? index + 1 : index) - at(row > 0 ? index - 1 : index);
    const Vec3d cross = Cross(alongX, alongY);
    const double length = cross.Length();
    if (!(length > 0.0) || cross.z == 0.0) {
        return false;
    }

    normal = cross * ((cross.z < 0.0 ? -1.0 : 1.0) / length);
    return true;
}

Transform PlaceGrassCandidate(const TerrainGrassRules& rules, Span<const GrassCandidate> candidates,
                              usize index, usize side) noexcept {
    const GrassCandidate& candidate = candidates[index];
    Quatd rotation = Quatd::Identity();
    if (rules.randomRotation) {
        rotation = Quatd::FromUnitAxisAngle(
            Vec3d(0.0, 0.0, 1.0), static_cast<double>(candidate.turn) * math::TwoPi<double>);
    }

    if (rules.alignToSurface) {
        Vec3d normal = candidate.ground.normal;
        const bool smooth = rules.useGrid && !rules.alignToTriangleNormals;
        if (!smooth || SmoothGrassNormal(candidates, index, side, normal)) {
            rotation = AlignGrass(normal) * rotation;
        }
    }

    return Transform(rotation, candidate.ground.position, PickGrassScale(rules, candidate));
}

} // namespace

TerrainGrassRules TerrainGrassRules::From(const TerrainGrassVariety& variety) noexcept {
    TerrainGrassRules rules;
    rules.useGrid = variety.useGrid;
    rules.placementJitter = variety.placementJitter;
    rules.allowedDensityRange = variety.allowedDensityRange;
    rules.scaling = variety.scaling;
    rules.scaleX = variety.scaleX;
    rules.scaleY = variety.scaleY;
    rules.scaleZ = variety.scaleZ;
    rules.weightAttenuatesMaxScale = variety.weightAttenuatesMaxScale;
    rules.maxScaleWeightAttenuation = variety.maxScaleWeightAttenuation;
    rules.randomRotation = variety.randomRotation;
    rules.alignToSurface = variety.alignToSurface;
    rules.alignToTriangleNormals = variety.alignToTriangleNormals;
    return rules;
}

TerrainGrassLayout TerrainGrassLayout::Make(const Vec2d& componentSize, float density,
                                            int32 maxInstances) noexcept {
    TerrainGrassLayout layout;
    const double amount = math::Abs(componentSize.x * componentSize.y) *
                          static_cast<double>(density) / GrassDensityArea;
    if (!math::IsFinite(amount) || amount <= 0.0) {
        return layout;
    }

    const double sectionSide =
        math::Sqrt(static_cast<double>(math::Max(maxInstances, MinInstancesPerSection)));
    const double componentSide = math::Ceil(math::Sqrt(amount));
    const double sections = math::Clamp(math::Ceil(componentSide / sectionSide), 1.0,
                                        static_cast<double>(MaxSectionsPerSide));
    const double candidates = math::Floor(componentSide / sections);
    const double limit = math::Floor(sectionSide);
    layout.sectionsPerSide = static_cast<int32>(sections);
    layout.densityReduced = candidates > limit;
    layout.candidatesPerSide = static_cast<int32>(math::Min(candidates, limit));
    return layout;
}

Result<InstancedStaticMeshInstances> TerrainGrassPlacement::Place() const noexcept {
    using PlaceResult = Result<InstancedStaticMeshInstances>;
    const bool insideLayout = section.x >= 0 && section.y >= 0 &&
                              section.x < layout.sectionsPerSide &&
                              section.y < layout.sectionsPerSide;
    if (!map || !insideLayout || !math::IsFinite(rules.placementJitter)) {
        return PlaceResult::Failure(ErrorCode::InvalidArgument);
    }

    // 자리를 정수로 바꾸는 식이 넘치지 않게 component 전체의 크기로 본다.
    const Vec3d extent = terrainScale * static_cast<double>(map->ComponentSizeQuads());
    if (!math::IsFinite(extent.x) || !math::IsFinite(extent.y) || !math::IsFinite(extent.z)) {
        return PlaceResult::Failure(ErrorCode::InvalidArgument);
    }

    InstancedStaticMeshInstances placed(TerrainAllocator());
    const TerrainGrassPlane* plane = map->FindPlane(grass);
    if (plane == nullptr || layout.IsEmpty() || terrainScale.x == 0.0 || terrainScale.y == 0.0) {
        return PlaceResult::Success(Move(placed));
    }

    Array<GrassCandidate> candidates(TerrainAllocator());
    if (auto sized = candidates.TryResize(layout.SectionCandidates()); !sized) {
        return PlaceResult::Failure(sized.Error());
    }

    const GrassGround ground(*map, plane->weights.View(), terrainScale);
    const usize kept = ChooseGrassCandidates(*this, ground, candidates);

    // 위의 32 bit는 공간 순서, 아래 32 bit는 자리 번호다. 같은 칸이면 만든 순서가 된다.
    Array<uint64> order(TerrainAllocator());
    if (auto reserved = order.TryReserve(kept); !reserved) {
        return PlaceResult::Failure(reserved.Error());
    }

    const double sectionQuads = static_cast<double>(map->ComponentSizeQuads()) /
                                static_cast<double>(layout.sectionsPerSide);
    for (usize index = 0; index < candidates.Size(); ++index) {
        if (!candidates[index].keep) {
            continue;
        }

        const Vec3d& position = candidates[index].ground.position;
        const uint32 x = QuantizeGrassOrder(position.x / (terrainScale.x * sectionQuads) -
                                            static_cast<double>(section.x));
        const uint32 y = QuantizeGrassOrder(position.y / (terrainScale.y * sectionQuads) -
                                            static_cast<double>(section.y));
        const uint32 cell = SpreadGrassOrderBits(x) | (SpreadGrassOrderBits(y) << 1);
        (void)order.TryPushBack((static_cast<uint64>(cell) << 32) | static_cast<uint64>(index));
    }

    algo::Sort(order.View(), [](uint64 left, uint64 right) noexcept { return left < right; });

    Array<InstancedStaticMeshInstanceData> instances(TerrainAllocator());
    if (auto sized = instances.TryResize(kept); !sized) {
        return PlaceResult::Failure(sized.Error());
    }

    const usize side = static_cast<usize>(layout.candidatesPerSide);
    for (usize index = 0; index < kept; ++index) {
        const usize candidate = static_cast<usize>(order[index] & 0xffffffffu);
        instances[index].transform = PlaceGrassCandidate(rules, candidates.View(), candidate, side);
    }

    if (auto assigned = placed.Assign(Move(instances), Array<float>(TerrainAllocator()), 0);
        !assigned) {
        return PlaceResult::Failure(assigned.Error());
    }

    return PlaceResult::Success(Move(placed));
}

int32 TerrainGrassSeed(NameKey grass, const AssetId& type, const IntVec2& component,
                       const IntVec2& section, int32 variety) noexcept {
    uint8 name[NameKey::EncodedBytes];
    grass.Encode(name);
    uint32 hash = Crc32(Span<const uint8>(name));
    const uint32 values[] = {
        static_cast<uint32>(type.value.high), static_cast<uint32>(type.value.high >> 32),
        static_cast<uint32>(type.value.low),  static_cast<uint32>(type.value.low >> 32),
        static_cast<uint32>(component.x),     static_cast<uint32>(component.y),
        static_cast<uint32>(section.x),       static_cast<uint32>(section.y),
        static_cast<uint32>(variety),
    };
    for (const uint32 value : values) {
        const uint8 bytes[] = {static_cast<uint8>(value), static_cast<uint8>(value >> 8),
                               static_cast<uint8>(value >> 16), static_cast<uint8>(value >> 24)};
        hash = Crc32(Span<const uint8>(bytes), hash);
    }

    return hash == 0 ? 1 : static_cast<int32>(hash);
}

} // namespace rocks
