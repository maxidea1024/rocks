// 정적 그림자 깊이 맵 시험(Docs/Design/Ignis 14.11.10·14.11.12절): 광원 종류마다 판까지의 깊이와
// 런타임이 찾는 자리가 맞는지, 중요 범위와 크기의 상한, 파일의 왕복·손상·거절을 본다.
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeDepthMapSize.h>
#include <IgnisCore/Backend/BakeDepthMapUnitFile.h>
#include <IgnisCore/Backend/BakeShadowDepthMap.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <Platform/Memory.h>
#include <math.h>

#include "BakeShadowTestScene.h"

namespace rocks::ignis::test::bake_depth_map_tests_file {

namespace {

constexpr float Pi = 3.14159265f;
// half float 두 칸쯤이다.
constexpr double DepthTolerance = 1.5e-3;

// 할당이 없는 작은 장면이다. 한 변이 40 cm인 판이 z = −50과 −80에 겹쳐 있고, 넓은 바닥이 z = −100에
// 있다.
class DepthScene {
public:
    static constexpr float PlateHalfSize = 20.0f;
    static constexpr double PlateHeight = -50.0;
    static constexpr double FloorHeight = -100.0;

    DepthScene() noexcept : builder_(allocator_), data_(allocator_) {
        const uint32 material = builder_.AddMaterial({});
        const float heights[] = {-80.0f, static_cast<float>(PlateHeight)};
        for (const float height : heights) {
            (void)builder_.AddQuad(Vec3(0.0f, 0.0f, height), Vec3::UnitX() * PlateHalfSize,
                                   Vec3::UnitY() * PlateHalfSize, material);
        }

        (void)builder_.AddQuad(Vec3(0.0f, 0.0f, static_cast<float>(FloorHeight)),
                               Vec3::UnitX() * 200.0f, Vec3::UnitY() * 200.0f, material);
        builder_.Scene().origin = Vec3d(1000.0, -2000.0, 300.0);
    }

    BakeLight& AddLight(BakeLightType type) noexcept {
        BakeLight& light = builder_.AddLight(type);
        light.mobility = BakeLightMobility::Stationary;
        light.direction = -Vec3::UnitZ();
        light.tangent = Vec3::UnitX();
        light.attenuationRadius = 200.0f;
        light.outerConeAngle = 45.0f;
        return light;
    }

    void AddImportance(const Vec3d& center, const Vec3d& halfExtent,
                       const Quatd& rotation = Quatd::Identity()) noexcept {
        auto shape = VolumeShape::TryBox(center, rotation, halfExtent);
        CHECK(static_cast<bool>(shape));
        BakeImportanceVolume volume;
        volume.shape = shape.Value();
        CHECK(static_cast<bool>(builder_.Scene().importanceVolumes.TryPushBack(volume)));
    }

    BakeScene& Scene() noexcept {
        return builder_.Scene();
    }

    // 하나뿐인 깊이 맵 단위를 굽는다.
    bool Bake() noexcept {
        auto units = ListBakeWorkUnits(builder_.Scene(), 0, allocator_);
        BakeBruteForceBackend backend(allocator_);
        if (!builder_.IsReady() || !units || units.Value().Size() != 1 ||
            !backend.Prepare(builder_.Scene(), {})) {
            return false;
        }

        BakeSerialSplitter splitter;
        auto data = BakeShadowDepthMap(builder_.Scene(), units.Value()[0], backend, splitter, {},
                                       allocator_);
        if (!data) {
            return false;
        }

        CHECK(splitter.Work() == units.Value()[0].rect.TexelCount());
        data_ = static_cast<BakeDepthMapUnitData&&>(data.Value());
        return true;
    }

    // 단위의 크기만 구한다.
    BakeTexelRect Size() noexcept {
        auto units = ListBakeWorkUnits(builder_.Scene(), 0, allocator_);
        CHECK(static_cast<bool>(units));
        CHECK(units.Value().Size() == 1);
        return units.Value()[0].rect;
    }

    const BakeDepthMapUnitData& Data() const noexcept {
        return data_;
    }

