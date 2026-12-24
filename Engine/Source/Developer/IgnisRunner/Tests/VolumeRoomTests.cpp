// 구운 볼륨 라이트맵을 장면째로 보는 시험이다(Docs/Design/Ignis 13.7·14.18.10절 — LT03): 벽 너머의
// 빛, 벽 속의 표본점, 움직이는 물체가 받는 값의 연속, 라이트맵과 같은 조도.
#include "../../IgnisCore/Tests/BakeTraceTestScene.h"
#include "../../IgnisCore/Tests/BakedVolumeView.h"
#include "BakeRunFolder.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Estimate/BakeTexelPoints.h>
#include <IgnisCore/Estimate/BakeVolumeSh.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <IgnisRunner/RunBake.h>
#include <StaticLighting/Volume/SampleVolumeLightmap.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::volume_room_tests_file {

namespace {

constexpr uint32 AnyBricks = NumericLimits<uint32>::Max();

// 장면을 구워 볼륨을 읽는 폴더다.
class BakedRoom {
public:
    // samples는 라이트맵 texel의 표본 수이고, 볼륨 표본점의 품질 배수이기도 하다.
    BakedRoom(BakeTraceTestScene& builder, float cellSize, int32 samples,
              Allocator& allocator) noexcept
        : allocator_(allocator), scene_(builder.Scene()), folder_(allocator) {
        constexpr uint32 Threads = 4;
        builder.MakeWritable();
        scene_.settings.seed = 77;
        scene_.settings.giSamples = samples;
        scene_.settings.denoise = LightBakeDenoiseMode::None;
        scene_.settings.volumeLightmapDetailCellSize = cellSize;
        scene_.settings.volumeLightmapQualityMultiplier = static_cast<float>(samples);
        CHECK(scene_.bakedLevels.TryPushBack(0u));
        BakeRunDesc desc;
        desc.scenePath = folder_.ScenePath();
        desc.outDirectory = folder_.Out();
        desc.threads = Threads;
        desc.memoryBudgetBytes = uint64{512} << 20;
        Array<uint8> bytes(allocator);
        if (!builder.IsReady() || !folder_.WriteScene(scene_) ||
            RunBake(desc, allocator) != BakeWorkerExit::Success ||
            !folder_.Read("final/volume.rigv", bytes)) {
            return;
        }

        auto read = ReadBakedVolumeFile(bytes.View(), AnyBricks, allocator);
        if (read) {
            baked_.Emplace(static_cast<BakedVolume&&>(read.Value().baked));
            view_.Emplace(baked_.Value(), allocator);
        }
    }

    bool IsReady() const noexcept {
        return view_.HasValue() && view_.Value().IsReady();
    }

    const BakedVolume& Volume() const noexcept {
        return baked_.Value();
    }

    VolumeLightmapSample At(const Vec3& position) const noexcept {
        return SampleVolumeLightmap(view_.Value().View(),
                                    scene_.origin + Vec3d(position.x, position.y, position.z));
    }

    // position의 값을 주는 벽돌이다(가장 고운 단계). 볼륨 밖이면 nullptr이다.
    const BakeVolumeBrick* BrickAt(const Vec3d& position) const noexcept {
        const BakedVolume& volume = baked_.Value();
        const Vec3d low = volume.WorldMinimum();
        const BakeVolumeBrick* finest = nullptr;
        for (const BakeVolumeBrick& brick : volume.bricks) {
            const Vec3d start = low + CornerOf(brick.cell * BakeVolumeBrickSize);
            const double side =
                volume.cellSize * BakeVolumeBrickSize * BakeVolumeBrickCells(brick.step);
            if (position.x >= start.x && position.y >= start.y && position.z >= start.z &&
                position.x < start.x + side && position.y < start.y + side &&
                position.z < start.z + side) {
                finest = &brick;
            }
        }

        return finest;
    }

