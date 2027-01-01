#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeLightRendererProperties.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <TestSupport/Test.h>

#include "EnginePlumeTestSupport.h"

// PU6c3 실행 설정 Sprite 사본 시험이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md
// 10.18.5·10.18.9절): 그리기 설정 사본, SubUV 수 규칙과 cutout 정점 수 오류(PUD434), 시스템 그리기
// 순서(PUD425 — 같은 hint는 이미터·렌더러 순), 매개변수·enabled·보이기 tag 리더.
namespace engine_plume_sprite_draw_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

namespace {

constexpr const char* SubUvError =
    "Plume sprite renderer {Renderer} SubUV size ({X}, {Y}) is not finite or does not fit int32";
constexpr const char* CutoutError =
    "Plume sprite renderer {Renderer} has {Vertices} cutout vertices for {Frames} SubUV frames; "
    "expected 0, 4 or 8 per frame";
constexpr int32 LateHint = 3;
constexpr int32 EarlyHint = -2;
constexpr uint32 Visibility = 7;

uint32 ErrorCount(BatchLogs& logs, const char* text) noexcept {
    (void)logs.logs.Pump();
    return logs.capture.Count(LogLevel::Error, text);
}

// 이미터 A(·B)에 렌더러 목록을 붙여 실행 설정을 만든다.
Result<SharedPtr<PlumeSystemRuntimeData>>
MakeWith(RuntimeSource& source, Span<const PlumeRendererProperties* const> a,
         Span<const PlumeRendererProperties* const> b) noexcept {
    PlumeSlotRenderers slots[2];
    slots[0].renderers = a;
    slots[1].renderers = b;
    PlumeSystemRuntimeInput input = source.Input();
    input.emitterRenderers =
        Span<const PlumeSlotRenderers>(slots, source.options.secondEmitter ? 2 : 1);
    input.renderDefaults.preciseMotionVectors = false;
    return MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
}

} // namespace

// 그리기 설정은 저장 값 그대로이고 SubUV 수는 축마다 잘라 1 이상, cutout 정점 수는 프레임당이다.
TEST(EnginePlume_SpriteDrawSettingsCopy) {
    HandOptions options;
    options.positions = true;
    RuntimeSource source(options);
    PlumeSpriteRendererProperties sprite(TestAllocator());
    sprite.sourceMode = PlumeRendererSourceMode::Emitter;
    sprite.alignment = PlumeSpriteAlignment::VelocityAligned;
    sprite.facing = PlumeSpriteFacing::FaceCameraPlane;
    sprite.pivotInUvSpace = Vec2d(0.25, 0.75);
    sprite.macroUvRadius = 12.0f;
    sprite.removeHmdRollInVr = true;
    sprite.castShadows = false;
    sprite.pixelCoverageMode = PlumePixelCoverageMode::EnabledRgb;
    sprite.pixelCoverageBlend = 0.5f;
    sprite.minFacingCameraBlendDistance = 10.0f;
    sprite.maxFacingCameraBlendDistance = 20.0f;
    sprite.sortMode = PlumeSortMode::CustomDescending;
    sprite.sortOnlyWhenTranslucent = false;
    sprite.sortPrecision = PlumeSortPrecision::High;
    sprite.subImageSize = Vec2d(2.9, 0.5);
    sprite.subImageBlend = false;
    sprite.enableCameraDistanceCulling = true;
    sprite.minCameraDistance = 5.0f;
    sprite.maxCameraDistance = 50.0f;
    sprite.rendererVisibility = Visibility;
    sprite.motionVectorSetting = PlumeRendererMotionVectorSetting::Disable;
    // 2 × 1 프레임에 프레임당 4 정점이다.
    for (int32 index = 0; index < 8; ++index) {
        REQUIRE(sprite.cutoutVertices.TryPushBack(Vec2(0.125f * static_cast<float>(index), 0.5f)));
    }

    const PlumeRendererProperties* list[] = {&sprite};
    auto made = MakeWith(source, list, {});
    REQUIRE(made);
    REQUIRE(made.Value()->spriteRenderers.Size() == 1);
    const PlumeSpriteDrawSettings& draw = made.Value()->spriteRenderers[0].settings;
    CHECK(draw.sourceMode == PlumeRendererSourceMode::Emitter);
    CHECK(draw.alignment == PlumeSpriteAlignment::VelocityAligned);
    CHECK(draw.facing == PlumeSpriteFacing::FaceCameraPlane);
    CHECK(draw.pivotInUvSpace == Vec2d(0.25, 0.75));
    CHECK(draw.macroUvRadius == 12.0f);
    CHECK(draw.removeHmdRollInVr);
    CHECK(!draw.castShadows);
    CHECK(draw.includeInHitProxy);
    CHECK(draw.pixelCoverageMode == PlumePixelCoverageMode::EnabledRgb);
    CHECK(draw.pixelCoverageBlend == 0.5f);
    CHECK(draw.minFacingCameraBlendDistance == 10.0f);
    CHECK(draw.maxFacingCameraBlendDistance == 20.0f);
    CHECK(draw.sortMode == PlumeSortMode::CustomDescending);
    CHECK(!draw.sortOnlyWhenTranslucent);
    CHECK(draw.sortPrecision == PlumeSortPrecision::High);
    CHECK(draw.subImagesX == 2);
    CHECK(draw.subImagesY == 1);
    CHECK(!draw.subImageBlend);
    CHECK(draw.enableCameraDistanceCulling);
    CHECK(draw.minCameraDistance == 5.0f);
    CHECK(draw.maxCameraDistance == 50.0f);
    CHECK(draw.rendererVisibility == Visibility);
    CHECK(draw.motionVectorSetting == PlumeRendererMotionVectorSetting::Disable);
    CHECK(draw.cutoutVertexCount == 4);
    REQUIRE(draw.cutoutVertices.Size() == 8);
    CHECK(draw.cutoutVertices[7] == Vec2(0.875f, 0.5f));
}

