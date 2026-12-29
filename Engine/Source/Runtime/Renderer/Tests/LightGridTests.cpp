#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Math/Vector4.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/LightGrid.h>
#include <Renderer/LightGridFeedback.h>
#include <Renderer/RectLightAtlas.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/SkyLight.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// RS1c1 시험이다(Docs/Design/Renderer 24.4절): Z 분포(UE CalculateGridZParams 식·왕복·퇴화 입력),
// 셀 bounds(셀 안 점 포함), 셀·광원 판정(구 경계 엄격, spot 원뿔 안·밖, 둔각), GPU 광원 데이터
// 묶기, view light grid 입력(순서·판정 데이터·먼 평면·셀 수·용량), CPU 참조 grid의 보수성(광원 구
// 안의 모든 표본 점이 자기 셀 목록에 광원을 갖는다), 렌더러 연결.
using namespace rocks;

namespace light_grid_tests_file {

using render::LightGridCellBounds;
using render::LightGridLayout;
using render::LightGridLight;
using render::LightGridSettings;
using render::RenderLightAdd;
using render::RenderLightDesc;
using render::RenderLightId;
using render::RenderLightKind;
using render::RenderLightTable;
using render::RenderView;
using render::SceneChangeList;
using render::ViewDesc;
using render::ViewId;
using render::ViewLightGrid;
using render::ViewLights;

constexpr double Tolerance = 1e-9;

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

RenderView MakeView(const Vec3d& location = Vec3d(), int32 width = 1920,
                    int32 height = 1080) noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(width, height);
    desc.bufferSize = IntVec2(width, height);
    desc.cameraLocation = location;
    return render::MakeRenderView(desc).Value();
}

RenderLightDesc PointLight(const Vec3d& position, double radius) noexcept {
    RenderLightDesc desc;
    desc.kind = RenderLightKind::Point;
    desc.position = position;
    desc.color = Vec3d(1.0, 2.0, 3.0);
    desc.attenuationRadius = radius;
    return desc;
}

