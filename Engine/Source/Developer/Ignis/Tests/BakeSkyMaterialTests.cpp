// 하늘 용도의 머티리얼 평가 시험이다(Docs/Design/Ignis 14.14.3–14.14.5·14.14.9절 — CPU 단독): 점
// 묶음이 격자와 같은 값, 문맥 값의 하늘 규칙, sky light 카메라의 위치·화면·변환 값, 광원과 대기
// 값, 앞뒤와 반사 벡터, 발광 자르기.
#include "../Private/Material/BakeMaterialEvalCommon.h"
#include "../Private/Material/BakeSkyEmission.h"
#include "../Private/Material/BakeSkySupply.h"
#include "BakeMaterialEvalFixture.h"
#include "BakeMaterialSupplyFixture.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Texture/BakeCube.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <Platform/PlatformMath.h>

#include <stdio.h>

using namespace rocks;
namespace bake_sky_material_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_material_test;
using namespace rocks::material;

namespace {

constexpr Vec3d Camera(10.0, -20.0, 30.0);
constexpr double NearPlane = 50.0;
constexpr float UnitTolerance = 1.0e-6f;
constexpr double DoubleTolerance = 1.0e-9;

bool IsInvalidArgument(const Result<void>& result) noexcept {
    return !result && result.Error() == ErrorCode::InvalidArgument;
}

bool Near(const Vec3d& value, const Vec3d& expected, double tolerance) noexcept {
    const Vec3d difference = value - expected;
    return difference.x * difference.x + difference.y * difference.y +
               difference.z * difference.z <=
           tolerance * tolerance;
}

// 인자를 알아볼 수 있는 값으로 돌려주는 대기다.
class EchoAtmosphere final : public BakeSkyAtmosphere {
public:
    BakeSkyLights lights;

    EchoAtmosphere() noexcept {
        lights.mainDirection = Vec3d(0.0, 0.6, 0.8);
        lights.mainIlluminance = Vec3d(4.0, 5.0, 6.0);
        lights.directions[0] = Vec3d(0.6, 0.0, 0.8);
        lights.directions[1] = Vec3d(0.0, -0.6, 0.8);
        lights.groundIlluminance[0] = Vec3d(1.0, 2.0, 3.0);
        lights.groundIlluminance[1] = Vec3d(7.0, 8.0, 9.0);
        lights.distantLight = Vec3d(0.25, 0.5, 0.75);
    }

    const BakeSkyLights& Lights() const noexcept override {
        return lights;
    }

    Vec3d ViewLuminance(const Vec3d& direction) const noexcept override {
        return direction * 2.0;
    }

    Vec3d LightIlluminance(const Vec3d& translatedCm, uint32 light) const noexcept override {
        return translatedCm * (light + 1.0);
    }

    Vec4d AerialPerspective(const Vec3d& translatedCm, const Vec2d& ndc) const noexcept override {
        return Vec4d(translatedCm.x, ndc.x, ndc.y, translatedCm.z);
    }
};

// 칸마다 삼각형, 앞뒤, 무게중심, 화면 자리가 다른 점들이다.
struct SkySupplyFixture : SupplyFixture {
    explicit SkySupplyFixture(BakeMaterialUse use = BakeMaterialUse::Sky,
                              bool isStaticSky = true) noexcept {
        CHECK(table.Build(use, isStaticSky).IsOk());
        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            points[lane].triangle = lane % 2;
            points[lane].isFront = lane % 3 != 0;
            points[lane].position = Vec2d(0.5 * lane, SupplyGridSide - 0.25 * lane);
            barycentrics[lane * 2] = static_cast<float>(lane % 8) / 16.0f;
            barycentrics[lane * 2 + 1] = static_cast<float>(lane / 8) / 32.0f;
        }
    }

    BakeSkySupply Supply(bool isTwoSided = false) const noexcept {
        BakeSkySupply supply(table, values, mesh, instance, view, isTwoSided);
        supply.SetCamera(camera, atmosphere);
        CHECK(supply.SetPoints(points).IsOk());
        return supply;
    }

    BakeMaterialBatch Points(uint32 corner = NoBakeMaterialCorner,
                             uint32 lanes = BakeMaterialLanes) const noexcept {
        BakeMaterialBatch batch;
        batch.kind = BakeMaterialBatchKind::Point;
        batch.laneCount = lanes;
        batch.barycentrics = barycentrics;
        batch.corner = corner;
        return batch;
    }

    // 마지막 Call의 벡터다(Double이면 합친 값).
    Vec3d Vector(uint32 lane) const noexcept {
        return width == 6 ? Vec3d(DoubleValue(lane, 0), DoubleValue(lane, 1), DoubleValue(lane, 2))
                          : Vec3d(Value(lane, 0), Value(lane, 1), Value(lane, 2));
    }