    // position의 값을 섞는 표본점마다 visit(world 자리, 가중)을 부른다.
    template <class Visit>
    void ForEachCorner(const Vec3d& position, Visit&& visit) const noexcept {
        const BakedVolume& volume = baked_.Value();
        const Vec3d low = volume.WorldMinimum();
        const BakeVolumeBrick* finest = BrickAt(position);
        REQUIRE(finest != nullptr);
        const double spacing = volume.cellSize * BakeVolumeBrickCells(finest->step);
        const Vec3d start = low + CornerOf(finest->cell * BakeVolumeBrickSize);
        const Vec3d local = (position - start) * (1.0 / spacing);
        const Vec3d base(math::Floor(local.x), math::Floor(local.y), math::Floor(local.z));
        const Vec3d share = local - base;
        for (uint32 corner = 0; corner < 8; ++corner) {
            const Vec3d step((corner & 1) != 0 ? 1.0 : 0.0, (corner & 2) != 0 ? 1.0 : 0.0,
                             (corner & 4) != 0 ? 1.0 : 0.0);
            const double weight = (step.x > 0.0 ? share.x : 1.0 - share.x) *
                                  (step.y > 0.0 ? share.y : 1.0 - share.y) *
                                  (step.z > 0.0 ? share.z : 1.0 - share.z);
            visit(start + (base + step) * spacing, weight);
        }
    }

    // 라이트맵 단위의 유효한 texel마다 visit(할당, 표본점, 조도)를 부른다.
    template <class Visit>
    bool ForEachTexel(Visit&& visit) const noexcept {
        auto units = ListBakeWorkUnits(scene_, 0, allocator_);
        if (!units) {
            return false;
        }

        for (const BakeWorkUnit& unit : units.Value()) {
            auto file = BakeUnitFileName(unit.index, allocator_);
            auto name =
                file ? TryFormat(allocator_, "{}/{}", BakeUnitFolderName, file.Value().View())
                     : Result<String>::Failure(file.Error());
            Array<uint8> bytes(allocator_);
            if (unit.kind != BakeWorkUnitKind::Lightmap || !name ||
                !folder_.Read(name.Value().View(), bytes)) {
                return false;
            }

            auto read = ReadBakeUnitFile(bytes.View(), allocator_);
            Optional<BakeTexelPoints> points;
            RunDeterministicBody([&]() noexcept {
                auto made = BuildTexelSamplePoints(scene_, unit.allocation, unit.rect, allocator_);
                if (made) {
                    points.Emplace(static_cast<BakeTexelPoints&&>(made.Value()));
                }
            });
            if (!read || !points.HasValue()) {
                return false;
            }

            for (uint32 texel = 0; texel < unit.rect.TexelCount(); ++texel) {
                const Span<const BakeTexelPoint> own = points.Value().PointsOf(texel);
                const BakeTexelAccumulator& value = read.Value().texels[texel];
                if (!own.IsEmpty() && !value.IsInvalid()) {
                    const auto samples = static_cast<float>(value.sampleCount);
                    const auto open = static_cast<float>(value.sampleCount - value.backfaceCount);
                    visit(unit.allocation, own[0],
                          value.direct.incidentLighting * (1.0f / samples) +
                              value.gathered.incidentLighting * (1.0f / open));
                }
            }
        }

        return true;
    }

private:
    Vec3d CornerOf(const IntVec3& samples) const noexcept {
        const double size = baked_.Value().cellSize;
        return Vec3d(samples.x * size, samples.y * size, samples.z * size);
    }

    Allocator& allocator_;
    BakeScene& scene_;
    BakeRunFolder folder_;
    Optional<BakedVolume> baked_;
    Optional<BakedVolumeView> view_;
};

Vec3 ToFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

BakeTestMaterial Diffuse(const Vec3& albedo) noexcept {
    BakeTestMaterial material;
    material.albedo = albedo;
    return material;
}

// y = 0의 벽이 닫힌 방을 둘로 나눈다. 왼쪽(−y)에는 붉은 광원만, 오른쪽에는 초록 광원만 있어 한쪽에
// 다른 색이 있으면 벽을 넘은 빛이다.
struct DividedRoom {
    static constexpr float HalfSize = 100.0f;
    static constexpr float CellSize = 20.0f;

    DividedRoom(float wallThickness, Allocator& allocator) noexcept
        : builder(allocator), halfWall(wallThickness * 0.5f) {
        constexpr uint32 Resolution = 32;
        const uint32 white = builder.AddMaterial(Diffuse(Vec3(0.75f, 0.75f, 0.75f)));
        const Vec3 x = Vec3::UnitX() * HalfSize;
        const Vec3 z = Vec3::UnitZ() * HalfSize;
        builder.AddRoom(Vec3(), HalfSize, white);
        const uint32 left = builder.AddQuad(Vec3(0.0f, -halfWall, 0.0f), x, z, white);
        const uint32 right = builder.AddQuad(Vec3(0.0f, halfWall, 0.0f), z, x, white);
        builder.AddAllocation(left, Resolution, false);
        builder.AddAllocation(right, Resolution, false);
        for (const float side : {-1.0f, 1.0f}) {
            BakeLight& light = builder.AddLight(BakeLightType::Point);
            light.position = Vec3(15.0f, side * 62.0f, 35.0f);
            light.attenuationRadius = 1000.0f;
            light.brightness = 10000.0f;
            light.color = side < 0.0f ? LinearColor(1.0f, 0.0f, 0.0f, 1.0f)
                                      : LinearColor(0.0f, 1.0f, 0.0f, 1.0f);
        }
    }