// SubUV 수가 비유한·int32 밖이면 InvalidArgument, cutout 정점 수가 프레임마다 0·4·8로 나뉘지
// 않으면 CorruptData다(Error 하나씩 — PUD434).
TEST(EnginePlume_SpriteDrawSettingsErrors) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    {
        RuntimeSource source;
        PlumeSpriteRendererProperties sprite(TestAllocator());
        sprite.subImageSize = Vec2d(platform::PlatformMath::QuietNaN<double>(), 1.0);
        const PlumeRendererProperties* list[] = {&sprite};
        auto made = MakeWith(source, list, {});
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
        CHECK(ErrorCount(logs, SubUvError) == 1);
    }

    {
        RuntimeSource source;
        PlumeSpriteRendererProperties sprite(TestAllocator());
        sprite.subImageSize = Vec2d(1.0, 1.0e12);
        const PlumeRendererProperties* list[] = {&sprite};
        auto made = MakeWith(source, list, {});
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
        CHECK(ErrorCount(logs, SubUvError) == 2);
    }

    // 프레임 하나에 정점 셋, 2 × 2 프레임에 정점 여덟(프레임당 2)은 손상이다.
    const struct {
        double x;
        double y;
        int32 vertices;
    } bad[] = {{1.0, 1.0, 3}, {2.0, 2.0, 8}, {1.0, 1.0, 12}};
    uint32 expected = 0;
    for (const auto& row : bad) {
        RuntimeSource source;
        PlumeSpriteRendererProperties sprite(TestAllocator());
        sprite.subImageSize = Vec2d(row.x, row.y);
        for (int32 index = 0; index < row.vertices; ++index) {
            REQUIRE(sprite.cutoutVertices.TryPushBack(Vec2(0.0f, 0.0f)));
        }

        const PlumeRendererProperties* list[] = {&sprite};
        auto made = MakeWith(source, list, {});
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::CorruptData);
        CHECK(ErrorCount(logs, CutoutError) == ++expected);
    }

    // 2 × 2 프레임에 정점 32개(프레임당 8)는 된다.
    RuntimeSource source;
    PlumeSpriteRendererProperties sprite(TestAllocator());
    sprite.subImageSize = Vec2d(2.0, 2.0);
    for (int32 index = 0; index < 32; ++index) {
        REQUIRE(sprite.cutoutVertices.TryPushBack(Vec2(0.0f, 0.0f)));
    }

    const PlumeRendererProperties* list[] = {&sprite};
    auto made = MakeWith(source, list, {});
    REQUIRE(made);
    CHECK(made.Value()->spriteRenderers[0].settings.cutoutVertexCount == 8);
}