    Vec3d WorldOfVertex(uint32 vertex) const noexcept {
        return instance.localToWorld.TransformPoint(Vec3d(positions[vertex]));
    }

    // lane의 점의 world 위치다.
    Vec3d WorldOf(uint32 lane) const noexcept {
        const uint32 first = points[lane].triangle * BakeMaterialCorners;
        const Vec3d corner = WorldOfVertex(indices[first]);
        return corner +
               (WorldOfVertex(indices[first + 1]) - corner) *
                   static_cast<double>(barycentrics[lane * 2]) +
               (WorldOfVertex(indices[first + 2]) - corner) *
                   static_cast<double>(barycentrics[lane * 2 + 1]);
    }

    void SetFace(uint32 face) noexcept {
        camera = MakeBakeSkyCamera(Camera, face, NearPlane);
    }

    BakeSupplyPoint points[BakeMaterialLanes];
    BakeSkyCamera camera = MakeBakeSkyCamera(Camera, 0, NearPlane);
    EchoAtmosphere atmosphere;
};

// name을 모든 칸에서 읽어 expected(칸)와 견준다.
template <typename Expected>
bool AllNear(SkySupplyFixture& f, StringView name, double tolerance, Expected expected,
             bool narrow = false) noexcept {
    BakeSkySupply supply = f.Supply();
    if (!f.Call(supply, name, f.Points(), narrow)) {
        printf("  %.*s failed\n", static_cast<int>(name.ByteCount()), name.Data());
        return false;
    }

    for (uint32 lane = 0; lane < (narrow ? 1 : BakeMaterialLanes); ++lane) {
        if (!Near(f.Vector(lane), expected(lane), tolerance)) {
            printf("  %.*s lane %u: %f %f %f\n", static_cast<int>(name.ByteCount()), name.Data(),
                   lane, f.Vector(lane).x, f.Vector(lane).y, f.Vector(lane).z);
            return false;
        }
    }

    return true;
}

} // namespace

// 점 묶음: 같은 삼각형·무게중심·자리의 격자 묶음과 모든 인자 없는 값이 같은 bit다. 정점 단계도
// 같다(화면 자리는 다르다 — 꼭짓점의 자리는 라이트맵 UV가 아니다).
TEST(BakeSkyMaterial_PointsMatchGrid) {
    SkySupplyFixture f(BakeMaterialUse::Surface);
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        const uint32 quad = lane / BakeMaterialGridSide / 2 * BakeMaterialQuadSide +
                            lane % BakeMaterialGridSide / 2;
        f.points[lane].triangle = f.quads[quad].triangle;
        f.points[lane].position =
            Vec2d(f.quads[quad].texelX + lane % 2 + 0.5,
                  f.quads[quad].texelY + lane / BakeMaterialGridSide % 2 + 0.5);
    }

    BakeMaterialSupply grid = f.InstanceSupply();
    REQUIRE(grid.SetPlace(f.GridPlace()).IsOk());
    BakeMaterialSupply points = f.InstanceSupply();
    BakeSupplyPlace place;
    place.points = f.points;
    REQUIRE(points.SetPlace(place).IsOk());
    const Span<const MaterialContextValue> values = MaterialContextValues();
    uint32 compared = 0;
    for (usize index = 0; index < values.Size(); ++index) {
        const BakeContextRule& rule = f.table.Rule(index);
        IrType type;
        if (values[index].argumentCount > 0 || rule.source == BakeContextSource::Unsupported ||
            rule.source == BakeContextSource::Evaluator ||
            !MaterialContextValueIrType(values[index], type) || EvalWidth(type) > MaxSupplyWords) {
            continue;
        }

        for (const uint32 corner : {0u, 1u, 2u, NoBakeMaterialCorner}) {
            if (corner != NoBakeMaterialCorner && rule.source == BakeContextSource::View) {
                continue;
            }

            uint32 expected[BakeMaterialLanes * MaxSupplyWords];
            REQUIRE(f.Call(grid, values[index].name, f.Grid(corner)).IsOk());
            platform::MemoryCopy(expected, f.words, sizeof(expected));
            REQUIRE(f.Call(points, values[index].name, f.Points(corner)).IsOk());
            const bool isSame =
                platform::MemoryCompare(expected, f.words,
                                        BakeMaterialLanes * f.width * sizeof(uint32)) == 0;
            CHECK(isSame);
            if (!isSame) {
                printf("  %.*s corner %u\n", static_cast<int>(values[index].name.ByteCount()),
                       values[index].name.Data(), corner);
            }

            ++compared;
        }
    }

    CHECK(compared > 0);
}