    BakeTraceTestScene builder;
    float halfWall;
};

} // namespace

// 섞는 표본점이 모두 자기 방에 있으면 다른 방의 색은 정확히 0이다. 벽 속이나 벽 너머의 표본점을
// 섞으면 그 가중의 합까지만 다른 색이 들 수 있다.
TEST(VolumeRoom_WallKeepsLightApart) {
    // 벽이 표본 간격보다 두꺼울 때와 얇을 때다.
    for (const float thickness : {50.0f, 4.0f}) {
        SystemAllocator allocator;
        DividedRoom room(thickness, allocator);
        const BakedRoom baked(room.builder, DividedRoom::CellSize, 1, allocator);
        REQUIRE(baked.IsReady());
        uint32 separate = 0;
        uint32 mixed = 0;
        bool isApart = true;
        bool isBounded = true;
        bool isLit = true;
        bool isFineByTheWall = true;
        for (float y = -97.0f; y < 98.0f; y += 3.0f) {
            if (math::Abs(y) <= room.halfWall) {
                continue;
            }

            for (float x = -90.0f; x < 91.0f; x += 13.0f) {
                for (float z = -90.0f; z < 91.0f; z += 13.0f) {
                    const float side = y < 0.0f ? -1.0f : 1.0f;
                    const auto foreignOf = [&](const Vec3& ambient) noexcept {
                        return side < 0.0f ? ambient.y : ambient.x;
                    };
                    double across = 0.0;
                    float brightest = 0.0f;
                    baked.ForEachCorner(Vec3d(x, y, z), [&](const Vec3d& corner,
                                                            double weight) noexcept {
                        if (corner.y * side <= room.halfWall) {
                            across += weight;
                            brightest = math::Max(
                                brightest, foreignOf(baked.At(ToFloat(corner)).shCoefficients[0]));
                        }
                    });
                    const BakeVolumeBrick* brick = baked.BrickAt(Vec3d(x, y, z));
                    REQUIRE(brick != nullptr);
                    if (math::Abs(y) - room.halfWall < DividedRoom::CellSize) {
                        isFineByTheWall = isFineByTheWall && brick->step == 0;
                    }

                    const VolumeLightmapSample sample = baked.At(Vec3(x, y, z));
                    float other = 0.0f;
                    for (const Vec3& coefficient : sample.shCoefficients) {
                        other = math::Max(other,
                                          math::Abs(side < 0.0f ? coefficient.y : coefficient.x));
                    }

                    const Vec3& ambient = sample.shCoefficients[0];
                    isLit = isLit && (side < 0.0f ? ambient.x : ambient.y) > 0.0f;
                    if (across == 0.0) {
                        ++separate;
                        isApart = isApart && other == 0.0f;
                    } else {
                        ++mixed;
                        // 자기 방의 표본점은 0이므로 벽 너머 표본점의 몫만 남는다. 셰이더 식의
                        // 반올림만큼 여유를 둔다.
                        isBounded =
                            isBounded && foreignOf(ambient) <=
                                             brightest * (static_cast<float>(across) + 1.0e-3f);
                    }
                }
            }
        }

        CHECK((separate > 8000 && mixed > 500));
        CHECK(isFineByTheWall);
        CHECK(isApart);
        CHECK(isBounded);
        CHECK(isLit);
    }
}

// 벽 속의 표본점은 무효이고 이웃 값으로 채운다.
TEST(VolumeRoom_FillsSamplesInsideTheWall) {
    SystemAllocator allocator;
    DividedRoom room(50.0f, allocator);
    const BakedRoom baked(room.builder, DividedRoom::CellSize, 1, allocator);
    REQUIRE(baked.IsReady());
    // 닫힌 방의 바깥 표본점도 무효이므로, 표본점이 거의 들지 않는 얇은 벽과 견준다.
    DividedRoom thinRoom(4.0f, allocator);
    const BakedRoom thin(thinRoom.builder, DividedRoom::CellSize, 1, allocator);
    REQUIRE(thin.IsReady());
    REQUIRE(baked.Volume().bricks == thin.Volume().bricks);
    CHECK(baked.Volume().invalidSamples > thin.Volume().invalidSamples + 100);
    for (const float y : {-20.0f, -10.0f, 0.0f, 10.0f, 20.0f}) {
        const Vec3 ambient = baked.At(Vec3(20.0f, y, 10.0f)).shCoefficients[0];
        CHECK(ambient.x + ambient.y > 0.0f);
    }
}