    double DepthAt(uint32 x, uint32 y) const noexcept {
        const usize index = static_cast<usize>(y) * data_.unit.rect.width + x;
        return Float16{data_.depths[index]}.ToFloat();
    }

    // 맵의 [0, 1] 자리에서 가장 가까운 칸의 깊이다.
    double DepthNear(double u, double v) const noexcept {
        const BakeTexelRect& rect = data_.unit.rect;
        return DepthAt(static_cast<uint32>(u * (rect.width - 1) + 0.5),
                       static_cast<uint32>(v * (rect.height - 1) + 0.5));
    }

    Allocator& Memory() noexcept {
        return allocator_;
    }

private:
    SystemAllocator allocator_;
    BakeTraceTestScene builder_;
    BakeDepthMapUnitData data_;
};

// 장면 원점 기준 점을 행렬로 옮긴다.
Vec4d Project(const DepthScene& scene, const BakeScene& source, const Vec3d& point) noexcept {
    const Vec3d world = point + source.origin;
    return scene.Data().worldToLight.TransformVector4(Vec4d(world.x, world.y, world.z, 1.0));
}

bool IsNear(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

} // namespace

// 중요 볼륨이 정한 상자를 위에서 내려다본다. 표면의 점을 행렬로 옮기면 그 자리의 깊이와 같다.
TEST(BakeDepthMap_DirectionalMatchesMatrix) {
    DepthScene scene;
    (void)scene.AddLight(BakeLightType::Directional);
    // 높이 z = 0에서 −200까지다.
    scene.AddImportance(Vec3d(10.0, 20.0, -100.0), Vec3d(100.0, 150.0, 100.0));
    REQUIRE(scene.Bake());
    // UE처럼 폭 / 10 cm다. 빛이 −Z면 첫 축은 +X다.
    CHECK(scene.Data().unit.rect == (BakeTexelRect{0, 0, 20, 30}));
    const Vec3d points[] = {
        Vec3d(5.0, -5.0, DepthScene::PlateHeight), Vec3d(-10.0, 10.0, DepthScene::PlateHeight),
        Vec3d(80.0, 100.0, DepthScene::FloorHeight), Vec3d(-60.0, -90.0, DepthScene::FloorHeight)};
    for (const Vec3d& point : points) {
        const Vec4d projected = Project(scene, scene.Scene(), point);
        CHECK(IsNear(projected.w, 1.0, 1.0e-12));
        CHECK(IsNear(projected.z, -point.z / 200.0, 1.0e-9));
        REQUIRE(projected.x >= 0.0);
        REQUIRE(projected.x <= 1.0);
        REQUIRE(projected.y >= 0.0);
        REQUIRE(projected.y <= 1.0);
        CHECK(IsNear(scene.DepthNear(projected.x, projected.y), projected.z, DepthTolerance));
    }
}

// 기울어진 빛도 행렬과 깊이가 맞는다. 판 위의 점은 판의 깊이다.
TEST(BakeDepthMap_TiltedDirectionalMatchesMatrix) {
    DepthScene scene;
    BakeLight& light = scene.AddLight(BakeLightType::Directional);
    light.direction = Vec3(0.6f, 0.0f, -0.8f);
    light.tangent = Vec3(0.8f, 0.0f, 0.6f);
    scene.AddImportance(Vec3d(0.0, 0.0, -50.0), Vec3d(80.0, 80.0, 50.0));
    REQUIRE(scene.Bake());
    // 칸이 10 cm라 가장 가까운 칸의 깊이는 기울기만큼(최대 5 cm × 0.75 두 축 중 하나) 다르다.
    const double slope = 5.5 * 0.75 / 176.0;
    const Vec3d points[] = {Vec3d(0.0, 0.0, DepthScene::PlateHeight),
                            Vec3d(5.0, 5.0, DepthScene::PlateHeight)};
    for (const Vec3d& point : points) {
        const Vec4d projected = Project(scene, scene.Scene(), point);
        CHECK(
            IsNear(scene.DepthNear(projected.x, projected.y), projected.z, slope + DepthTolerance));
    }
}

// spot은 xy만 w로 나누고 z는 그대로 견준다.
TEST(BakeDepthMap_SpotDividesOnlyPosition) {
    DepthScene scene;
    BakeLight& light = scene.AddLight(BakeLightType::Spot);
    light.position = Vec3(0.0f, 10.0f, 20.0f);
    REQUIRE(scene.Bake());
    // 끝 평면의 반지름 200 cm / 10 cm다. 반올림으로 하나 적을 수 있다.
    const uint32 side = scene.Data().unit.rect.width;
    CHECK(side >= 19);
    CHECK(side <= 20);
    CHECK(scene.Data().unit.rect.height == side);
    const Vec3d points[] = {Vec3d(0.0, 5.0, DepthScene::PlateHeight),
                            Vec3d(70.0, 60.0, DepthScene::FloorHeight),
                            Vec3d(-60.0, -70.0, DepthScene::FloorHeight)};
    for (const Vec3d& point : points) {
        const Vec4d projected = Project(scene, scene.Scene(), point);
        const double depth = 20.0 - point.z;
        CHECK(IsNear(projected.w, depth, 1.0e-9));
        CHECK(IsNear(projected.z, depth / 200.0, 1.0e-9));
        CHECK(IsNear(scene.DepthNear(projected.x / projected.w, projected.y / projected.w),
                     projected.z, DepthTolerance));
    }
}

// point와 rect는 런타임이 쓰는 각도 식으로 찾은 자리에 광원까지의 거리가 있다.
TEST(BakeDepthMap_PointAndRectUseAngles) {
    const BakeLightType types[] = {BakeLightType::Point, BakeLightType::Rect};
    for (const BakeLightType type : types) {
        DepthScene scene;
        BakeLight& light = scene.AddLight(type);
        light.position = Vec3(3.0f, 4.0f, -20.0f);
        light.sourceWidth = 10.0f;
        light.sourceHeight = 10.0f;
        REQUIRE(scene.Bake());
        CHECK(scene.Data().unit.rect == (BakeTexelRect{0, 0, 80, 80}));
        const Vec4d unchanged = Project(scene, scene.Scene(), Vec3d(1.0, 2.0, 3.0));
        CHECK(IsNear(unchanged.x, 1001.0, 0.0));
        CHECK(IsNear(unchanged.w, 1.0, 0.0));

        const Vec3d points[] = {Vec3d(5.0, 0.0, DepthScene::PlateHeight),
                                Vec3d(0.0, 9.0, DepthScene::PlateHeight),
                                Vec3d(100.0, 80.0, DepthScene::FloorHeight)};
        for (const Vec3d& point : points) {
            // VolumeLightingCommonSampling.ush의 식이다.
            const Vec3d offset = point - Vec3d(light.position);
            const double distance = offset.Length();
            const double angle = atan2(offset.y, offset.x) / (2.0 * Pi);
            const double u = angle > 0.0 ? angle : angle + 1.0;
            const double v = acos(offset.z / distance) / Pi;
            // 칸 하나의 각도만큼 비스듬한 면에서 거리가 달라진다.
            constexpr double AngleStep = 2.0 * Pi / 80.0;
            const double slack = distance * distance / math::Abs(offset.z) * AngleStep / 200.0;
            CHECK(IsNear(scene.DepthNear(u, v), distance / 200.0, slack + DepthTolerance));
        }

        // 위쪽에는 막는 것이 없다.
        CHECK(scene.DepthAt(0, 0) == 1.0);
        CHECK(scene.DepthAt(40, 10) == 1.0);
    }
}

// 중요 볼륨이 없으면 그림자를 만드는 인스턴스의 상자를 500 cm씩 넓히고, 반경이 100 m를 넘으면
// 자른다. 두께가 0인 볼륨은 쓰지 않거나 1 cm로 늘린다.
TEST(BakeDepthMap_ImportanceFallsBackToCasters) {
    DepthScene scene;
    (void)scene.AddLight(BakeLightType::Directional);
    // 바닥 400 cm + 양쪽 500 cm다.
    CHECK(scene.Size() == (BakeTexelRect{0, 0, 140, 140}));

    // 크기가 0인 볼륨은 없는 것과 같다.
    scene.AddImportance(Vec3d(), Vec3d());
    CHECK(scene.Size() == (BakeTexelRect{0, 0, 140, 140}));

    // 납작한 볼륨: 두께 0인 축은 1 cm이고 맵은 유한하다.
    scene.Scene().importanceVolumes.Clear();
    scene.AddImportance(Vec3d(0.0, 0.0, DepthScene::FloorHeight), Vec3d(50.0, 0.0, 0.0));
    REQUIRE(scene.Bake());
    CHECK(scene.Data().unit.rect == (BakeTexelRect{0, 0, 10, BakeMinDepthMapSide}));
    CHECK(scene.Data().worldToLight.IsFinite());

    // 45도 돌린 상자는 그것을 감싼 상자다.
    scene.Scene().importanceVolumes.Clear();
    const double half = 0.5 * 0.25 * Pi;
    scene.AddImportance(Vec3d(), Vec3d(100.0, 100.0, 100.0), Quatd(0.0, 0.0, sin(half), cos(half)));
    CHECK(scene.Size() == (BakeTexelRect{0, 0, 28, 28}));

    // 아주 큰 장면은 가운데 200 m만 남긴다.
    scene.Scene().importanceVolumes.Clear();
    scene.Scene().instances[2].localToWorld.axisX = Vec3::UnitX() * 1000.0f;
    CHECK(scene.Size() == (BakeTexelRect{0, 0, 2000, 2000}));
}

// 막는 것이 없으면 가장 작은 맵이고 모두 1이다.
TEST(BakeDepthMap_NoCastersIsOpen) {
    DepthScene scene;
    (void)scene.AddLight(BakeLightType::Directional);
    for (BakeInstance& instance : scene.Scene().instances) {
        instance.flags &= ~BakeInstanceFlagBit(BakeInstanceFlags::CastShadow);
    }

    REQUIRE(scene.Bake());
    CHECK(scene.Data().unit.rect ==
          (BakeTexelRect{0, 0, BakeMinDepthMapSide, BakeMinDepthMapSide}));
    CHECK(scene.Data().worldToLight.IsFinite());
    for (const uint16 depth : scene.Data().depths) {
        CHECK(Float16{depth}.ToFloat() == 1.0f);
    }
}

// 전체와 한 변의 상한이다. 반지름이 0이거나 원뿔이 아주 좁아도 행렬이 유한하다.
TEST(BakeDepthMap_SizeStaysInRange) {
    DepthScene scene;
    BakeLight& light = scene.AddLight(BakeLightType::Point);
    light.attenuationRadius = 1.0e6f;
    CHECK(scene.Size() == (BakeTexelRect{0, 0, 4096, 4096}));

    light.type = BakeLightType::Directional;
    // 폭 1,000,000 cm × 100 cm면 100,000 × 10칸이라 전체 상한 안이지만 한 변을 자른다.
    scene.AddImportance(Vec3d(), Vec3d(500000.0, 50.0, 50.0));
    CHECK(scene.Size() == (BakeTexelRect{0, 0, BakeMaxDepthMapSide, 10}));
    // 200,000 × 1,000칸은 비율을 지키며 줄인 뒤 한 변을 자른다.
    scene.AddImportance(Vec3d(), Vec3d(1000000.0, 5000.0, 50.0));
    const BakeTexelRect reduced = scene.Size();
    CHECK(reduced.width == BakeMaxDepthMapSide);
    CHECK(reduced.height == 289);
    CHECK(reduced.TexelCount() <= BakeMaxDepthMapTexels);

    const BakeLightType types[] = {BakeLightType::Point, BakeLightType::Spot};
    for (const BakeLightType type : types) {
        light.type = type;
        light.attenuationRadius = 0.0f;
        light.outerConeAngle = 0.0f;
        REQUIRE(scene.Bake());
        CHECK(scene.Data().worldToLight.IsFinite());
        CHECK(scene.Data().unit.rect.width == BakeMinDepthMapSide);
    }
}

// 한면 표면은 앞면이 빛을 볼 때만 막는다. 광선이 광원에서 나가므로 판정이 뒤집힌다.
TEST(BakeDepthMap_BackfacesDoNotBlock) {
    DepthScene scene;
    BakeLight& light = scene.AddLight(BakeLightType::Directional);
    light.direction = Vec3::UnitZ();
    scene.AddImportance(Vec3d(0.0, 0.0, -50.0), Vec3d(50.0, 50.0, 150.0));
    REQUIRE(scene.Bake());
    for (const uint16 depth : scene.Data().depths) {
        CHECK(Float16{depth}.ToFloat() == 1.0f);
    }
}

TEST(BakeDepthMapUnitFile_RoundTripAndDamage) {
    DepthScene scene;
    BakeLight& light = scene.AddLight(BakeLightType::Spot);
    light.attenuationRadius = 80.0f;
    REQUIRE(scene.Bake());
    const BakeDepthMapUnitData& data = scene.Data();
    BakeUnitFileHeader header;
    header.sceneRevision.bytes[3] = 9;
    header.backendVersion = 2;
    header.unit = data.unit;
    header.targetSamples = 1;
    Array<uint8> bytes(scene.Memory());
    auto written = WriteBakeDepthMapUnitFile(header, data, bytes);
    REQUIRE(written);
    CHECK(bytes.Size() <= MaxBakeUnitFileBytes(header, 1));
    const auto holds = [&](const BakeDepthMapUnitFile& file) noexcept {
        return file.header.FindMismatch(header) == BakeUnitFileField::None &&
               file.data.unit == data.unit && file.data.depths.Size() == data.depths.Size() &&
               platform::MemoryCompare(file.data.worldToLight.m, data.worldToLight.m,
                                       sizeof(data.worldToLight.m)) == 0 &&
               platform::MemoryCompare(file.data.depths.Data(), data.depths.Data(),
                                       data.depths.Size() * sizeof(uint16)) == 0;
    };
    auto file = ReadBakeDepthMapUnitFile(bytes.View(), scene.Memory());
    REQUIRE(file);
    CHECK(holds(file.Value()));
    CHECK(file.Value().hash == written.Value());
    for (usize index = 0; index < bytes.Size(); ++index) {
        bytes[index] ^= 0x10;
        auto read = ReadBakeDepthMapUnitFile(bytes.View(), scene.Memory());
        CHECK((!read || holds(read.Value())));
        bytes[index] ^= 0x10;
    }

    for (usize size = 0; size < bytes.Size(); ++size) {
        CHECK(!ReadBakeDepthMapUnitFile(bytes.View().Slice(0, size), scene.Memory()));
    }

    // 다른 단위, 1보다 큰 깊이, 유한하지 않은 행렬은 쓰지 않는다.
    Array<uint8> rejected(scene.Memory());
    const auto errorOf = [&](const BakeUnitFileHeader& other,
                             const BakeDepthMapUnitData& value) noexcept {
        auto result = WriteBakeDepthMapUnitFile(other, value, rejected);
        return result ? ErrorCode::None : result.Error();
    };
    BakeUnitFileHeader wrong = header;
    wrong.unit.light = 1;
    CHECK(errorOf(wrong, data) == ErrorCode::InvalidArgument);
    wrong = header;
    wrong.targetSamples = 2;
    CHECK(errorOf(wrong, data) == ErrorCode::InvalidArgument);
    BakeDepthMapUnitData changed(scene.Memory());
    changed.unit = data.unit;
    changed.worldToLight = data.worldToLight;
    REQUIRE(changed.depths.TryAppend(data.depths.View()));
    CHECK(errorOf(header, changed) == ErrorCode::None);
    changed.depths[0] = Float16::FromFloat(1.5f).bits;
    CHECK(errorOf(header, changed) == ErrorCode::InvalidArgument);
    changed.depths[0] = 0;
    changed.worldToLight.m[5] = platform::PlatformMath::Infinity<double>();
    CHECK(errorOf(header, changed) == ErrorCode::InvalidArgument);
}

} // namespace rocks::ignis::test::bake_depth_map_tests_file