// 점 자리의 계약: 없는 삼각형, 두 종류의 자리, 칸보다 적은 점, 무게중심 없음은 거부한다.
TEST(BakeSkyMaterial_PointContract) {
    SkySupplyFixture f;
    BakeSkySupply supply(f.table, f.values, f.mesh, f.instance, f.view, false);
    // 카메라가 없다.
    REQUIRE(supply.SetPoints(f.points).IsOk());
    CHECK(IsInvalidArgument(f.Call(supply, "PixelDepth", f.Points())));
    supply.SetCamera(f.camera, f.atmosphere);
    CHECK(f.Call(supply, "PixelDepth", f.Points()).IsOk());
    CHECK(IsInvalidArgument(f.Call(supply, "PixelDepth", f.Grid())));
    CHECK(IsInvalidArgument(f.Call(supply, "PixelDepth", f.Points(), true)));
    BakeMaterialBatch bare = f.Points();
    bare.barycentrics = nullptr;
    CHECK(IsInvalidArgument(f.Call(supply, "PixelDepth", bare)));
    CHECK(IsInvalidArgument(f.Call(supply, "WorldPosition", bare)));

    constexpr uint32 Few = 5;
    REQUIRE(supply.SetPoints(Span<const BakeSupplyPoint>(f.points, Few)).IsOk());
    CHECK(f.Call(supply, "PixelDepth", f.Points(NoBakeMaterialCorner, Few)).IsOk());
    CHECK(IsInvalidArgument(f.Call(supply, "PixelDepth", f.Points(NoBakeMaterialCorner, Few + 1))));
    CHECK(IsInvalidArgument(
        f.Call(supply, "WorldPosition", f.Points(NoBakeMaterialCorner, Few + 1))));

    f.points[1].triangle = SupplyIndices / BakeMaterialCorners;
    CHECK(IsInvalidArgument(supply.SetPoints(f.points)));
    f.points[1].triangle = 0;
    BakeMaterialSupply surface = f.InstanceSupply();
    BakeSupplyPlace place = f.GridPlace();
    place.points = f.points;
    CHECK(IsInvalidArgument(surface.SetPlace(place)));
}

// 평가기: 점 묶음의 정점 단계와 보간은 격자와 같고, 미분은 0이다. 칸이 적은 묶음도 같다.
TEST(BakeSkyMaterial_PointEvaluator) {
    EvalFixture f;
    // 꼭짓점 0·1·2와 꼭짓점 없음의 값이다.
    constexpr float Corners[CornerSlots] = {1.0f, 5.0f, 2.0f, 100.0f};
    uint32 uvs[CornerSlots * 2] = {};
    for (uint32 slot = 0; slot < CornerSlots; ++slot) {
        uvs[slot * 2] = Bits(Corners[slot]);
        uvs[slot * 2 + 1] = Bits(-Corners[slot]);
    }

    f.inputs.Set("TexCoord", uvs, 2, 1, true);
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        f.barycentrics[lane * 2] = static_cast<float>(lane % 8) / 16.0f;
        f.barycentrics[lane * 2 + 1] = static_cast<float>(lane / 8) / 32.0f;
    }

    const IrValueId uv = f.TexCoord(f.UInt(0));
    f.Extra(IrEntry::Vertex, "CustomizedUv0", f.Binary(IrOp::Multiply, uv, uv));
    const IrValueId outputs[] = {uv, f.Unary(IrOp::Ddx, uv), f.Unary(IrOp::Ddy, uv)};
    REQUIRE(f.Build(outputs));
    REQUIRE(f.Run(BakeMaterialLanes).IsOk());
    float expected[BakeMaterialLanes] = {};
    float gridDerivative = 0.0f;
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        expected[lane] = f.Value(0, lane);
        gridDerivative += f.Value(1, lane);
    }

    CHECK(gridDerivative != 0.0f);
    for (const uint32 lanes : {BakeMaterialLanes, 5u}) {
        REQUIRE(f.Run(lanes, BakeMaterialBatchKind::Point).IsOk());
        for (uint32 lane = 0; lane < lanes; ++lane) {
            CHECK(Same(f.Value(0, lane), expected[lane]));
            CHECK((f.Value(1, lane) == 0.0f && f.Value(2, lane, 1) == 0.0f));
        }
    }

    CHECK(IsInvalidArgument(f.Run(5, BakeMaterialBatchKind::Point, false)));
}