// 물체가 조금씩 움직이면 받는 값도 조금씩 바뀐다. 벽돌의 경계에서도 뛰지 않는다.
TEST(VolumeRoom_MovingObjectChangesSmoothly) {
    SystemAllocator allocator;
    DividedRoom room(50.0f, allocator);
    const BakedRoom baked(room.builder, DividedRoom::CellSize, 1, allocator);
    REQUIRE(baked.IsReady());
    float brightest = 0.0f;
    for (const VolumeLightmapTexel& texel : baked.Volume().texels) {
        brightest = math::Max(brightest, texel.ambient.ToVector().x);
    }

    constexpr float Step = 0.25f;
    // 가장 가파른 기울기는 표본 간격 하나에 0에서 가장 밝은 값까지다. 저장 형식의 반올림(6 bit
    // 가수)은 경계의 양쪽에서 다를 수 있다.
    constexpr float Slope = Step / DividedRoom::CellSize;
    constexpr float Rounding = 2.0f / 64.0f;
    const Vec3 starts[] = {Vec3(-95.0f, -60.0f, 5.0f), Vec3(11.0f, -95.0f, 12.0f),
                           Vec3(-30.0f, -45.0f, -95.0f)};
    const Vec3 directions[] = {Vec3::UnitX(), Vec3::UnitY(), Vec3::UnitZ()};
    for (usize line = 0; line < 3; ++line) {
        bool isSmooth = true;
        float last = baked.At(starts[line]).shCoefficients[0].x;
        for (float along = Step; along < 190.0f; along += Step) {
            const float value =
                baked.At(starts[line] + directions[line] * along).shCoefficients[0].x;
            isSmooth = isSmooth && math::Abs(value - last) <=
                                       brightest * Slope + math::Max(value, last) * Rounding;
            last = value;
        }

        CHECK(isSmooth);
    }

    // 벽돌 경계의 바로 양쪽이다. 떨어진 거리가 없다시피 하므로 저장 형식의 반올림만 남는다.
    constexpr double IndexCellSize = DividedRoom::CellSize * BakeVolumeBrickSize;
    constexpr double Aside = 0.002;
    const Vec3d low = baked.Volume().WorldMinimum();
    uint32 crossings = 0;
    bool isSeamless = true;
    for (uint32 axis = 0; axis < 3; ++axis) {
        const auto pick = [axis](const Vec3d& value) noexcept {
            return axis == 0 ? value.x : axis == 1 ? value.y : value.z;
        };
        const double first = pick(low);
        const Vec3d unit(axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0);
        const double start = math::Floor((-95.0 - first) / IndexCellSize) + 1.0;
        for (double plane = first + start * IndexCellSize; plane < 95.0; plane += IndexCellSize) {
            for (double u = -91.0; u < 92.0; u += 13.0) {
                for (double v = -91.0; v < 92.0; v += 13.0) {
                    const Vec3d across(axis == 0 ? plane : u,
                                       axis == 1   ? plane
                                       : axis == 0 ? u
                                                   : v,
                                       axis == 2 ? plane : v);
                    const Vec3d before = across - unit * Aside;
                    const Vec3d after = across + unit * Aside;
                    const BakeVolumeBrick* left = baked.BrickAt(before);
                    const BakeVolumeBrick* right = baked.BrickAt(after);
                    REQUIRE((left != nullptr && right != nullptr));
                    if (left == right) {
                        continue;
                    }

                    ++crossings;
                    const Vec3 one = baked.At(ToFloat(before)).shCoefficients[0];
                    const Vec3 other = baked.At(ToFloat(after)).shCoefficients[0];
                    const float brighter = math::Max(one.x, other.x);
                    const float greener = math::Max(one.y, other.y);
                    isSeamless = isSeamless && math::Abs(one.x - other.x) <= brighter * Rounding &&
                                 math::Abs(one.y - other.y) <= greener * Rounding;
                }
            }
        }
    }

    CHECK(crossings > 1000);
    CHECK(isSeamless);
}

