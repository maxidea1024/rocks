#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/LightFunctionAtlas.h>
#include <Renderer/LightProfileAtlas.h>
#include <TestSupport/Test.h>

// RS9e4 광원 함수 atlas CPU 시험이다(Docs/Design/Renderer 32.14.7절 — UE AllocateAtlasSlots·
// RenderAtlasSlots): 거리 순 배정·같은 머티리얼 공유·상한 넘침·잘못된 입력, 광원 정보 행(fade·끈
// 밝기· 종류·원뿔 tan, 광원 공간 축척 행렬, slice·slot UV), 광원 profile atlas의 광원 함수 slice
// 수.
using namespace rocks;

namespace light_function_atlas_tests_file {

namespace {

render::RenderMaterialId Material(uint32 slot) noexcept {
    return render::RenderMaterialId{SlotHandle{slot, 1}};
}

bool Near(float value, float expected, float tolerance = 1e-5f) noexcept {
    const float difference = value - expected;
    return (difference < 0.0f ? -difference : difference) <= tolerance;
}

// 정보 행의 광원 공간 벡터다(셰이더 Lighting/LightFunction.rsh — (P·열 0, P·열 1, P·열 2)를 .zyx).
Vec3d LightVector(const shader::ShaderFloat4* info, const Vec3d& translated) noexcept {
    double values[3] = {};
    for (uint32 column = 0; column < 3; ++column) {
        const shader::ShaderFloat4& axis = info[1 + column];
        values[column] = translated.x * axis.x + translated.y * axis.y + translated.z * axis.z +
                         static_cast<double>(axis.w);
    }

    return Vec3d(values[2], values[1], values[0]);
}

} // namespace

// directional(거리 0)이 먼저, 나머지는 거리 순(같으면 행 순)으로 배정하고 같은 머티리얼은 slot
// 하나를 나누며, 상한을 넘은 새 머티리얼의 광원은 NoSlot이다. 행이 표 밖이거나 머티리얼이 null이면
// 거부다.
TEST(LightFunctionAtlas_SlotsFollowDistanceAndShare) {
    SystemAllocator allocator;
    Array<render::RenderMaterialId> slots(allocator);
    uint32 slotOfRow[6] = {};
    for (uint32& slot : slotOfRow) {
        slot = render::LightFunctionNoSlot;
    }

    render::LightFunctionCandidate candidates[] = {
        {0, Material(5), 400.0}, // 먼 point
        {1, Material(7), 0.0},   // directional
        {2, Material(5), 100.0}, // 가까운 spot — 머티리얼 5 공유
        {3, Material(9), 100.0}, // 같은 거리 — 행 순으로 2 뒤
        {4, Material(11), 900.0} // 상한 3을 넘는 새 머티리얼
    };
    auto overflow = render::AssignLightFunctionSlots(
        Span<render::LightFunctionCandidate>(candidates), 3, slots, Span<uint32>(slotOfRow));
    REQUIRE(overflow);
    CHECK(overflow.Value() == 1);
    REQUIRE(slots.Size() == 3);
    CHECK(slots[0] == Material(7));
    CHECK(slots[1] == Material(5));
    CHECK(slots[2] == Material(9));
    CHECK(slotOfRow[1] == 0);
    CHECK(slotOfRow[2] == 1);
    CHECK(slotOfRow[0] == 1);
    CHECK(slotOfRow[3] == 2);
    CHECK(slotOfRow[4] == render::LightFunctionNoSlot);
    CHECK(slotOfRow[5] == render::LightFunctionNoSlot);

    // 광원 상한 2: 가까운 둘(행 1·2)만 slot을 받고 나머지는 넘침으로 세지 않는다(53.1절 FU1).
    for (uint32& slot : slotOfRow) {
        slot = render::LightFunctionNoSlot;
    }

    auto limited = render::AssignLightFunctionSlots(
        Span<render::LightFunctionCandidate>(candidates), 3, slots, Span<uint32>(slotOfRow), 2);
    REQUIRE(limited);
    CHECK(limited.Value() == 0 && slots.Size() == 2);
    CHECK(slotOfRow[1] == 0 && slotOfRow[2] == 1);
    CHECK(slotOfRow[0] == render::LightFunctionNoSlot);
    CHECK(slotOfRow[3] == render::LightFunctionNoSlot);

    render::LightFunctionCandidate outside[] = {{6, Material(5), 0.0}};
    CHECK(render::AssignLightFunctionSlots(Span<render::LightFunctionCandidate>(outside), 3, slots,
                                           Span<uint32>(slotOfRow))
              .Error() == ErrorCode::InvalidArgument);
    render::LightFunctionCandidate empty[] = {{0, render::RenderMaterialId{}, 0.0}};
    CHECK(render::AssignLightFunctionSlots(Span<render::LightFunctionCandidate>(empty), 3, slots,
                                           Span<uint32>(slotOfRow))
              .Error() == ErrorCode::InvalidArgument);
}

// 정보 행: spot은 tan(바깥 원뿔), rect는 cone tan이 있을 때만, point·directional은 −1이다. 행렬은
// 카메라 기준 translated 위치를 광원 공간(.zyx — 위/Scale.X, 오른쪽/Scale.Y, 비추는
// 방향/Scale.Z)으로 옮긴다. slot은 (slice, 0.5/해상도, 0.5/해상도, 127/해상도)다.
TEST(LightFunctionAtlas_PacksUeLightInfo) {
    render::RenderLightDesc spot;
    spot.kind = render::RenderLightKind::Spot;
    spot.position = Vec3d(1000.0, 200.0, 300.0);
    // 비추는 방향 +X(desc.direction은 반대), 위 +Z — UE 광원 틀 그대로(Y = Z × X = +Y).
    spot.direction = Vec3d(-1.0, 0.0, 0.0);
    spot.tangent = Vec3d(0.0, 0.0, 1.0);
    spot.cosOuterCone = math::Cos(math::DegreesToRadians(30.0f));
    spot.lightFunctionScale = Vec3d(100.0, 200.0, 400.0);
    spot.lightFunctionFadeDistance = 5000.0f;
    spot.lightFunctionDisabledBrightness = 0.25f;
    const Vec3d camera(100.0, 0.0, 0.0);
    shader::ShaderFloat4 info[render::LightFunctionInfoFloat4Count];
    render::PackLightFunctionInfo(spot, camera, 5, 256, info);
    CHECK(info[0].x == 5000.0f && info[0].y == 0.25f);
    CHECK(info[0].z == static_cast<float>(render::RenderLightKind::Spot));
    CHECK(Near(info[0].w, math::Tan(math::DegreesToRadians(30.0f)), 1e-6f));
    // 광원에서 비추는 방향 800, 오른쪽 −60, 위 40만큼 떨어진 world 점이다.
    const Vec3d world = spot.position + Vec3d(800.0, -60.0, 40.0);
    const Vec3d light = LightVector(info, world - camera);
    CHECK(Near(static_cast<float>(light.x), 40.0f / 100.0f));
    CHECK(Near(static_cast<float>(light.y), -60.0f / 200.0f));
    CHECK(Near(static_cast<float>(light.z), 800.0f / 400.0f));
    CHECK(info[4].x == 5.0f);
    CHECK(Near(info[4].y, 0.5f / 256.0f, 0.0f) && Near(info[4].z, 0.5f / 256.0f, 0.0f));
    CHECK(Near(info[4].w, 127.0f / 256.0f, 0.0f));

    render::RenderLightDesc rect;
    rect.kind = render::RenderLightKind::Rect;
    CHECK(render::LightFunctionConeTan(rect) == render::LightFunctionNoConeTan);
    rect.lightFunctionConeTan = 0.5f;
    CHECK(render::LightFunctionConeTan(rect) == 0.5f);
    render::RenderLightDesc point;
    CHECK(render::LightFunctionConeTan(point) == render::LightFunctionNoConeTan);
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    CHECK(render::LightFunctionConeTan(sun) == render::LightFunctionNoConeTan);
}

// 광원 함수 slot은 IES 뒤 slice이고 slot 수가 배치 비교에 든다.
TEST(LightFunctionAtlas_SlicesFollowProfiles) {
    SystemAllocator allocator;
    render::LightProfileAtlasLayout left(allocator);
    render::LightProfileAtlasLayout right(allocator);
    left.resolution = render::LightProfileAtlasResolution;
    right.resolution = render::LightProfileAtlasResolution;
    const render::LightProfileAtlasSource profile{render::RenderTextureRef{SlotHandle{3, 1}}, 1};
    REQUIRE(render::AddLightProfileAtlasSource(left, profile));
    REQUIRE(render::AddLightProfileAtlasSource(right, profile));
    left.lightFunctions = 2;
    CHECK(left.FirstLightFunctionSlice() == 2);
    CHECK(left.SliceCount() == 4);
    CHECK(!render::SameLightProfileAtlasLayout(left, right));
    right.lightFunctions = 2;
    CHECK(render::SameLightProfileAtlasLayout(left, right));
}

} // namespace light_function_atlas_tests_file