// 하늘 규칙 테이블: 하늘 출처의 수, 정확한 값과 근사, 시간은 Static sky light에서만 정확하다.
TEST(BakeSkyMaterial_RuleTable) {
    SystemAllocator allocator;
    BakeContextTable table(allocator);
    REQUIRE(table.Build(BakeMaterialUse::Sky, true).IsOk());
    REQUIRE(table.Use() == BakeMaterialUse::Sky);
    BakeContextTable moving(allocator);
    REQUIRE(moving.Build(BakeMaterialUse::Sky, false).IsOk());
    const auto statusOf = [](const BakeContextTable& from, StringView name) noexcept {
        return from.Rule(ContextIndex(name)).status;
    };
    uint32 skyValues = 0;
    uint32 differing = 0;
    for (usize index = 0; index < table.Size(); ++index) {
        const BakeContextRule& rule = table.Rule(index);
        skyValues += rule.source == BakeContextSource::Sky ? 1 : 0;
        CHECK((rule.source == BakeContextSource::Unsupported) ==
              (rule.status == BakeMaterialStatus::Unsupported));
        CHECK((rule.source != BakeContextSource::Sky ||
               (rule.status == BakeMaterialStatus::Exact && rule.field != BakeContextField::None)));
        CHECK(rule.source == moving.Rule(index).source);
        differing += rule.status != moving.Rule(index).status ? 1 : 0;
    }

    // 이름이 문맥 값 테이블에 없으면 이 수가 준다.
    CHECK(skyValues == 43);
    CHECK(differing == 3);
    for (const StringView time :
         {StringView("Time"), StringView("RealTime"), StringView("DeltaTime")}) {
        CHECK(statusOf(table, time) == BakeMaterialStatus::Exact);
        CHECK(statusOf(moving, time) == BakeMaterialStatus::Approximate);
    }

    for (const StringView exact :
         {StringView("ViewSize"), StringView("SceneTexelSize"), StringView("ViewFieldOfView"),
          StringView("ReflectionCapturePass"), StringView("LightBakePass"),
          StringView("IsOrthographic"), StringView("ReflectionVector"),
          StringView("SkyAtmosphereLightDiskLuminance"), StringView("WorldPosition")}) {
        CHECK(statusOf(table, exact) == BakeMaterialStatus::Exact);
    }

    CHECK(statusOf(table, "SkyLightEnvironmentSample") == BakeMaterialStatus::Approximate);
    CHECK(table.Rule(ContextIndex("ReflectionVector")).source == BakeContextSource::Evaluator);
}

// 위치와 카메라: world는 그대로, translated는 sky light를 뺀 값, 시선은 점에서 sky light 쪽이다.
TEST(BakeSkyMaterial_Positions) {
    SkySupplyFixture f;
    constexpr double PositionTolerance = 1.0e-3;
    CHECK(AllNear(f, "WorldPosition", PositionTolerance,
                  [&f](uint32 lane) noexcept { return f.WorldOf(lane); }));
    CHECK(AllNear(f, "TranslatedWorldPosition", PositionTolerance,
                  [&f](uint32 lane) noexcept { return f.WorldOf(lane) - Camera; }));
    CHECK(AllNear(f, "CameraVector", UnitTolerance, [&f](uint32 lane) noexcept {
        return (Camera - f.WorldOf(lane)).NormalizedOr(Vec3d());
    }));
    CHECK(AllNear(
        f, "CameraPosition", DoubleTolerance, [](uint32) noexcept { return Camera; }, true));
    CHECK(AllNear(
        f, "WorldViewOrigin", DoubleTolerance, [](uint32) noexcept { return Camera; }, true));
    CHECK(AllNear(
        f, "PreViewTranslation", DoubleTolerance, [](uint32) noexcept { return -Camera; }, true));
    CHECK(AllNear(
        f, "ActorTranslatedPosition", UnitTolerance,
        [&f](uint32) noexcept { return f.instance.actorPosition - Camera; }, true));
    CHECK(AllNear(
        f, "ObjectTranslatedPosition", PositionTolerance,
        [&f](uint32) noexcept {
            return f.instance.localToWorld.TransformPoint(f.instance.boundsCenter) - Camera;
        },
        true));
}