// Cornell box와 같은 크기와 색의 방이다. 면에서 표본 간격 하나와 둘만큼 떨어진 자리의 볼륨 조도를
// 면까지 곧게 이으면 그 면의 라이트맵 조도가 나온다.
TEST(VolumeRoom_MatchesTheLightmap) {
    constexpr float HalfSize = 275.0f;
    constexpr float CellSize = 25.0f;
    constexpr uint32 Resolution = 16;
    constexpr int32 Samples = 8;
    constexpr uint32 Faces = 5;
    // 구석은 표본점의 간격으로 따라갈 수 없으므로 뺀다.
    constexpr float Inner = HalfSize - CellSize * 3.0f;
    SystemAllocator allocator;
    BakeTraceTestScene builder(allocator);
    const uint32 white = builder.AddMaterial(Diffuse(Vec3(0.725f, 0.71f, 0.68f)));
    const uint32 red = builder.AddMaterial(Diffuse(Vec3(0.63f, 0.065f, 0.05f)));
    const uint32 green = builder.AddMaterial(Diffuse(Vec3(0.14f, 0.45f, 0.091f)));
    const Vec3 x = Vec3::UnitX() * HalfSize;
    const Vec3 y = Vec3::UnitY() * HalfSize;
    const Vec3 z = Vec3::UnitZ() * HalfSize;
    const Vec3 normals[Faces] = {Vec3::UnitZ(), Vec3::UnitX(), -Vec3::UnitX(), Vec3::UnitY(),
                                 -Vec3::UnitY()};
    (void)builder.AddQuad(-z, x, y, white);
    (void)builder.AddQuad(-x, y, z, white);
    (void)builder.AddQuad(x, z, y, white);
    (void)builder.AddQuad(-y, z, x, red);
    (void)builder.AddQuad(y, x, z, green);
    (void)builder.AddQuad(z, y, x, white);
    for (uint32 face = 0; face < Faces; ++face) {
        builder.AddAllocation(face, Resolution, false);
    }

    BakeLight& light = builder.AddLight(BakeLightType::Rect);
    light.position = Vec3(0.0f, 0.0f, HalfSize - 1.0f);
    light.direction = -Vec3::UnitZ();
    light.tangent = Vec3::UnitX();
    light.sourceWidth = 130.0f;
    light.sourceHeight = 105.0f;
    light.attenuationRadius = 1.0e6f;
    light.brightness = 10000.0f;
    const BakedRoom baked(builder, CellSize, Samples, allocator);
    REQUIRE(baked.IsReady());

    Vec3 lightmap[Faces];
    Vec3 volume[Faces];
    REQUIRE(baked.ForEachTexel(
        [&](uint32 face, const BakeTexelPoint& point, const Vec3& irradiance) noexcept {
            const Vec3& normal = normals[face];
            const Vec3 along = point.position - normal * Dot(point.position, normal);
            if (along.MaxAbsComponent() > Inner) {
                return;
            }

            const BakeVolumeShBasis basis = BakeVolumeShBasisOf(normal);
            const auto irradianceAt = [&](float distance) noexcept {
                const VolumeLightmapSample sample = baked.At(point.position + normal * distance);
                Vec3 sum;
                for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
                    // cos 로브의 band마다의 값이다.
                    constexpr float Pi = 3.14159265f;
                    const float lobe = index == 0 ? Pi : index < 4 ? Pi * 2.0f / 3.0f : Pi / 4.0f;
                    sum += sample.shCoefficients[index] * (basis.values[index] * lobe);
                }

                return sum;
            };
            lightmap[face] += irradiance;
            volume[face] += irradianceAt(CellSize) * 2.0f - irradianceAt(CellSize * 2.0f);
        }));

    // 부모와 값이 비슷한 벽돌은 거두어 표본 간격이 네 배인 자리가 있다. 벽 곁에서는 몇 % 어긋난다.
    constexpr float Tolerance = 0.08f;
    for (uint32 face = 0; face < Faces; ++face) {
        const Vec3 ratio(volume[face].x / lightmap[face].x, volume[face].y / lightmap[face].y,
                         volume[face].z / lightmap[face].z);
        const bool isNear = math::Abs(ratio.x - 1.0f) < Tolerance &&
                            math::Abs(ratio.y - 1.0f) < Tolerance &&
                            math::Abs(ratio.z - 1.0f) < Tolerance;
        CHECK(isNear);
    }
}

} // namespace rocks::ignis::test::volume_room_tests_file