RenderLightDesc SpotLight(const Vec3d& position, const Vec3d& facing, double radius,
                          double outerDegrees) noexcept {
    RenderLightDesc desc = PointLight(position, radius);
    desc.kind = RenderLightKind::Spot;
    desc.direction = -facing;
    desc.tangent = math::Abs(facing.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    desc.tangent =
        (desc.tangent - desc.direction * Dot(desc.tangent, desc.direction)).TryNormalize().Value();
    desc.cosOuterCone = static_cast<float>(math::Cos(math::DegreesToRadians(outerDegrees)));
    desc.invCosConeDifference = 10.0f;
    return desc;
}

LightGridLayout DefaultLayout(const RenderView& view, double farPlane) noexcept {
    LightGridLayout layout;
    layout.sizeX = (static_cast<uint32>(view.renderSize.x) + 63) / 64;
    layout.sizeY = (static_cast<uint32>(view.renderSize.y) + 63) / 64;
    layout.sizeZ = render::LightGridDefaultSizeZ;
    layout.pixelSize = render::LightGridDefaultPixelSize;
    layout.nearPlane = view.nearPlane;
    layout.zParams = render::CalculateLightGridZParams(view.nearPlane, farPlane, layout.sizeZ);
    return layout;
}

// 시험 1: Z 분포는 UE 식 그대로이고(단 수 인자 sizeZ − 1, near + 9.5), 단 깊이와 깊이의 단이
// 왕복한다. 0단은 near, sizeZ단은 2,000,000, near 앞은 0단, 아주 먼 깊이는 마지막 단이다.
TEST(LightGrid_ZParamsMatchUeAndRoundTrip) {
    constexpr double NearPlane = 10.0;
    constexpr double FarPlane = 1010.0;
    const render::LightGridZParams params =
        render::CalculateLightGridZParams(NearPlane, FarPlane, 32);
    const double n = NearPlane + 9.5;
    const double o =
        (FarPlane - n * platform::PlatformMath::Pow(2.0, 31.0 / 4.05)) / (FarPlane - n);
    CHECK(Near(params.o, o));
    CHECK(Near(params.b, (1.0 - o) / n));
    CHECK(params.s == 4.05);

    LightGridLayout layout;
    layout.sizeZ = 32;
    layout.nearPlane = NearPlane;
    layout.zParams = params;
    CHECK(render::LightGridSliceDepth(layout, 0) == NearPlane);
    CHECK(render::LightGridSliceDepth(layout, 32) == render::LightGridLastSliceDepth);
    for (uint32 slice = 1; slice < 31; ++slice) {
        const double depth = render::LightGridSliceDepth(layout, slice);
        CHECK(depth > render::LightGridSliceDepth(layout, slice - 1));
        // 단 경계 바로 안쪽은 그 단이다.
        CHECK(render::LightGridSliceFromDepth(layout, depth * (1.0 + 1e-9) + 1e-6) == slice);
    }

    // 단 31(마지막) 시작은 먼 평면이다(UE: 단 수 인자 31에서 slice 31 = FarPlane).
    CHECK(Near(render::LightGridSliceDepth(layout, 31), FarPlane, 1e-6));
    CHECK(render::LightGridSliceFromDepth(layout, 1.0) == 0);
    CHECK(render::LightGridSliceFromDepth(layout, -50.0) == 0);
    CHECK(render::LightGridSliceFromDepth(layout, 1.0e9) == 31);
}

// 시험 2: 셀 bounds는 그 셀 타일의 픽셀을 셀 깊이 범위에서 되돌린 view 공간 점을 모두 담는다.
TEST(LightGrid_CellBoundsContainTilePoints) {
    const RenderView view = MakeView();
    const LightGridLayout layout = DefaultLayout(view, 5000.0);
    const uint32 cells[][3] = {{0, 0, 0}, {14, 8, 5}, {29, 16, 20}, {7, 3, 31}};
    for (const auto& cell : cells) {
        const LightGridCellBounds bounds =
            render::ComputeLightGridCellBounds(view, layout, cell[0], cell[1], cell[2]);
        const double nearDepth = render::LightGridSliceDepth(layout, cell[2]);
        const double farDepth = cell[2] + 1 == layout.sizeZ
                                    ? 100000.0
                                    : render::LightGridSliceDepth(layout, cell[2] + 1);
        for (int corner = 0; corner < 4; ++corner) {
            // 타일 모서리 픽셀(타일이 화면 밖으로 넘으면 화면 끝)의 ndc다.
            const double pixelX = math::Min((cell[0] + (corner & 1)) * 64.0, 1920.0);
            const double pixelY = math::Min((cell[1] + (corner >> 1)) * 64.0, 1080.0);
            const double ndcX = pixelX / 1920.0 * 2.0 - 1.0;
            const double ndcY = 1.0 - pixelY / 1080.0 * 2.0;
            const double depths[] = {nearDepth, 0.5 * (nearDepth + farDepth), farDepth};
            for (const double depth : depths) {
                // view +X 오른쪽·+Y 위·+Z 전방, x = ndc·z·tan(반각).
                const Vec3d point(ndcX * depth * view.tanHalfFov[0],
                                  ndcY * depth * view.tanHalfFov[1], depth);
                for (int axis = 0; axis < 3; ++axis) {
                    CHECK(math::Abs(point[axis] - bounds.center[axis]) <=
                          bounds.extent[axis] * (1.0 + 1e-9) + 1e-6);
                }
            }
        }
    }
}

// 시험 3: 판정 — 구 vs AABB는 엄격 부등호, spot 원뿔은 셀이 원뿔 밖이면 빠지고 안이면 남는다, 둔각
// 원뿔(tan 0)은 구 판정만이다. 상대 여유는 구와 원뿔 판정을 엄격하게 한다.
TEST(LightGrid_OverlapsLight) {
    LightGridCellBounds cell;
    cell.center = Vec3d(0.0, 0.0, 500.0);
    cell.extent = Vec3d(10.0, 10.0, 10.0);
    LightGridLight light;
    light.viewPosition = Vec3d(0.0, 0.0, 600.0);
    light.radius = 90.5;
    CHECK(render::LightGridOverlapsLight(cell, light));
    light.radius = 90.0; // 거리 정확히 90 — 엄격 부등호라 겹치지 않는다
    CHECK(!render::LightGridOverlapsLight(cell, light));
    // 여유 0.2 × max(600, 100, 517.3) = 120 → 반경 100 − 120 < 0.
    light.radius = 100.0;
    CHECK(render::LightGridOverlapsLight(cell, light));
    CHECK(!render::LightGridOverlapsLight(cell, light, 0.2));

    // spot: 셀을 향하면 남고 반대를 향하면 빠진다(30° 원뿔).
    light.radius = 1000.0;
    light.tanConeAngle = math::Tan(math::DegreesToRadians(30.0));
    light.viewAxis = Vec3d(0.0, 0.0, -1.0);
    CHECK(render::LightGridOverlapsLight(cell, light));
    // 셀 중심이 축 위면 분리 평면이 없어 겹친다고 본다(UE는 normalize(0)이 NaN이라 같은 결과) —
    // 축에서 조금 비켜 반대를 향하게 한다.
    light.viewPosition = Vec3d(5.0, 0.0, 600.0);
    light.viewAxis = Vec3d(0.0, 0.0, 1.0);
    CHECK(!render::LightGridOverlapsLight(cell, light));
    light.viewPosition = Vec3d(0.0, 0.0, 600.0);
    // 옆으로 비추면 30° 원뿔 밖이다.
    light.viewAxis = Vec3d(1.0, 0.0, 0.0);
    CHECK(!render::LightGridOverlapsLight(cell, light));
    light.tanConeAngle = 0.0;
    CHECK(render::LightGridOverlapsLight(cell, light));

    // rect(32.14절 RS9e2b): 셀이 광원 면 앞(비추는 쪽)이면 남고, 셀 전체가 면 뒤면 빠진다. 셀이
    // 면에 걸치면 남는다.
    light.tanConeAngle = render::LightGridRectLightMarker;
    light.viewAxis = Vec3d(0.0, 0.0, -1.0);
    CHECK(render::LightGridOverlapsLight(cell, light));
    light.viewAxis = Vec3d(0.0, 0.0, 1.0);
    CHECK(!render::LightGridOverlapsLight(cell, light));
    light.viewPosition = Vec3d(0.0, 0.0, 505.0);
    CHECK(render::LightGridOverlapsLight(cell, light));
}

// rect 광원 데이터 칸 7(barn door, IES 없음 −1, 광원 함수 0)·8과 판정 표지(32.14절 RS9e2b)다.
TEST(LightGrid_PackRectLightData) {
    RenderLightDesc rect;
    rect.kind = RenderLightKind::Rect;
    rect.color = Vec3d(1.0, 1.0, 1.0);
    rect.sourceRadius = 32.0f;
    rect.sourceLength = 16.0f;
    rect.rectBarnCosAngle = 0.5f;
    rect.rectBarnLength = 12.0f;
    shader::ShaderFloat4 data[render::ForwardLightFloat4Count];
    render::PackForwardLightData(rect, Vec3d(), data);
    CHECK(data[2].w == 3.0f + static_cast<float>(render::ForwardLightChannelScale));
    CHECK(data[3].z == 32.0f && data[4].w == 16.0f);
    CHECK(data[7].x == 0.5f && data[7].y == 12.0f && data[7].z == render::ForwardLightNoIesSlice &&
          data[7].w == 0.0f);
    CHECK(data[8].x == 0.0f && data[8].y == 0.0f && data[8].z == 0.0f && data[8].w == 0.0f);
    CHECK(render::RenderLightTable::ValidateDesc(rect) == nullptr);
    RenderLightDesc invalid = rect;
    invalid.sourceLength = 0.25f;
    CHECK(render::RenderLightTable::ValidateDesc(invalid) != nullptr);
    invalid = rect;
    invalid.rectBarnCosAngle = 0.01f;
    CHECK(render::RenderLightTable::ValidateDesc(invalid) != nullptr);
    invalid = rect;
    invalid.rectBarnLength = 0.05f;
    CHECK(render::RenderLightTable::ValidateDesc(invalid) != nullptr);
    invalid = rect;
    invalid.falloffExponent = 8.0f;
    CHECK(render::RenderLightTable::ValidateDesc(invalid) != nullptr);
    invalid = rect;
    invalid.softSourceRadius = 1.0f;
    CHECK(render::RenderLightTable::ValidateDesc(invalid) != nullptr);
}

// 시험 4: GPU 광원 데이터 묶기(24.4절 표) — 위치는 카메라 상대, 역반경, 종류·channel 비트.
TEST(LightGrid_PackForwardLightData) {
    RenderLightDesc desc = SpotLight(Vec3d(1100.0, 20.0, 30.0), Vec3d(1.0, 0.0, 0.0), 250.0, 40.0);
    desc.lightingChannels = 5;
    desc.falloffExponent = 8.0f;
    desc.sourceRadius = 3.0f;
    desc.softSourceRadius = 1.0f;
    desc.sourceLength = 2.0f;
    desc.specularScale = 0.5f;
    desc.diffuseScale = 0.25f;
    shader::ShaderFloat4 data[render::ForwardLightFloat4Count];
    render::PackForwardLightData(desc, Vec3d(1000.0, 0.0, 0.0), data);
    CHECK(data[0].x == 100.0f && data[0].y == 20.0f && data[0].z == 30.0f);
    CHECK(Near(data[0].w, 1.0 / 250.0, 1e-9));
    CHECK(data[1].x == 1.0f && data[1].z == 3.0f && data[1].w == 8.0f);
    CHECK(data[2].x == -1.0f);
    // 정수 값 float: 종류 2 + 4·channel 5 = 22(denormal 아님).
    CHECK(data[2].w == 22.0f);
    CHECK(data[3].x == desc.cosOuterCone && data[3].y == 10.0f && data[3].z == 3.0f &&
          data[3].w == 1.0f);
    CHECK(data[4].w == 2.0f);
    // w는 rect atlas 최대 mip — 기본은 무효 mip(32.14.5절 RS9e2c)이다.
    CHECK(data[5].x == 0.5f && data[5].y == 0.25f && data[5].z == 0.0f &&
          data[5].w == render::RectLightAtlasInvalidMip);
    // 그림자 표지(30.4절 개정 121 — 그림자 없는 광원만 Deferred 직접광에 화면 AO)다.
    // 투과 표지(32.6.19절)는 그림자 광원에서만 켠다.
    desc.transmission = true;
    render::PackForwardLightData(desc, Vec3d(1000.0, 0.0, 0.0), data);
    CHECK(data[5].z == 0.0f);
    desc.castShadows = true;
    desc.transmission = false;
    render::PackForwardLightData(desc, Vec3d(1000.0, 0.0, 0.0), data);
    CHECK(data[5].z == static_cast<float>(render::ForwardLightFlagShadows) &&
          data[5].w == render::RectLightAtlasInvalidMip);
    desc.transmission = true;
    render::PackForwardLightData(desc, Vec3d(1000.0, 0.0, 0.0), data);
    CHECK(data[5].z == static_cast<float>(render::ForwardLightFlagShadows |
                                          render::ForwardLightFlagTransmission));

    RenderLightDesc sun;
    sun.kind = RenderLightKind::Directional;
    sun.color = Vec3d(1.0, 1.0, 1.0);
    render::PackForwardLightData(sun, Vec3d(), data);
    CHECK(data[0].w == 0.0f);
    CHECK(data[2].w == static_cast<float>(render::ForwardLightChannelScale));

    // 9: contact shadow(34.2절 RS10e1 — UE LightRendering.cpp:671–688·1492–1499): 길이(WS면 음수),
    // 시전·비시전 세기, 평가 대상(directional·동적 그림자·원본 길이 > 0). 설정을 끄면 길이 0·세기
    // 1·0이고 평가 대상은 그대로다.
    sun.contactShadowLength = 0.05f;
    sun.contactShadowCastingIntensity = 0.75f;
    sun.contactShadowNonCastingIntensity = 0.25f;
    render::PackForwardLightData(sun, Vec3d(), data);
    CHECK(data[9].x == 0.05f && data[9].y == 0.75f && data[9].z == 0.25f && data[9].w == 1.0f);
    sun.contactShadowLengthInWorldSpace = true;
    render::PackForwardLightData(sun, Vec3d(), data);
    CHECK(data[9].x == -0.05f);
    render::PackForwardLightData(sun, Vec3d(), data, false);
    CHECK(data[9].x == 0.0f && data[9].y == 1.0f && data[9].z == 0.0f && data[9].w == 1.0f);

    RenderLightDesc point;
    point.kind = RenderLightKind::Point;
    point.attenuationRadius = 100.0f;
    render::PackForwardLightData(point, Vec3d(), data);
    CHECK(data[9].x == 0.0f && data[9].y == 1.0f && data[9].z == 0.0f && data[9].w == 0.0f);
    CHECK(!render::ContactShadowEligible(point));
    point.castShadows = true;
    CHECK(render::ContactShadowEligible(point));
    point.castShadows = false;
    point.contactShadowLength = 0.1f;
    render::PackForwardLightData(point, Vec3d(), data, false);
    CHECK(data[9].x == 0.0f && data[9].w == 1.0f);
}

// 구운 그림자 채널은 칸 5.z의 bit 3–6이고, 그런 directional의 칸 7.xy는 CSM이 없을 때의 거리
// fade(0, 1)다(30.6.6절 RS7e2b).
TEST(LightGrid_PackStaticShadowChannel) {
    constexpr int32 ChannelCount = 4;
    shader::ShaderFloat4 data[render::ForwardLightFloat4Count];
    for (const RenderLightKind kind : {RenderLightKind::Directional, RenderLightKind::Point}) {
        RenderLightDesc desc;
        desc.kind = kind;
        desc.attenuationRadius = 100.0f;
        desc.castShadows = true;
        render::PackForwardLightData(desc, Vec3d(), data);
        const shader::ShaderFloat4 plain = data[7];
        CHECK(data[5].z == static_cast<float>(render::ForwardLightFlagShadows));
        for (int32 channel = 0; channel < ChannelCount; ++channel) {
            desc.shadowMapChannel = channel;
            render::PackForwardLightData(desc, Vec3d(), data);
            const uint32 bit =
                1u << (render::ForwardLightStaticShadowShift + static_cast<uint32>(channel));
            CHECK(data[5].z == static_cast<float>(render::ForwardLightFlagShadows | bit));
            if (kind == RenderLightKind::Directional) {
                CHECK(data[7].x == 0.0f && data[7].y == 1.0f);
            } else {
                CHECK(data[7].x == plain.x && data[7].y == plain.y);
            }
        }

        // 그림자가 없는 광원에는 채널이 없다.
        desc.castShadows = false;
        render::PackForwardLightData(desc, Vec3d(), data);
        CHECK(data[5].z == 0.0f);
    }
}

// 장면 광원 표와 가시 목록을 만든다.
struct LightScene {
    explicit LightScene(Allocator& allocator) noexcept : table(allocator), visible(allocator) {
    }

    bool Add(Span<const RenderLightAdd> adds, const RenderView& view) noexcept {
        SceneChangeList changes;
        changes.lightAdds = adds;
        if (!table.Reserve(changes)) {
            return false;
        }

        table.Apply(changes);
        return table.GatherViewLights(view, visible).IsOk();
    }

    RenderLightTable table;
    ViewLights visible;
};

RenderLightId Light(uint32 index) noexcept {
    return RenderLightId{SlotHandle{index, 1}};
}

// 거리 fade(53.4절 FU4)는 local 광원 데이터의 색에 곱해진다. 반경과 판정은 그대로다.
TEST(LightGrid_LocalLightFadeScalesColor) {
    SystemAllocator allocator;
    const RenderView view = MakeView(Vec3d(0.0, 0.0, 0.0));
    RenderLightDesc plain = PointLight(Vec3d(1000.0, 0.0, 0.0), 1000.0);
    RenderLightDesc faded = plain;
    faded.maxDrawDistance = 1200.0f;
    faded.maxDistanceFadeRange = 400.0f;
    LightScene scene(allocator);
    const RenderLightAdd adds[] = {{Light(0), plain}, {Light(1), faded}};
    REQUIRE(scene.Add(adds, view));
    ViewLightGrid grid(allocator);
    REQUIRE(render::BuildViewLightGrid(view, scene.visible, scene.table, LightGridSettings{},
                                       1u << 20, grid));
    REQUIRE(grid.localCount == 2);
    shader::ShaderFloat4 expected[render::ForwardLightFloat4Count];
    faded.color = faded.color * 0.5;
    render::PackForwardLightData(faded, view.cameraLocation, expected);
    for (uint32 index = 0; index < render::ForwardLightFloat4Count; ++index) {
        const shader::ShaderFloat4& packed =
            grid.forwardLightData[render::ForwardLightFloat4Count + index];
        CHECK(Near(packed.x, expected[index].x, 1e-5) && Near(packed.y, expected[index].y, 1e-5) &&
              Near(packed.z, expected[index].z, 1e-5) && Near(packed.w, expected[index].w, 1e-5));
    }

    CHECK(grid.localLights[1].radius == grid.localLights[0].radius);
}

// 넘침 진단 값(53.4절 FU4): 작은 끝 byte 넷씩 (필요 수, 용량)이고, 넘친 용량마다 한 번만 알린다.
TEST(LightGrid_FeedbackReportsEachCapacityOnce) {
    const uint8 bytes[render::LightGridFeedbackBytes] = {0x01, 0x02, 0x03, 0x84, 0x10, 0, 0, 0};
    const render::LightGridFeedback decoded =
        render::DecodeLightGridFeedback(Span<const uint8>(bytes));
    CHECK(decoded.demand == 0x84030201u && decoded.capacity == 16u);

    render::LightGridFeedbackState state;
    CHECK(!render::AcceptLightGridFeedback(state, {100, 100}));
    CHECK(state.latest.demand == 100 && state.reportedCapacity == 0);
    CHECK(render::AcceptLightGridFeedback(state, {101, 100}));
    CHECK(!render::AcceptLightGridFeedback(state, {500, 100}));
    CHECK(!render::AcceptLightGridFeedback(state, {500, 50}));
    CHECK(render::AcceptLightGridFeedback(state, {500, 200}));
    CHECK(state.reportedCapacity == 200);
}

// 시험 5: view light grid 입력 — directional 먼저, local의 view 공간 판정 데이터, 가장 먼 광원(하한
// 1000, z + 반경), 셀 수 ceil(크기/64)·32, 목록 용량 = min(셀 × 32, 장치 상한), spot tan·둔각 0.
// 반사 capture(Renderer 30.3절 RS7b3): capture 데이터 7 float4는 local 데이터 뒤(카메라 상대
// 위치·반경, 밝기·slot·shape·fade, worldToBox 행, scale·전환, offset), 판정 구는 local 판정 뒤,
// 머리 두 벌·목록 용량에 capture 몫, 먼 평면 = max(가장 먼 광원, 카메라 거리 + 반경), 참조의
// capture 머리는 가상 셀 셀 수 + c다. capture가 없으면 지금 grid와 같다.
TEST(LightGrid_BuildViewLightGridReflectionCaptures) {
    SystemAllocator allocator;
    const RenderView view = MakeView(Vec3d(100.0, 0.0, 0.0));
    LightScene scene(allocator);
    const RenderLightAdd adds[] = {{Light(0), PointLight(Vec3d(2100.0, 0.0, 0.0), 500.0)}};
    REQUIRE(scene.Add(adds, view));
    render::RenderReflectionCaptureDesc captures[2];
    captures[0].position = Vec3d(1100.0, 0.0, 0.0);
    captures[0].influenceRadius = 400.0;
    captures[0].brightness = 2.0;
    captures[0].captureOffset = Vec3d(0.0, 0.0, 25.0);
    captures[1].shape = render::RenderReflectionCaptureShape::Box;
    captures[1].position = Vec3d(5100.0, 0.0, 0.0);
    captures[1].influenceRadius = 3000.0;
    captures[1].boxScales = Vec3d(2000.0, 1500.0, 1500.0);
    captures[1].boxTransitionDistance = 50.0;
    captures[1].worldToBox = Mat4d::Scale(Vec3d(1.0 / 2000.0, 1.0 / 1500.0, 1.0 / 1500.0));
    render::ReflectionCaptureSlotUse slots[2];
    slots[0].slot = 3;
    slots[0].fade = 0.5f;
    slots[1].slot = 0;
    slots[1].blendSlot = 4;
    slots[1].blend = 0.25f;
    ViewLightGrid grid(allocator);
    LightGridSettings settings;
    constexpr uint32 DeviceLimit = 200000;
    REQUIRE(render::BuildViewLightGrid(view, scene.visible, scene.table,
                                       Span<const render::RenderReflectionCaptureDesc>(captures, 2),
                                       Span<const render::ReflectionCaptureSlotUse>(slots, 2),
                                       settings, DeviceLimit, grid));
    REQUIRE(grid.localCount == 1 && grid.captureCount == 2);
    // capture 행 앞에 sky 조도 행이 있다(0으로 채운다 — 30.6.12절).
    CHECK(grid.skyIrradianceStart == render::ForwardLightFloat4Count);
    CHECK(grid.captureDataStart == grid.skyIrradianceStart + render::SkyIrradianceElementCount);
    CHECK(grid.forwardLightData.Size() == render::ForwardLightFloat4Count +
                                              render::SkyIrradianceElementCount +
                                              2 * render::ReflectionCaptureDataFloat4Count + 1);
    // 구운 조명이 없는 view는 섞기 계수 한 행만 두고 평균 밝기 행을 두지 않는다.
    CHECK(grid.reflectionBrightnessRows == 0);
    const shader::ShaderFloat4* first = &grid.forwardLightData[grid.captureDataStart];
    CHECK(first[0].x == 1000.0f && first[0].w == 400.0f);
    CHECK(first[1].x == 2.0f && first[1].y == 3.0f && first[1].z == 0.0f && first[1].w == 0.5f);
    CHECK(first[6].z == 25.0f && first[6].w == 0.0f);
    const shader::ShaderFloat4* second = first + render::ReflectionCaptureDataFloat4Count;
    CHECK(second[1].y == 0.0f && second[1].z == 1.0f);
    CHECK(Near(second[2].x, 1.0 / 2000.0, 1e-9) && second[2].y == 0.0f);
    CHECK(second[5].x == 2000.0f && second[5].w == 50.0f);
    // 섞기: 옛 slot 4 + 1에 새 내용 비율 0.25다(53.9절).
    CHECK(second[1].w == 1.0f && second[6].w == 5.25f);
    CHECK(grid.localCulling.Size() == 3 * render::LightCullingFloat4Count);
    CHECK(grid.localCulling[render::LightCullingFloat4Count].z == 1000.0f &&
          grid.localCulling[render::LightCullingFloat4Count].w == 400.0f &&
          grid.localCulling[render::LightCullingFloat4Count + 1].w == 0.0f);
    CHECK(grid.captureLights.Size() == 2 &&
          Near(grid.captureLights[1].viewPosition.z, 5000.0, 1e-6));
    CHECK(grid.layout.headerSets == 2);
    const uint32 cells = grid.layout.CellCount();
    CHECK(grid.layout.VirtualCellCount() == 2 * cells);
    const uint32 wanted =
        cells * (settings.maxLightsPerCell + settings.maxReflectionCapturesPerCell);
    const uint32 room = DeviceLimit - 4 * cells;
    CHECK(grid.layout.listCapacity == (wanted < room ? wanted : room));
    // 먼 평면: 광원 2500, box capture 5000 + 3000 = 8000.
    const render::LightGridZParams expected =
        render::CalculateLightGridZParams(10.0, 8000.0 + render::LightGridFarPadding, 32);
    CHECK(Near(grid.layout.zParams.b, expected.b, 1e-12));

    render::LightGridReference reference(allocator);
    REQUIRE(render::BuildLightGridReference(view, grid, 0.0, reference));
    REQUIRE(reference.counts.Size() == 2 * cells);
    uint32 captureEntries = 0;
    bool capturesInRange = true;
    for (uint32 cell = cells; cell < 2 * cells; ++cell) {
        captureEntries += reference.counts[cell];
        for (uint32 entry = 0; entry < reference.counts[cell]; ++entry) {
            capturesInRange =
                capturesInRange && reference.indices[reference.starts[cell] + entry] < 2;
        }
    }

    CHECK(captureEntries > 0 && capturesInRange);

    // capture가 없으면 머리 한 벌이다.
    REQUIRE(
        render::BuildViewLightGrid(view, scene.visible, scene.table, settings, DeviceLimit, grid));
    CHECK(grid.captureCount == 0 && grid.layout.headerSets == 1 && grid.captureLights.IsEmpty());
}

TEST(LightGrid_BuildViewLightGrid) {
    SystemAllocator allocator;
    const RenderView view = MakeView(Vec3d(100.0, 0.0, 0.0));
    LightScene scene(allocator);
    RenderLightDesc sun;
    sun.kind = RenderLightKind::Directional;
    sun.color = Vec3d(1.0, 1.0, 1.0);
    const RenderLightAdd adds[] = {
        {Light(0), PointLight(Vec3d(2100.0, 0.0, 0.0), 500.0)},
        {Light(1), sun},
        {Light(2), SpotLight(Vec3d(400.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), 300.0, 30.0)},
        {Light(3), SpotLight(Vec3d(400.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), 300.0, 89.99)}};
    REQUIRE(scene.Add(adds, view));
    ViewLightGrid grid(allocator);
    LightGridSettings settings;
    // 셀 30 × 17 × 32 = 16,320 — 머리 32,640 뒤 목록 67,360(셀 × 32보다 작다).
    constexpr uint32 DeviceLimit = 100000;
    REQUIRE(
        render::BuildViewLightGrid(view, scene.visible, scene.table, settings, DeviceLimit, grid));
    CHECK(grid.directionalCount == 1);
    REQUIRE(grid.localCount == 3);
    CHECK(grid.forwardLightData.Size() ==
          4 * render::ForwardLightFloat4Count + render::SkyIrradianceElementCount + 1);
    // 첫 광원 칸은 directional(역반경 0)이다.
    CHECK(grid.forwardLightData[0].w == 0.0f);
    // local 0(행 0): 카메라 상대 +X 2000 → view z 2000.
    CHECK(Near(grid.localLights[0].viewPosition.z, 2000.0, 1e-6));
    CHECK(Near(grid.localLights[0].viewPosition.x, 0.0, 1e-6));
    CHECK(grid.localLights[0].radius == 500.0);
    CHECK(Near(grid.furthestLight, 2500.0, 1e-6));
    // spot 축은 비추는 방향(view +Z)이고 30°는 tan, 89.99°(π/2.001 = 89.955° 이상)는 0이다.
    CHECK(Near(grid.localLights[1].viewAxis.z, 1.0, 1e-6));
    CHECK(Near(grid.localLights[1].tanConeAngle, math::Tan(math::DegreesToRadians(30.0)), 1e-5));
    CHECK(grid.localLights[2].tanConeAngle == 0.0);
    CHECK(grid.localCulling.Size() == 3 * render::LightCullingFloat4Count);
    CHECK(grid.layout.sizeX == 30 && grid.layout.sizeY == 17 && grid.layout.sizeZ == 32);
    CHECK(!grid.pixelSizeRaised);
    CHECK(grid.layout.listCapacity == DeviceLimit - 16320u * render::LightGridHeaderUints);
    CHECK(grid.layout.GridElements() == DeviceLimit);
    const render::LightGridZParams expected =
        render::CalculateLightGridZParams(10.0, 2500.0 + render::LightGridFarPadding, 32);
    CHECK(Near(grid.layout.zParams.b, expected.b, 1e-12));

    // 광원이 모두 카메라 뒤면 가장 먼 광원은 하한 1000이다(F > N — 퇴화 없음).
    LightScene behind(allocator);
    const RenderLightAdd back[] = {{Light(0), PointLight(Vec3d(-2000.0, 0.0, 0.0), 2500.0)}};
    REQUIRE(behind.Add(back, view));
    REQUIRE(render::BuildViewLightGrid(view, behind.visible, behind.table, settings, DeviceLimit,
                                       grid));
    CHECK(grid.localCount == 1);
    CHECK(grid.furthestLight == render::LightGridFurthestLightMinimum);
    CHECK(grid.layout.zParams.b > 0.0);

    // 장치 상한이 작으면(3·셀 수 > 상한) pixel size를 두 배씩 올린다: 64 → 128(4,320 셀 × 3 >
    // 10,000) → 256(8 × 5 × 32 = 1,280 셀), 목록 = min(1,280 × 32, 10,000 − 2,560).
    constexpr uint32 SmallLimit = 10000;
    REQUIRE(
        render::BuildViewLightGrid(view, scene.visible, scene.table, settings, SmallLimit, grid));
    CHECK(grid.pixelSizeRaised);
    CHECK(grid.layout.pixelSize == 256);
    CHECK(grid.layout.sizeX == 8 && grid.layout.sizeY == 5);
    CHECK(grid.layout.listCapacity == SmallLimit - 1280u * render::LightGridHeaderUints);
    CHECK(grid.layout.GridElements() <= SmallLimit);
}

// view 공간 점의 ndc다(viewToClip — 원근·직교 공통).
bool ViewToNdc(const RenderView& view, const Vec3d& point, double& ndcX, double& ndcY) noexcept {
    const Vec4d clip = view.viewToClip.TransformVector4(Vec4d(point.x, point.y, point.z, 1.0));
    if (!(clip.w > 0.0)) {
        return false;
    }

    ndcX = clip.x / clip.w;
    ndcY = clip.y / clip.w;
    return true;
}

// CPU 참조 grid의 보수성을 본다: local 광원마다 구 안(spot은 원뿔 안도)이면서 화면 안·near 너머인
// 표본 점의 셀(픽셀 → 타일, 깊이 → 단) 목록에 그 광원이 있다. 표본 수를 돌려준다.
uint32 CheckConservative(Allocator& allocator, const RenderView& view,
                         Span<const RenderLightAdd> adds,
                         const LightGridSettings& settings) noexcept {
    LightScene scene(allocator);
    if (!(scene.Add(adds, view))) {
        CHECK(false);
        return 0;
    }

    ViewLightGrid grid(allocator);
    if (!(render::BuildViewLightGrid(view, scene.visible, scene.table, settings, 1u << 24, grid))) {
        CHECK(false);
        return 0;
    }

    render::LightGridReference reference(allocator);
    if (!(render::BuildLightGridReference(view, grid, render::LightGridReferenceMargin,
                                          reference))) {
        CHECK(false);
        return 0;
    }

    uint32 sum = 0;
    for (const uint32 count : reference.counts) {
        sum += count;
    }

    CHECK(sum == reference.indices.Size());
    const auto cellHas = [&](uint32 cell, uint32 light) noexcept {
        for (uint32 entry = 0; entry < reference.counts[cell]; ++entry) {
            if (reference.indices[reference.starts[cell] + entry] == light) {
                return true;
            }
        }

        return false;
    };

    uint32 sampled = 0;
    for (uint32 light = 0; light < grid.localCount; ++light) {
        const LightGridLight& culled = grid.localLights[light];
        const double cosCone =
            culled.tanConeAngle > 0.0 ? math::Cos(math::Atan(culled.tanConeAngle)) : -2.0;
        constexpr int Steps = 7;
        for (int i = -Steps; i <= Steps; ++i) {
            for (int j = -Steps; j <= Steps; ++j) {
                for (int k = -Steps; k <= Steps; ++k) {
                    const Vec3d offset = Vec3d(i, j, k) * (culled.radius * 0.95 / Steps);
                    const Vec3d point = culled.viewPosition + offset;
                    const double distance = offset.Length();
                    if (distance >= culled.radius * 0.95 || point.z <= view.nearPlane) {
                        continue;
                    }

                    // 원뿔 안(경계에서 조금 안쪽)만 본다.
                    if (cosCone > -1.0 && distance > 0.0 &&
                        Dot(offset, culled.viewAxis) / distance < cosCone + 0.02) {
                        continue;
                    }

                    double ndcX = 0.0;
                    double ndcY = 0.0;
                    if (!ViewToNdc(view, point, ndcX, ndcY) || math::Abs(ndcX) >= 1.0 ||
                        math::Abs(ndcY) >= 1.0) {
                        continue;
                    }

                    const uint32 pixelX =
                        static_cast<uint32>((ndcX + 1.0) * 0.5 * view.renderSize.x);
                    const uint32 pixelY =
                        static_cast<uint32>((1.0 - ndcY) * 0.5 * view.renderSize.y);
                    const uint32 slice = render::LightGridSliceFromDepth(grid.layout, point.z);
                    const uint32 cell = grid.layout.CellIndex(
                        pixelX / grid.layout.pixelSize, pixelY / grid.layout.pixelSize, slice);
                    if (!cellHas(cell, light)) {
                        CHECK(cellHas(cell, light));
                        return sampled;
                    }

                    ++sampled;
                }
            }
        }
    }

    return sampled;
}

// 시험 6: CPU 참조 grid의 보수성(여유를 둔 참조도) — point 둘과 spot(25°, 원뿔 경계 근처
// 각 89.9°)이 원근 view에서, 같은 광원이 직교 view(near 0)에서, 크기가 타일로 나눠떨어지지 않는
// view·단 2개· 큰 near에서 성립한다. 첫 광원은 아주 먼 단에 없다.
TEST(LightGrid_ReferenceIsConservative) {
    SystemAllocator allocator;
    const Vec3d spotFacing = Vec3d(1.0, 0.2, 0.0).TryNormalize().Value();
    const RenderLightAdd adds[] = {
        {Light(0), PointLight(Vec3d(800.0, 150.0, -60.0), 300.0)},
        {Light(1), PointLight(Vec3d(3000.0, -900.0, 200.0), 600.0)},
        {Light(2), SpotLight(Vec3d(200.0, 0.0, 0.0), spotFacing, 1500.0, 25.0)},
        {Light(3), SpotLight(Vec3d(1500.0, 300.0, 0.0), Vec3d(0.0, -1.0, 0.0), 700.0, 89.9)}};
    const RenderView perspective = MakeView(Vec3d(), 640, 360);
    CHECK(CheckConservative(allocator, perspective, adds, LightGridSettings{}) > 1000);

    ViewDesc orthoDesc;
    orthoDesc.id = ViewId{SlotHandle{1, 1}};
    orthoDesc.projection = render::ViewProjection::Orthographic;
    orthoDesc.orthoWidth = 4000.0;
    orthoDesc.orthoNearPlane = 0.0;
    orthoDesc.orthoFarPlane = 8000.0;
    orthoDesc.renderSize = IntVec2(400, 225);
    orthoDesc.bufferSize = IntVec2(400, 225);
    const RenderView orthographic = render::MakeRenderView(orthoDesc).Value();
    CHECK(CheckConservative(allocator, orthographic, adds, LightGridSettings{}) > 1000);

    // 타일로 나눠떨어지지 않는 크기(마지막 열·행), 단 2개, pixel 48.
    LightGridSettings odd;
    odd.pixelSize = 48;
    odd.sizeZ = 2;
    CHECK(CheckConservative(allocator, MakeView(Vec3d(), 500, 290), adds, odd) > 1000);

    // 큰 near(먼 평면 하한 — Z 분포가 퇴화하지 않는다).
    ViewDesc farNear;
    farNear.id = ViewId{SlotHandle{2, 1}};
    farNear.horizontalFov = math::HalfPi<double>;
    farNear.nearPlane = 1500.0;
    farNear.renderSize = IntVec2(320, 180);
    farNear.bufferSize = IntVec2(320, 180);
    const RenderView farView = render::MakeRenderView(farNear).Value();
    const RenderLightAdd farAdds[] = {{Light(0), PointLight(Vec3d(2500.0, 0.0, 0.0), 800.0)}};
    CHECK(CheckConservative(allocator, farView, farAdds, LightGridSettings{}) > 100);

    // 첫 광원(view z 800 근처)은 아주 먼 단에 없다. 여유를 두면 목록이 줄거나 같다.
    LightScene scene(allocator);
    REQUIRE(scene.Add(adds, perspective));
    ViewLightGrid grid(allocator);
    REQUIRE(render::BuildViewLightGrid(perspective, scene.visible, scene.table, LightGridSettings{},
                                       1u << 20, grid));
    render::LightGridReference exact(allocator);
    render::LightGridReference strict(allocator);
    REQUIRE(render::BuildLightGridReference(perspective, grid, 0.0, exact));
    REQUIRE(render::BuildLightGridReference(perspective, grid, render::LightGridReferenceMargin,
                                            strict));
    CHECK(strict.indices.Size() <= exact.indices.Size());
    const uint32 farCell = grid.layout.CellIndex(0, 0, grid.layout.sizeZ - 1);
    for (uint32 entry = 0; entry < exact.counts[farCell]; ++entry) {
        CHECK(exact.indices[exact.starts[farCell] + entry] != 0);
    }
}

// 시험 8: GPU 투영 계수(축마다 ndc·(z·a + b) + (z·c + d))가 clipToView와 같은 view xy를 낸다 —
// 원근· 직교, off-center(P20·P21)와 직교 이동(P30·P31)을 손으로 넣은 투영 포함.
TEST(LightGrid_ProjectionMatchesClipToView) {
    const auto check = [](const RenderView& view) noexcept {
        const render::LightGridProjection projection = render::LightGridProjectionOf(view);
        const double depths[] = {view.nearPlane + 1.0, 750.0, 40000.0};
        const double ndcs[] = {-1.0, -0.3, 0.6, 1.0};
        for (const double depth : depths) {
            const Vec4d clipDepth = view.viewToClip.TransformVector4(Vec4d(0.0, 0.0, depth, 1.0));
            const double deviceZ = clipDepth.z / clipDepth.w;
            for (const double ndcX : ndcs) {
                for (const double ndcY : ndcs) {
                    const Vec4d corner =
                        view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, deviceZ, 1.0));
                    const double x = ndcX * (depth * projection.x.a + projection.x.b) +
                                     (depth * projection.x.c + projection.x.d);
                    const double y = ndcY * (depth * projection.y.a + projection.y.b) +
                                     (depth * projection.y.c + projection.y.d);
                    CHECK(Near(x, corner.x / corner.w, 1e-6 * (1.0 + depth)));
                    CHECK(Near(y, corner.y / corner.w, 1e-6 * (1.0 + depth)));
                }
            }
        }
    };

    RenderView perspective = MakeView();
    check(perspective);
    ViewDesc orthoDesc;
    orthoDesc.id = ViewId{SlotHandle{1, 1}};
    orthoDesc.projection = render::ViewProjection::Orthographic;
    orthoDesc.orthoWidth = 3000.0;
    orthoDesc.orthoNearPlane = 0.0;
    orthoDesc.orthoFarPlane = 9000.0;
    orthoDesc.renderSize = IntVec2(300, 200);
    orthoDesc.bufferSize = IntVec2(300, 200);
    RenderView orthographic = render::MakeRenderView(orthoDesc).Value();
    check(orthographic);

    // off-center(jitter·비대칭 frustum)와 직교 이동 항을 넣는다.
    perspective.viewToClip.At(2, 0) = 0.07;
    perspective.viewToClip.At(2, 1) = -0.04;
    perspective.clipToView = perspective.viewToClip.TryInverse().Value();
    check(perspective);
    orthographic.viewToClip.At(3, 0) = 0.05;
    orthographic.viewToClip.At(3, 1) = -0.02;
    orthographic.clipToView = orthographic.viewToClip.TryInverse().Value();
    check(orthographic);
}