// 인자를 받는 공간 변환이다. 왕복하면 처음 값이고, 앞 방향은 view의 z다.
TEST(BakeSkyMaterial_Transforms) {
    SkySupplyFixture f;
    f.SetFace(3);
    BakeSkySupply supply = f.Supply();
    const BakeMaterialBatch batch = f.Points();
    const auto map = [&](StringView name, const Vec3d& input) noexcept {
        const float values[] = {static_cast<float>(input.x), static_cast<float>(input.y),
                                static_cast<float>(input.z)};
        f.SetFloatArgument(0, values);
        CHECK(f.Call(supply, name, batch, true).IsOk());
        return f.Vector(0);
    };
    const Vec3d local(3.0, -4.0, 5.0);
    const Vec3d translated = f.instance.localToWorld.TransformPoint(local) - Camera;
    constexpr double PositionTolerance = 1.0e-3;
    CHECK(
        Near(map("TransformLocalPositionToTranslatedWorld", local), translated, PositionTolerance));
    CHECK(Near(map("TransformInstancePositionToTranslatedWorld", local), translated,
               PositionTolerance));
    CHECK(
        Near(map("TransformTranslatedWorldPositionToLocal", translated), local, PositionTolerance));
    CHECK(Near(map("TransformTranslatedWorldPositionToInstance", translated), local,
               PositionTolerance));

    const Vec3d view(1.0, 2.0, 3.0);
    const Vec3d world = f.camera.FromView(view);
    CHECK(Near(f.camera.ToView(world), view, DoubleTolerance));
    for (const StringView name : {StringView("TransformTranslatedWorldPositionToView"),
                                  StringView("TransformTranslatedWorldVectorToView"),
                                  StringView("TransformTranslatedWorldPositionToCamera"),
                                  StringView("TransformTranslatedWorldVectorToCamera")}) {
        CHECK(Near(map(name, world), view, UnitTolerance));
        CHECK(Near(map(name, f.camera.forward), Vec3d::UnitZ(), UnitTolerance));
    }

    for (const StringView name : {StringView("TransformViewPositionToTranslatedWorld"),
                                  StringView("TransformViewVectorToTranslatedWorld"),
                                  StringView("TransformCameraPositionToTranslatedWorld"),
                                  StringView("TransformCameraVectorToTranslatedWorld")}) {
        CHECK(Near(map(name, view), world, UnitTolerance));
    }

    // 행렬도 같은 변환이다(행 벡터).
    const auto matrix = [&](StringView name, const Vec3d& input) noexcept {
        CHECK(f.Call(supply, name, batch, true).IsOk());
        const double row[] = {input.x, input.y, input.z, 1.0};
        double out[3] = {};
        for (uint32 column = 0; column < 3; ++column) {
            for (uint32 index = 0; index < 4; ++index) {
                out[column] += row[index] * static_cast<double>(f.Value(0, index * 4 + column));
            }
        }

        return Vec3d(out[0], out[1], out[2]);
    };
    f.argumentCount = 0;
    CHECK(Near(matrix("TranslatedWorldToView", world), view, UnitTolerance));
    CHECK(Near(matrix("TranslatedWorldToCameraView", world), view, UnitTolerance));
    CHECK(Near(matrix("ViewToTranslatedWorld", view), world, UnitTolerance));
    CHECK(Near(matrix("CameraViewToTranslatedWorld", view), world, UnitTolerance));

    // −카메라를 주기로 나눈 나머지다: (−10, 20, −30) mod 16.
    CHECK(Near(map("PeriodicWorldOrigin", Vec3d(16.0, 16.0, 16.0)), Vec3d(6.0, 4.0, 2.0),
               UnitTolerance));
    CHECK(Near(map("PeriodicWorldOriginPow2", Vec3d(16.0, 16.0, 16.0)), Vec3d(6.0, 4.0, 2.0),
               UnitTolerance));
}

// 화면 값: 여섯 면에서 texel 자리와 그 방향의 점이 맞고, 꼭짓점은 투영한 자리다.
TEST(BakeSkyMaterial_Screen) {
    SkySupplyFixture f;
    f.instance.localToWorld = Mat4d::Identity();
    f.instance.worldToLocal = Mat4d::Identity();
    f.instance.determinantSign = 1.0f;
    // 꼭짓점의 화면 좌표(−1–1, 아래가 +)와 깊이다.
    constexpr double Corners[BakeMaterialCorners][3] = {
        {-0.5, -0.25, 100.0}, {0.75, 0.0, 200.0}, {0.25, 0.5, 400.0}};
    constexpr double Side = SupplyGridSide;
    constexpr double ScreenTolerance = 1.0e-3;
    for (uint32 face = 0; face < bake_texture::BakeCubeFaces; ++face) {
        f.SetFace(face);
        for (uint32 corner = 0; corner < BakeMaterialCorners; ++corner) {
            f.positions[corner] = Vec3(Camera + bake_texture::BakeCubeDirection(
                                                    face, Corners[corner][0], Corners[corner][1]) *
                                                    Corners[corner][2]);
        }

        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            f.points[lane].triangle = 0;
            const Vec3d view = f.camera.ToView(f.WorldOf(lane) - Camera);
            f.points[lane].position =
                Vec2d((view.x / view.z * 0.5 + 0.5) * Side, (view.y / view.z * -0.5 + 0.5) * Side);
        }

        BakeSkySupply supply = f.Supply();
        for (const uint32 corner : {0u, 1u, 2u, NoBakeMaterialCorner}) {
            const auto call = [&](StringView name) noexcept {
                return f.Call(supply, name, f.Points(corner)).IsOk();
            };
            const auto screenOf = [&](uint32 lane) noexcept {
                if (corner < BakeMaterialCorners) {
                    return Vec3d(Corners[corner][0], Corners[corner][1], Corners[corner][2]);
                }

                const Vec3d view = f.camera.ToView(f.WorldOf(lane) - Camera);
                return Vec3d(view.x / view.z, -view.y / view.z, view.z);
            };
            const auto near = [&](uint32 lane, uint32 component, double expected) noexcept {
                return math::Abs(static_cast<double>(f.Value(lane, component)) - expected) <=
                       ScreenTolerance * math::Max(1.0, math::Abs(expected));
            };
            REQUIRE(call("PixelDepth"));
            for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
                CHECK(near(lane, 0, screenOf(lane).z));
            }

            REQUIRE(call("ViewportUv"));
            for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
                const Vec3d screen = screenOf(lane);
                CHECK((near(lane, 0, screen.x * 0.5 + 0.5) && near(lane, 1, screen.y * 0.5 + 0.5)));
            }

            REQUIRE(call("PixelPosition"));
            for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
                const Vec3d screen = screenOf(lane);
                CHECK((near(lane, 0, (screen.x * 0.5 + 0.5) * Side) &&
                       near(lane, 1, (screen.y * 0.5 + 0.5) * Side)));
            }

            REQUIRE(call("SvPosition"));
            for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
                const Vec3d screen = screenOf(lane);
                CHECK((near(lane, 0, (screen.x * 0.5 + 0.5) * Side) &&
                       near(lane, 2, NearPlane / screen.z) && near(lane, 3, screen.z)));
            }

            REQUIRE(call("ScreenPosition"));
            for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
                const Vec3d screen = screenOf(lane);
                CHECK((near(lane, 0, screen.x * screen.z) && near(lane, 1, -screen.y * screen.z) &&
                       near(lane, 2, NearPlane) && near(lane, 3, screen.z)));
            }
        }
    }

    BakeSkySupply supply = f.Supply();
    REQUIRE(f.Call(supply, "ViewSize", f.Points(), true).IsOk());
    CHECK((f.Value(0, 0) == SupplyGridSide && f.Value(0, 1) == SupplyGridSide));
    REQUIRE(f.Call(supply, "NearPlane", f.Points(), true).IsOk());
    CHECK(f.Value(0) == static_cast<float>(NearPlane));
    REQUIRE(f.Call(supply, "ReflectionCapturePass", f.Points(), true).IsOk());
    CHECK(f.words[0] == 1);
    REQUIRE(f.Call(supply, "LightBakePass", f.Points(), true).IsOk());
    CHECK(f.words[0] == 0);
}

