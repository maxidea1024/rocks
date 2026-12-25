#include "InstanceGroupBench.h"
#include "RadiaTestScene.h"
#include "RendererTestInstances.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector4.h>
#include <Platform/Memory.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RadiaCaptureDraws.h>
#include <Renderer/RadiaCardView.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>

// Radia 카드 캡처의 CPU 쪽 시험이다(Docs/Design/Renderer 37.5g절 5): 페이지마다의 카메라와 View
// 상수, 인스턴스마다 모은 그리기.
using namespace rocks;
using namespace rocks::render;

namespace radia_card_capture_tests_file {

using renderer_test::GroupAddOf;
using renderer_test::GroupChanges;
using renderer_test::GroupId;
using renderer_test::GroupLocal;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;
using renderer_test::InstanceAddOf;
using renderer_test::RadiaBench;
using renderer_test::TranslationOf;

constexpr double ClipTolerance = 1.0e-5;

RadiaCapture CaptureOf(RadiaCardRect rect) noexcept {
    RadiaCapture capture;
    capture.cardRect = rect;
    capture.source = RadiaAtlasRect{128, 64, 64, 32};
    return capture;
}

// 카드 가운데에서 카드 축마다 (x, y, z) × 반 크기만큼 옮긴 world 위치다.
Vec3d CardPoint(const RadiaCard& card, double x, double y, double z) noexcept {
    return card.origin + Vec3d(card.axisX) * (x * static_cast<double>(card.halfExtent.x)) +
           Vec3d(card.axisY) * (y * static_cast<double>(card.halfExtent.y)) +
           Vec3d(card.axisZ) * (z * static_cast<double>(card.halfExtent.z));
}

Vec3d ClipOf(const RadiaCardView& view, const Vec3d& world) noexcept {
    return view.translatedWorldToClip.TransformPoint(world - view.cameraLocation);
}

bool IsNear(double value, double expected, double tolerance = ClipTolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

bool SameMatrix(const shader::ShaderFloat4x4& a, const shader::ShaderFloat4x4& b) noexcept {
    return platform::MemoryEquals(&a, &b, sizeof(a));
}

// 카드 상자가 화면 창과 깊이 구간에 꼭 맞고, 뒤집힌 변환에서도 카드 축의 방향이 그대로다.
TEST(RadiaCardView_MapsTheCardBox) {
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7);
    const Vec3d position(12345678.25, -8765432.5, 54321.0);
    const Mat4d cases[] = {
        TranslationOf(10.0, 20.0, 30.0),
        Mat4d::Scale(Vec3d(3.0, 0.5, 1.5)) * MakeRotation(turn) * Mat4d::Translation(position),
        Mat4d::Scale(Vec3d(-2.0, 1.0, 1.0)) * MakeRotation(turn) * Mat4d::Translation(-position)};
    for (const Mat4d& matrix : cases) {
        RadiaBench bench;
        REQUIRE(bench.ready);
        bench.view.origin = matrix.GetTranslation();
        REQUIRE(bench.Add(InstanceAddOf(0, matrix)));
        const uint32 index = bench.radia.MeshCardsOf(0);
        REQUIRE(index != NoRadiaMeshCards);
        const RadiaMeshCards& owner = bench.radia.MeshCards(index);
        for (uint32 number = 0; number < owner.cardCount; ++number) {
            const RadiaCard& card = bench.radia.Card(owner.firstCard + number);
            const RadiaCardView view =
                MakeRadiaCardView(card, CaptureOf(RadiaCardRect{0.0f, 0.0f, 1.0f, 1.0f}));
            for (const double x : {-1.0, 0.25, 1.0}) {
                for (const double y : {-1.0, 0.5, 1.0}) {
                    const Vec3d front = ClipOf(view, CardPoint(card, x, y, 1.0));
                    const Vec3d back = ClipOf(view, CardPoint(card, x, y, -1.0));
                    CHECK(IsNear(front.x, x) && IsNear(front.y, y));
                    CHECK(IsNear(back.x, x) && IsNear(back.y, y));
                    // reversed-Z이고, 물러난 만큼 앞뒤에 여유가 있다.
                    CHECK(front.z < 1.0 && front.z > 0.99);
                    CHECK(back.z > 0.0 && back.z < 0.01);
                }
            }

            const Vec3d point = CardPoint(card, 0.3, -0.6, 0.2);
            const Vec3d restored = view.clipToTranslatedWorld.TransformPoint(ClipOf(view, point)) +
                                   view.cameraLocation;
            CHECK((restored - point).Length() < 1.0e-3);
            const Vec3d local = view.translatedWorldToView.TransformPoint(Vec3d(card.axisZ));
            CHECK((local - Vec3d(0.0, 0.0, -1.0)).Length() < 1.0e-6);
        }
    }
}

// 이웃한 페이지는 경계를 나눠 갖고, 카드의 위쪽이 v = 0이다.
TEST(RadiaCardView_PagesTileTheCard) {
    RadiaBench bench;
    REQUIRE(bench.ready && bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    const RadiaCard& card = bench.radia.Card(0);
    const RadiaCardView left =
        MakeRadiaCardView(card, CaptureOf(RadiaCardRect{0.0f, 0.0f, 0.5f, 0.25f}));
    const RadiaCardView right =
        MakeRadiaCardView(card, CaptureOf(RadiaCardRect{0.5f, 0.25f, 1.0f, 0.75f}));
    const Vec3d corner = CardPoint(card, 0.0, 0.5, 0.0);
    const Vec3d inLeft = ClipOf(left, corner);
    const Vec3d inRight = ClipOf(right, corner);
    CHECK(IsNear(inLeft.x, 1.0) && IsNear(inLeft.y, -1.0));
    CHECK(IsNear(inRight.x, -1.0) && IsNear(inRight.y, 1.0));
    const Vec3d topLeft = ClipOf(left, CardPoint(card, -1.0, 1.0, 0.0));
    CHECK(IsNear(topLeft.x, -1.0) && IsNear(topLeft.y, 1.0));
    CHECK(left.rect == (RadiaAtlasRect{128, 64, 64, 32}));
}

// 카드 앞면을 조금 벗어난 표면도 잘리지 않는다.
TEST(RadiaCardView_KeepsTheFrontFace) {
    RadiaBench bench;
    REQUIRE(bench.ready && bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    const RadiaCard& card = bench.radia.Card(0);
    const RadiaCardView view =
        MakeRadiaCardView(card, CaptureOf(RadiaCardRect{0.0f, 0.0f, 1.0f, 1.0f}));
    const Vec3d outside = CardPoint(card, 0.0, 0.0, 1.0) + Vec3d(card.axisZ) * 0.005;
    CHECK(ClipOf(view, outside).z <= 1.0);
}

TEST(RadiaCardView_FillsTheViewConstants) {
    RadiaBench bench;
    REQUIRE(bench.ready && bench.Add(InstanceAddOf(0, TranslationOf(100.0))));
    const RadiaCardView view =
        MakeRadiaCardView(bench.radia.Card(0), CaptureOf(RadiaCardRect{0.0f, 0.0f, 1.0f, 0.5f}));
    ViewConstants scene;
    scene.time = 5.0f;
    scene.stateFrameIndex = 9;
    scene.msaaSampleCount = 4;
    scene.viewFlags = 1;
    scene.materialTextureMipBias = -1.0f;
    scene.temporalAaParams = {3.0f, 8.0f, 0.25f, -0.25f};
    scene.reflectionCaptureParameters.x = 1;
    ViewConstants out;
    MakeRadiaCardViewConstants(view, 640, 0.0625f, scene, out);
    // view와 상관없는 값은 장면의 것이다.
    CHECK(out.time == 5.0f && out.stateFrameIndex == 9);
    CHECK(out.msaaSampleCount == 1 && out.viewFlags == 0 && out.materialTextureMipBias == 0.0f);
    CHECK(out.temporalAaParams.y == 1.0f && out.temporalAaParams.z == 0.0f);
    CHECK(out.reflectionCaptureParameters.x == 0u);
    CHECK(out.preExposure == 0.0625f && out.oneOverPreExposure == 16.0f);
    CHECK(out.renderSize.x == 64.0f && out.renderSize.y == 32.0f);
    CHECK(out.viewRectMin.x == 128.0f && out.viewRectMin.y == 64.0f);
    CHECK(out.invBufferSize.x == 1.0f / 640.0f);
    CHECK(SameMatrix(out.translatedWorldToClip, ToShaderMatrix(view.translatedWorldToClip)));
    CHECK(SameMatrix(out.translatedWorldToClip, out.translatedWorldToClipNoJitter));
    CHECK(SameMatrix(out.translatedWorldToClip, out.prevTranslatedWorldToClip));
    CHECK(SameMatrix(out.viewToTranslatedWorld, out.cameraViewToTranslatedWorld));
    // 장치 깊이 1은 카메라의 자리이고 0은 뒷면이다.
    const auto depthOf = [&](float deviceZ) noexcept {
        const shader::ShaderFloat4& transform = out.invDeviceZToWorldZTransform;
        return deviceZ * transform.x + transform.y + 1.0f / (deviceZ * transform.z - transform.w);
    };
    CHECK(math::Abs(depthOf(1.0f)) < 1.0e-3f);
    const float depth = 2.0f * bench.radia.Card(0).halfExtent.z;
    CHECK(math::Abs(depthOf(0.0f) - depth) < 0.05f);
}

// 한 인스턴스의 페이지들은 묶음을 함께 쓴다.
TEST(RadiaCaptureDraws_GroupsThePagesOfAnInstance) {
    RadiaBench bench;
    REQUIRE(bench.ready);
    GpuSceneDesc gpuDesc;
    gpuDesc.capacity = 16;
    gpuDesc.frameSlots = 2;
    GpuScene gpuScene(bench.allocator, gpuDesc);
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0)),
                                      InstanceAddOf(1, TranslationOf(500.0)),
                                      InstanceAddOf(2, TranslationOf(-500.0))};
    REQUIRE(bench.Add(adds));
    REQUIRE(gpuScene.Update(bench.scene, bench.meshes, bench.frame));
    RadiaCaptureDraws draws(bench.allocator);
    REQUIRE(BuildRadiaCaptureDraws(bench.radia, bench.scene, gpuScene, nullptr, bench.allocator,
                                   draws));
    const Span<const RadiaCapture> captures = bench.radia.SurfaceCache().Captures();
    REQUIRE(captures.Size() == 18 && draws.captures.Size() == 18);
    REQUIRE(draws.rows.Size() == 3);
    CHECK(draws.skipped == 0);
    uint32 next = 0;
    uint32 seen = 0;
    for (uint32 number = 0; number < 3; ++number) {
        const RadiaCaptureRow& row = draws.rows[number];
        CHECK(row.instance.row == number && !row.pending);
        CHECK(row.firstCapture == next && row.captureCount == 6);
        next += row.captureCount;
        for (uint32 index = row.firstCapture; index < next; ++index) {
            const uint32 capture = draws.captures[index];
            const RadiaCard& card = bench.radia.Card(captures[capture].card);
            CHECK(bench.radia.MeshCards(card.meshCards).instance == row.instance);
            CHECK((seen & (1u << capture)) == 0);
            seen |= 1u << capture;
        }

        REQUIRE(row.batchCount == 1);
        const InstanceBatch& batch = draws.batches[row.firstBatch];
        CHECK(batch.count == 1);
        CHECK(draws.indices[batch.offset] == gpuScene.GpuRowOf(number));
    }