// 시험 9: local 광원 수 상한 — 광원 데이터 typed buffer(×6)가 장치 상한 안이 되게 뒤를 자르고
// droppedLocal로 알린다.
TEST(LightGrid_LocalLightLimit) {
    SystemAllocator allocator;
    const RenderView view = MakeView(Vec3d(), 64, 64);
    constexpr uint32 LightCount = 40;
    RenderLightAdd adds[LightCount];
    for (uint32 index = 0; index < LightCount; ++index) {
        adds[index] = {Light(index), PointLight(Vec3d(500.0 + index * 10.0, 0.0, 0.0), 100.0)};
    }

    LightScene scene(allocator);
    REQUIRE(scene.Add(adds, view));
    REQUIRE(scene.visible.local.Size() == LightCount);
    ViewLightGrid grid(allocator);
    // sky 조도 여덟 행과 섞기 계수 한 행을 뺀 나머지가 광원 몫이다. 셀 32 × 3 = 96 ≤ 162라 pixel
    // size는 그대로다. 162는 조도 행만 빼면 광원 데이터 칸 수의 배수라서, 두 가지 행 가운데
    // 하나라도 세지 않으면 광원이 하나 더 들어간다.
    constexpr uint32 OtherRows = render::SkyIrradianceElementCount + 1;
    constexpr uint32 Limit =
        14 * render::ForwardLightFloat4Count + render::SkyIrradianceElementCount;
    constexpr uint32 Kept = (Limit - OtherRows) / render::ForwardLightFloat4Count;
    static_assert(Limit == 162 && Kept == 13);
    REQUIRE(render::BuildViewLightGrid(view, scene.visible, scene.table, LightGridSettings{}, Limit,
                                       grid));
    CHECK(!grid.pixelSizeRaised);
    CHECK(grid.localCount == Kept);
    CHECK(grid.droppedLocal == LightCount - Kept);
    CHECK(grid.forwardLightData.Size() ==
          grid.localCount * render::ForwardLightFloat4Count + OtherRows);
    CHECK(grid.localLights.Size() == grid.localCount);
    REQUIRE(render::BuildViewLightGrid(view, scene.visible, scene.table, LightGridSettings{},
                                       1u << 20, grid));
    CHECK(grid.localCount == LightCount && grid.droppedLocal == 0);
}