// 깊이가 0인 꼭짓점의 화면 값은 0이다(유한하다).
TEST(BakeSkyMaterial_ScreenAtCamera) {
    SkySupplyFixture f;
    f.instance.localToWorld = Mat4d::Identity();
    f.positions[0] = Vec3(Camera);
    BakeSkySupply supply = f.Supply();
    REQUIRE(f.Call(supply, "ViewportUv", f.Points(0)).IsOk());
    CHECK((f.Value(0, 0) == 0.5f && f.Value(0, 1) == 0.5f));
    REQUIRE(f.Call(supply, "SvPosition", f.Points(0)).IsOk());
    CHECK((f.Value(0, 2) == 0.0f && f.Value(0, 3) == 0.0f));
}

// 광원과 대기 값: 번호와 위치 인자의 두 공간(Double은 world, Float은 translated world), 화면 자리.
TEST(BakeSkyMaterial_Atmosphere) {
    SkySupplyFixture f;
    const BakeSkyLights& lights = f.atmosphere.lights;
    const auto shared = [&f](StringView name, const Vec3d& expected) noexcept {
        return AllNear(
            f, name, UnitTolerance, [&expected](uint32) noexcept { return expected; }, true);
    };
    CHECK(shared("MainDirectionalLightDirection", lights.mainDirection));
    CHECK(shared("MainDirectionalLightIlluminance", lights.mainIlluminance));
    CHECK(shared("AtmosphericLightVector", lights.directions[0]));
    CHECK(shared("AtmosphericLightColor", lights.groundIlluminance[0]));
    CHECK(shared("SkyAtmosphereDistantLightScatteredLuminance", lights.distantLight));

    BakeSkySupply supply = f.Supply();
    const BakeMaterialBatch batch = f.Points();
    const Vec3d world(110.0, 80.0, -70.0);
    const Vec3d translated = world - Camera;
    const float translatedWords[] = {static_cast<float>(translated.x),
                                     static_cast<float>(translated.y),
                                     static_cast<float>(translated.z)};
    for (uint32 light = 0; light < render::RenderAtmosphereLightCount; ++light) {
        f.argumentCount = 0;
        f.SetUIntArgument(0, light);
        REQUIRE(f.Call(supply, "SkyAtmosphereLightDirection", batch, true).IsOk());
        CHECK(Near(f.Vector(0), lights.directions[light], UnitTolerance));
        REQUIRE(f.Call(supply, "SkyAtmosphereLightIlluminanceOnGround", batch, true).IsOk());
        CHECK(Near(f.Vector(0), lights.groundIlluminance[light], UnitTolerance));
        f.SetUIntArgument(1, light);
        f.SetDoubleArgument(0, world);
        f.argumentCount = 2;
        REQUIRE(f.Call(supply, "SkyAtmosphereLightIlluminance", batch, true).IsOk());
        CHECK(Near(f.Vector(0), translated * (light + 1.0), UnitTolerance));
        f.SetFloatArgument(0, translatedWords);
        f.argumentCount = 2;
        REQUIRE(f.Call(supply, "SkyAtmosphereLightIlluminance", batch, true).IsOk());
        CHECK(Near(f.Vector(0), translated * (light + 1.0), UnitTolerance));
    }

    // 광원 번호가 범위 밖이다.
    f.SetUIntArgument(0, render::RenderAtmosphereLightCount);
    CHECK(!f.Call(supply, "SkyAtmosphereLightDirection", batch, true).IsOk());

    f.SetFloatArgument(0, translatedWords);
    REQUIRE(f.Call(supply, "SkyAtmosphereViewLuminance", batch, true).IsOk());
    CHECK(Near(f.Vector(0), translated * 2.0, UnitTolerance));

    // 공중 원근은 위치 인자가 하나여도 칸의 화면 자리마다 다르다.
    for (const bool isWorld : {true, false}) {
        if (isWorld) {
            f.SetDoubleArgument(0, world);
        } else {
            f.SetFloatArgument(0, translatedWords);
        }

        REQUIRE(f.Call(supply, "SkyAtmosphereAerialPerspective", batch).IsOk());
        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            const Vec2d position = f.points[lane].position;
            const float expected[] = {static_cast<float>(translated.x),
                                      static_cast<float>(position.x * 2.0 / SupplyGridSide - 1.0),
                                      static_cast<float>(1.0 - position.y * 2.0 / SupplyGridSide),
                                      static_cast<float>(translated.z)};
            CHECK(f.Matches(lane, expected, UnitTolerance));
        }
    }
}