// 시스템 그리기 순서는 모든 종류의 렌더러를 sortOrderHint 오름차순, 같으면 이미터 slot·렌더러
// 번호 순으로 늘어놓고 Sprite 원소가 그 자리를 갖는다(PUD425). 원소는 종류·종류 목록 안 번호를
// 가진다(PU7e1b).
TEST(EnginePlume_SpriteDrawOrder) {
    HandOptions options;
    options.secondEmitter = true;
    RuntimeSource source(options);
    PlumeSpriteRendererProperties late(TestAllocator());
    late.sortOrderHint = LateHint;
    PlumeSpriteRendererProperties sameA(TestAllocator());
    PlumeSpriteRendererProperties sameB(TestAllocator());
    PlumeLightRendererProperties light(TestAllocator());
    light.sortOrderHint = EarlyHint;
    PlumeSpriteRendererProperties sameOther(TestAllocator());
    // 이미터 A: late(0)·sameA(1)·light(2)·sameB(3), 이미터 B: sameOther(0).
    const PlumeRendererProperties* a[] = {&late, &sameA, &light, &sameB};
    const PlumeRendererProperties* b[] = {&sameOther};
    auto made = MakeWith(source, a, b);
    REQUIRE(made);
    const PlumeSystemRuntimeData& data = *made.Value();
    REQUIRE(data.rendererDrawOrder.Size() == 5);
    // 원소마다 종류와 그 종류 목록 안 번호다(10.21.2절).
    const struct {
        uint32 emitter;
        uint32 renderer;
        PlumeRendererKind kind;
        uint32 index;
    } order[] = {{0, 2, PlumeRendererKind::Light, 0},
                 {0, 1, PlumeRendererKind::Sprite, 1},
                 {0, 3, PlumeRendererKind::Sprite, 2},
                 {1, 0, PlumeRendererKind::Sprite, 3},
                 {0, 0, PlumeRendererKind::Sprite, 0}};
    for (usize index = 0; index < 5; ++index) {
        CHECK(data.rendererDrawOrder[index].emitter == order[index].emitter);
        CHECK(data.rendererDrawOrder[index].renderer == order[index].renderer);
        CHECK(data.rendererDrawOrder[index].kind == order[index].kind);
        CHECK(data.rendererDrawOrder[index].index == order[index].index);
    }

    REQUIRE(data.spriteRenderers.Size() == 4);
    const struct {
        uint32 emitter;
        uint32 renderer;
        uint32 drawOrder;
    } sprites[] = {{0, 0, 4}, {0, 1, 1}, {0, 3, 2}, {1, 0, 3}};
    for (usize index = 0; index < 4; ++index) {
        const PlumeRuntimeSpriteRenderer& sprite = data.spriteRenderers[index];
        CHECK(sprite.emitter == sprites[index].emitter);
        CHECK(sprite.renderer == sprites[index].renderer);
        CHECK(sprite.drawOrder == sprites[index].drawOrder);
    }
}

// 리더: Emitter 소스의 매개변수 binding은 리더 원소가 되고, enabled·보이기 tag binding은 입자가
// 아닌 이름일 때만 원소 하나다(입자 tag는 열).
TEST(EnginePlume_SpriteDrawReaders) {
    HandOptions options;
    options.positions = true;
    RuntimeSource source(options);
    PlumeSpriteRendererProperties particles(TestAllocator());
    REQUIRE(PlumeSetBindingName(particles.rendererVisibilityTagBinding, "Particles.Tag",
                                PlumeRendererSourceMode::Particles, "A"));
    PlumeSpriteRendererProperties emitter(TestAllocator());
    emitter.sourceMode = PlumeRendererSourceMode::Emitter;
    REQUIRE(PlumeSetBindingName(emitter.enabledBinding, "User.Visible",
                                PlumeRendererSourceMode::Emitter, "A"));
    REQUIRE(PlumeSetBindingName(emitter.rendererVisibilityTagBinding, "User.State",
                                PlumeRendererSourceMode::Emitter, "A"));
    const PlumeRendererProperties* list[] = {&particles, &emitter};
    auto made = MakeWith(source, list, {});
    REQUIRE(made);
    const PlumeSystemRuntimeData& data = *made.Value();
    REQUIRE(data.spriteRenderers.Size() == 2);
    const PlumeRuntimeSpriteRenderer& first = data.spriteRenderers[0];
    CHECK(first.layout.VisibilityTagColumn() == 0);
    CHECK(first.layout.VisibilityTagBinding().name.IsEmpty());
    CHECK(first.visibilityTag.Count() == 0);
    CHECK(first.enabled.Count() == 0);
    CHECK(first.parameters.Count() == first.layout.ParameterBindings().Size());

    const PlumeRuntimeSpriteRenderer& second = data.spriteRenderers[1];
    CHECK(second.layout.VisibilityTagColumn() == PlumeNoColumn);
    CHECK(second.layout.VisibilityTagBinding().name.View() == "User.State");
    CHECK(second.visibilityTag.Count() == 1);
    CHECK(second.enabled.Count() == 1);
    CHECK(second.parameters.Count() == PlumeSpriteLayoutDefaultSlotCount);
}

} // namespace engine_plume_sprite_draw_tests_file