// 구운 조명이 있는 view는 capture 행 뒤에 섞기 계수와 slot 평균 밝기 행을 둔다(30.6.8절 RS7e3). 행
// 수는 slot 넷마다 하나이고 장치 상한 계산에 들어간다. capture가 없으면 계수 행만 있다.
TEST(LightGrid_ReflectionMixingRows) {
    SystemAllocator allocator;
    const RenderView view = MakeView(Vec3d(), 64, 64);
    constexpr uint32 LightCount = 40;
    RenderLightAdd adds[LightCount];
    for (uint32 index = 0; index < LightCount; ++index) {
        adds[index] = {Light(index), PointLight(Vec3d(500.0 + index * 10.0, 0.0, 0.0), 100.0)};
    }

    LightScene scene(allocator);
    REQUIRE(scene.Add(adds, view));
    render::RenderReflectionCaptureDesc capture;
    capture.position = Vec3d(1000.0, 0.0, 0.0);
    capture.influenceRadius = 400.0;
    render::ReflectionCaptureSlotUse slot;
    slot.slot = 5;
    LightGridSettings settings;
    settings.reflectionMixing = render::ReflectionMixing{5.0f, -0.5f, 100.0f};
    settings.reflectionCaptureSlots = 6;
    ViewLightGrid grid(allocator);
    // sky 조도 8 + capture 7 + 계수 1 + 평균 2 = 18행을 빼면 광원은 (17 × 11 + 8 − 18) / 11 =
    // 16개다.
    constexpr uint32 Rows =
        render::SkyIrradianceElementCount + render::ReflectionCaptureDataFloat4Count + 1 + 2;
    constexpr uint32 Limit =
        17 * render::ForwardLightFloat4Count + render::SkyIrradianceElementCount;
    REQUIRE(render::BuildViewLightGrid(view, scene.visible, scene.table,
                                       Span<const render::RenderReflectionCaptureDesc>(&capture, 1),
                                       Span<const render::ReflectionCaptureSlotUse>(&slot, 1),
                                       settings, Limit, grid));
    REQUIRE(grid.captureCount == 1);
    CHECK(grid.localCount == 16 && grid.droppedLocal == LightCount - 16);
    CHECK(grid.reflectionBrightnessRows == 2);
    REQUIRE(grid.forwardLightData.Size() == 16 * render::ForwardLightFloat4Count + Rows);
    // 조도 행은 CPU가 0으로 채우고 capture 행 바로 앞에서 끝난다.
    REQUIRE(grid.captureDataStart == grid.skyIrradianceStart + render::SkyIrradianceElementCount);
    for (uint32 row = 0; row < render::SkyIrradianceElementCount; ++row) {
        const shader::ShaderFloat4& empty = grid.forwardLightData[grid.skyIrradianceStart + row];
        CHECK(empty.x == 0.0f && empty.y == 0.0f && empty.z == 0.0f && empty.w == 0.0f);
    }

    const uint32 mixingRow = grid.captureDataStart + render::ReflectionCaptureDataFloat4Count;
    CHECK(grid.reflectionBrightnessStart == mixingRow + 1);
    const shader::ShaderFloat4& mixing = grid.forwardLightData[mixingRow];
    CHECK(mixing.x == 5.0f && mixing.y == -0.5f && mixing.z == 100.0f);
    for (uint32 row = 0; row < grid.reflectionBrightnessRows; ++row) {
        // GPU 복사 전에는 모두 빈 slot이다.
        const shader::ShaderFloat4& brightness =
            grid.forwardLightData[grid.reflectionBrightnessStart + row];
        CHECK(brightness.x == render::ReflectionCaptureEmptyBrightness);
        CHECK(brightness.w == render::ReflectionCaptureEmptyBrightness);
    }

    REQUIRE(render::BuildViewLightGrid(view, scene.visible, scene.table, settings, Limit, grid));
    CHECK(grid.captureCount == 0 && grid.reflectionBrightnessRows == 0);
    REQUIRE(grid.forwardLightData.Size() ==
            16 * render::ForwardLightFloat4Count + render::SkyIrradianceElementCount + 1);
    CHECK(grid.forwardLightData[grid.captureDataStart].x == 5.0f);
}