// TwoSidedSign은 양면 재질의 뒷면에서만 −1이다.
TEST(BakeSkyMaterial_TwoSidedSign) {
    SkySupplyFixture f;
    for (const bool isTwoSided : {false, true}) {
        BakeSkySupply supply = f.Supply(isTwoSided);
        REQUIRE(f.Call(supply, "TwoSidedSign", f.Points()).IsOk());
        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            CHECK(f.Value(lane) == (isTwoSided && !f.points[lane].isFront ? -1.0f : 1.0f));
        }
    }
}

namespace {

// 하늘 용도로 만든 모듈과 그 공급이다. Emissive에 value를 잇는다.
struct EmissionFixture {
    SkySupplyFixture supply;
    EvalFixture eval;
    BakeSkyProgram program;
    Vec3d out[BakeMaterialLanes];

    EmissionFixture() noexcept {
        CHECK(eval.table.Build(BakeMaterialUse::Sky, true).IsOk());
    }

    IrValueId Pixel(StringView name, uint8 components) noexcept {
        return eval.Input(name, IrFloat(components), IrFrequency::Pixel);
    }

    Result<void> Run(IrValueId emissive, bool isTwoSided = false,
                     uint32 count = BakeMaterialLanes) noexcept {
        eval.Extra(IrEntry::Surface, "Emissive", emissive);
        if (!eval.BuildModule({})) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        supply.values.constants = Move(eval.constants);
        program.module = &eval.module;
        program.table = &eval.table;
        program.values = &supply.values;
        program.view = supply.view;
        MaterialTraitsDesc traits;
        traits.twoSided = isTwoSided;
        LinkBakeSkyProgram(program, traits);
        BakeSkyEmission emission(eval.allocator, program);
        if (auto prepared = emission.Prepare(); !prepared) {
            return prepared;
        }

        const BakeSkyEmissionInput input{
            .mesh = &supply.mesh,
            .instance = &supply.instance,
            .camera = &supply.camera,
            .atmosphere = &supply.atmosphere,
            .points = Span<const BakeSupplyPoint>(supply.points, count),
            .barycentrics =
                Span<const float>(supply.barycentrics, count * BakeMaterialBarycentrics)};
        return emission.Evaluate(input, Span<Vec3d>(out, count));
    }
};

} // namespace