    CHECK(seen == (1u << 18) - 1);

    // 찍을 것이 없으면 비운다.
    REQUIRE(bench.Apply());
    REQUIRE(BuildRadiaCaptureDraws(bench.radia, bench.scene, gpuScene, nullptr, bench.allocator,
                                   draws));
    CHECK(draws.captures.IsEmpty() && draws.rows.IsEmpty() && draws.batches.IsEmpty() &&
          draws.indices.IsEmpty());
}

// 묶음의 카드는 그 카드를 가진 인스턴스 하나만 그려 찍는다.
TEST(RadiaCaptureDraws_DrawOneInstanceOfAGroup) {
    RadiaBench bench;
    REQUIRE(bench.ready);
    GpuSceneDesc gpuDesc;
    gpuDesc.capacity = 1024;
    gpuDesc.frameSlots = 2;
    GpuScene gpuScene(bench.allocator, gpuDesc);
    // 첫 chunk의 둘과, 둘째 chunk의 거울상 하나다.
    constexpr uint32 Slots[] = {0, 7, 69};
    GroupUpdate update(bench.allocator, GroupId(0), GroupValues(70));
    update.Spawn(Slots[0], GroupLocalAt(0.0, 0.0, 0.0));
    update.Spawn(Slots[1], GroupLocalAt(500.0, 0.0, 0.0));
    update.Spawn(Slots[2], GroupLocal(Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) *
                                      Mat4d::Translation(Vec3d(-500.0, 0.0, 0.0))));
    const RenderInstanceAdd add = GroupAddOf(0, TranslationOf(0.0));
    REQUIRE(bench.Apply(GroupChanges(update.View(), &add)));
    REQUIRE(gpuScene.Update(bench.scene, bench.meshes, bench.frame));
    RadiaCaptureDraws draws(bench.allocator);
    REQUIRE(BuildRadiaCaptureDraws(bench.radia, bench.scene, gpuScene, nullptr, bench.allocator,
                                   draws));
    const Span<const RadiaCapture> captures = bench.radia.SurfaceCache().Captures();
    REQUIRE(captures.Size() == 18 && draws.captures.Size() == 18 && draws.rows.Size() == 3);
    CHECK(draws.skipped == 0 && draws.indices.Size() == 3);
    uint32 seen = 0;
    for (const RadiaCaptureRow& row : draws.rows) {
        CHECK(row.instance.row == 0 && !row.pending && !row.polyte && row.captureCount == 6);
        for (uint32 index = row.firstCapture; index < row.firstCapture + row.captureCount;
             ++index) {
            const RadiaCard& card = bench.radia.Card(captures[draws.captures[index]].card);
            CHECK(bench.radia.MeshCards(card.meshCards).instance == row.instance);
        }

        REQUIRE(row.batchCount == 1);
        const InstanceBatch& batch = draws.batches[row.firstBatch];
        CHECK(batch.count == 1);
        CHECK(draws.indices[batch.offset] == gpuScene.GroupRowsOf(0).first + row.instance.slot);
        for (uint32 number = 0; number < 3; ++number) {
            seen |= row.instance.slot == Slots[number] ? 1u << number : 0u;
        }
    }

    CHECK(seen == 7);
}

// GPU 행이 아직 없는 인스턴스는 그리지 못한다고 알린다.
TEST(RadiaCaptureDraws_ReportsRowsThatAreNotReady) {
    RadiaBench bench;
    REQUIRE(bench.ready);
    GpuSceneDesc gpuDesc;
    gpuDesc.capacity = 16;
    gpuDesc.frameSlots = 2;
    GpuScene gpuScene(bench.allocator, gpuDesc);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    RadiaCaptureDraws draws(bench.allocator);
    REQUIRE(BuildRadiaCaptureDraws(bench.radia, bench.scene, gpuScene, nullptr, bench.allocator,
                                   draws));
    REQUIRE(draws.rows.Size() == 1);
    CHECK(draws.rows[0].pending && draws.rows[0].captureCount == 6 &&
          draws.rows[0].batchCount == 0);
}

} // namespace radia_card_capture_tests_file