// 시험 7: 렌더러가 view마다 light grid 입력을 채운다(설정은 RendererDesc::lightGrid).
TEST(LightGrid_RendererFillsViewGrid) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    desc.lightGrid.pixelSize = 32;
    desc.lightGrid.sizeZ = 16;
    render::Renderer renderer(allocator, desc);
    const RenderLightAdd adds[] = {{Light(0), PointLight(Vec3d(500.0, 0.0, 0.0), 100.0)}};
    ViewDesc views[1];
    views[0].id = ViewId{SlotHandle{0, 1}};
    views[0].horizontalFov = math::HalfPi<double>;
    views[0].nearPlane = 10.0;
    views[0].renderSize = IntVec2(100, 70);
    views[0].bufferSize = IntVec2(100, 70);
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{12, 1, 0};
    packet.views = views;
    packet.changes.lightAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 1);
    const ViewLightGrid& grid = renderer.Views()[0].lightGrid;
    CHECK(grid.localCount == 1 && grid.directionalCount == 0);
    CHECK(grid.layout.sizeX == 4 && grid.layout.sizeY == 3 && grid.layout.sizeZ == 16);
    // 셀 192 × 32 = 6,144 < 장치 상한 65,536이다.
    static_assert(4u * 3u * 16u * render::LightGridDefaultMaxLightsPerCell <
                  render::DefaultMaxInstanceIndices);
    CHECK(grid.layout.listCapacity == 4u * 3u * 16u * render::LightGridDefaultMaxLightsPerCell);
}

} // namespace light_grid_tests_file