// 반사 벡터: CameraVector를 대표 노멀로 반사한 것이다. 양면 재질의 뒷면은 노멀이 뒤집힌다.
TEST(BakeSkyMaterial_ReflectionVector) {
    for (const bool isTwoSided : {false, true}) {
        EmissionFixture f;
        // 음수 성분도 보이게 1을 더한다.
        const IrValueId one = f.eval.Take(f.eval.builder.Splat(f.eval.Float(1.0f), 3));
        const IrValueId reflection = f.Pixel("ReflectionVector", 3);
        REQUIRE(f.Run(f.eval.Binary(IrOp::Add, reflection, one), isTwoSided).IsOk());
        uint32 flipped = 0;
        for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
            const Vec3d camera = (Camera - f.supply.WorldOf(lane)).NormalizedOr(Vec3d());
            const Vec3d mirrored = f.out[lane] - Vec3d(1.0, 1.0, 1.0);
            CHECK(math::Abs(mirrored.Length() - 1.0) < 1.0e-5);
            // 두 벡터의 합은 노멀 방향이라 반사의 반사는 처음 벡터다.
            const Vec3d axis = (mirrored + camera).NormalizedOr(Vec3d());
            CHECK(Near(axis * (2.0 * Dot(axis, camera)) - camera, mirrored, 1.0e-5));
            flipped += f.supply.points[lane].isFront ? 0 : 1;
        }

        CHECK(flipped > 0);
    }

    // 접선 노멀 (0, 0, 1)의 삼각형 0 꼭짓점 0에서 노멀은 world z다. 뒷면이면 −z여도 반사는 같다.
    EmissionFixture f;
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        f.supply.barycentrics[lane * 2] = 0.0f;
        f.supply.barycentrics[lane * 2 + 1] = 0.0f;
    }

    // 노멀 × 4 + 반사 + 5다(음수가 없게 더한다).
    const auto splat = [&f](float value) noexcept {
        return f.eval.Take(f.eval.builder.Splat(f.eval.Float(value), 3));
    };
    const IrValueId scaled = f.eval.Binary(IrOp::Multiply, f.Pixel("PixelNormal", 3), splat(4.0f));
    const IrValueId sum = f.eval.Binary(IrOp::Add, f.Pixel("ReflectionVector", 3), scaled);
    REQUIRE(f.Run(f.eval.Binary(IrOp::Add, sum, splat(5.0f)), true).IsOk());
    for (uint32 lane = 0; lane < BakeMaterialLanes; ++lane) {
        const Vec3d camera = (Camera - f.supply.WorldOf(lane)).NormalizedOr(Vec3d());
        const double sign = f.supply.points[lane].isFront ? 1.0 : -1.0;
        const Vec3d expected =
            Vec3d(-camera.x, -camera.y, camera.z) + Vec3d(5.0, 5.0, 5.0 + 4.0 * sign);
        CHECK(Near(f.out[lane], expected, 1.0e-5));
    }
}

// 발광 자르기: NaN은 0, 음수는 0, 큰 값은 32256이다. 칸이 적은 묶음과 결과 없는 재질.
TEST(BakeSkyMaterial_Emission) {
    constexpr double MaxEmission = 32256.0;
    for (const uint32 count : {BakeMaterialLanes, 7u}) {
        EmissionFixture f;
        const IrValueId depth = f.Pixel("PixelDepth", 1);
        const IrValueId parts[] = {
            f.eval.Binary(IrOp::Multiply, depth, f.eval.Float(1.0e30f)),
            f.eval.Unary(IrOp::Sqrt, f.eval.Binary(IrOp::Subtract, f.eval.Float(-1.0f), depth)),
            f.eval.Binary(IrOp::Subtract, f.eval.Float(0.0f), depth)};
        REQUIRE(f.Run(f.eval.Take(f.eval.builder.Append(
                          f.eval.Take(f.eval.builder.Append(parts[0], parts[1])), parts[2])),
                      false, count)
                    .IsOk());
        for (uint32 lane = 0; lane < count; ++lane) {
            CHECK(f.supply.WorldOf(lane).x > Camera.x);
            CHECK(f.out[lane] == Vec3d(MaxEmission, 0.0, 0.0));
        }
    }

    EmissionFixture none;
    none.eval.Extra(IrEntry::Surface, "BaseColor", none.Pixel("CameraVector", 3));
    REQUIRE(none.eval.BuildModule({}));
    none.program.module = &none.eval.module;
    none.program.table = &none.eval.table;
    none.program.values = &none.supply.values;
    LinkBakeSkyProgram(none.program, MaterialTraitsDesc{});
    CHECK(none.program.emissive == NoIrValue);
    BakeSkyEmission emission(none.eval.allocator, none.program);
    REQUIRE(emission.Prepare().IsOk());
    BakeSkyEmissionInput input{.mesh = &none.supply.mesh,
                               .instance = &none.supply.instance,
                               .camera = &none.supply.camera,
                               .atmosphere = &none.supply.atmosphere,
                               .points = Span<const BakeSupplyPoint>(none.supply.points, 2),
                               .barycentrics = Span<const float>(none.supply.barycentrics, 4)};
    none.out[0] = Vec3d(9.0, 9.0, 9.0);
    REQUIRE(emission.Evaluate(input, Span<Vec3d>(none.out, 2)).IsOk());
    CHECK(none.out[0] == Vec3d());
    // 길이가 맞지 않는다.
    CHECK(IsInvalidArgument(emission.Evaluate(input, Span<Vec3d>(none.out, 3))));
    input.barycentrics = Span<const float>(none.supply.barycentrics, 3);
    CHECK(IsInvalidArgument(emission.Evaluate(input, Span<Vec3d>(none.out, 2))));
}

} // namespace bake_sky_material_tests_file
