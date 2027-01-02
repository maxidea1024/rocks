#include "UiRenderTestBench.h"

#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineCreationLog.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/UiSceneExtract.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiLaneRenderer.h>
#include <UiRender/UiShaderTypes.h>
#include <string.h>

// 게임 lane 쪽 UI 렌더러 시험이다(Docs/Design/UiToolkit 18.4·18.7절 — lane 분리). draw buffer를
// 프레임 arena로 복사한 packet이 원본과 독립인지, 텍스처 id가 렌더 handle·sampling으로 바뀌는지,
// 장면 packet이 한 번만 옮겨지고 부서지는지, 텍스처 생성·크기 변경·해제가 lane 작업으로 가는지
// 단언한다. 장치 기록(그래프 pass)은 UiDemo self-test가 실제 장치로 본다. 보관 형식 묶음(45.7절
// SH-F3)은 기록 장치와 이름 slot을 채운 시험 셰이더 집합으로 그래프까지 돌려 본다.

namespace rocks::ui {

namespace {

using render::testing::RecordingDevice;

// 장면 packet의 소멸 횟수다(시험 안에서만 센다).
int laneScenesDestroyed = 0;

struct LaneScene {
    uint32 value = 0;
    bool live = true;

    explicit LaneScene(uint32 v) noexcept : value(v) {
    }

    LaneScene(LaneScene&& other) noexcept : value(other.value), live(other.live) {
        other.live = false;
    }

    LaneScene& operator=(LaneScene&&) = delete;

    ~LaneScene() noexcept {
        if (live) {
            ++laneScenesDestroyed;
        }
    }
};

void RecordLaneScene(UiScenePassContext&, LaneScene&) noexcept {
}

Result<void> BuildBoxes(DrawBatch& batch, Allocator& allocator, UiTextureId texture,
                        uint32 count) noexcept {
    PaintList list(allocator);
    for (uint32 index = 0; index < count; ++index) {
        Brush brush;
        brush.mode = BrushMode::Image;
        brush.resource = texture;
        const auto geometry =
            Geometry::Root({4, 4}, {1, 0, 0, 1, static_cast<float>(index) * 8.0f, 0});
        if (auto added = list.TryAddBrush(geometry, brush, {1, 1, 1, 1}, 0); !added) {
            return added;
        }
    }

    return batch.Build(list);
}

} // namespace

} // namespace rocks::ui

ROCKS_LANE_TRANSFERABLE(rocks::ui::LaneScene);

namespace rocks::ui {

TEST(UiRender_InitialUploadTracksGraphicsFence) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        bench.device.HoldCompletions(true);
        constexpr uint8 pixels[] = {127, 63, 31, 255};
        UiTextureDesc desc{.width = 1, .height = 1, .trackInitialUpload = true};
        // 생성 전 제출 지점이다. 아래 질의가 생성 작업 전(Pending)이든 뒤(묶음 제출 게시)든 제출은
        // 모두 합쳐 하나다.
        const graphics::GpuFencePoint before = bench.device.LastSubmittedFence();
        auto image = renderer.CreateTexture(desc, pixels);
        REQUIRE(image);
        auto pending = renderer.IsInitialUploadComplete(image.Value());
        REQUIRE(pending);
        CHECK(!pending.Value());

        // 만든 뒤 handle은 Ready이고, 제출 전 질의가 묶음 제출을 게시한다(아직 끝나지 않음 —
        // false).
        REQUIRE(bench.Settle());
        auto unsubmitted = renderer.IsInitialUploadComplete(image.Value());
        REQUIRE(unsubmitted);
        CHECK(!unsubmitted.Value());
        REQUIRE(bench.Settle());
        auto submitted = bench.device.LastSubmittedFence();
        REQUIRE(!submitted.IsNull());
        CHECK(submitted.value == before.value + 1);
        auto inFlight = renderer.IsInitialUploadComplete(image.Value());
        REQUIRE(inFlight);
        CHECK(!inFlight.Value());

        bench.device.Complete(submitted.value);
        auto ready = renderer.IsInitialUploadComplete(image.Value());
        REQUIRE(ready);
        CHECK(ready.Value());
        renderer.ReleaseTexture(image.Value());
        CHECK(renderer.IsInitialUploadComplete(image.Value()).Error() == ErrorCode::NotFound);

        bench.device.HoldCompletions(false);
        bench.device.SetCreateTextureError(ErrorCode::OutOfMemory);
        auto failing = renderer.CreateTexture(desc, pixels);
        REQUIRE(failing);
        REQUIRE(bench.Settle());
        CHECK(renderer.IsInitialUploadComplete(failing.Value()).Error() == ErrorCode::OutOfMemory);
        renderer.ReleaseTexture(failing.Value());
    }

    REQUIRE(bench.lane.Shutdown());
}

TEST(UiRender_InitialUploadDropsReadyOnDeviceLoss) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        constexpr uint8 pixel[] = {255, 255, 255, 255};
        auto image =
            renderer.CreateTexture({.width = 1, .height = 1, .trackInitialUpload = true}, pixel);
        REQUIRE(image);
        REQUIRE(bench.Settle());
        // 첫 질의가 묶음 제출을 게시한다.
        auto unsubmitted = renderer.IsInitialUploadComplete(image.Value());
        REQUIRE(unsubmitted && !unsubmitted.Value());
        REQUIRE(bench.Settle());
        auto ready = renderer.IsInitialUploadComplete(image.Value());
        REQUIRE(ready && ready.Value());

        bench.device.InjectLost();
        CHECK(renderer.IsDeviceLost());
        CHECK(renderer.IsInitialUploadComplete(image.Value()).Error() == ErrorCode::Destroyed);
        renderer.ReleaseTexture(image.Value());
    }

    (void)bench.lane.Shutdown();
    CHECK(!bench.lane.Stats().running);
}

// 추적 텍스처 여럿은 제출 하나로 묶이고(텍스처마다 제출하지 않는다 — RenderBase 5.6절 개정 74),
// 그 제출이 끝나면 모두 완료다. 묶음 제출 뒤에 만든 텍스처는 다음 질의가 다시 게시한다.
TEST(UiRender_InitialUploadsShareOneSubmit) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        bench.device.HoldCompletions(true);
        constexpr uint8 pixel[] = {10, 20, 30, 255};
        constexpr usize TrackedCount = 8;
        UiTextureId images[TrackedCount];
        for (UiTextureId& image : images) {
            auto created = renderer.CreateTexture(
                {.width = 1, .height = 1, .trackInitialUpload = true}, pixel);
            REQUIRE(created);
            image = created.Value();
        }

        REQUIRE(bench.Settle());
        const graphics::GpuFencePoint before = bench.device.LastSubmittedFence();
        for (const UiTextureId image : images) {
            auto done = renderer.IsInitialUploadComplete(image);
            REQUIRE(done);
            CHECK(!done.Value());
        }

        REQUIRE(bench.Settle());
        const graphics::GpuFencePoint submitted = bench.device.LastSubmittedFence();
        CHECK(submitted.value == before.value + 1);
        bench.device.Complete(submitted.value);
        for (const UiTextureId image : images) {
            auto done = renderer.IsInitialUploadComplete(image);
            REQUIRE(done);
            CHECK(done.Value());
        }

        // 묶음 뒤에 만든 텍스처는 새 묶음이다.
        auto late =
            renderer.CreateTexture({.width = 1, .height = 1, .trackInitialUpload = true}, pixel);
        REQUIRE(late);
        REQUIRE(bench.Settle());
        auto lateFirst = renderer.IsInitialUploadComplete(late.Value());
        REQUIRE(lateFirst && !lateFirst.Value());
        REQUIRE(bench.Settle());
        const graphics::GpuFencePoint lateSubmitted = bench.device.LastSubmittedFence();
        CHECK(lateSubmitted.value == submitted.value + 1);
        bench.device.Complete(lateSubmitted.value);
        auto lateDone = renderer.IsInitialUploadComplete(late.Value());
        REQUIRE(lateDone && lateDone.Value());
        bench.device.HoldCompletions(false);
        for (const UiTextureId image : images) {
            renderer.ReleaseTexture(image);
        }

        renderer.ReleaseTexture(late.Value());
    }

    REQUIRE(bench.lane.Shutdown());
}

// 묶음 제출 전에 놓은 추적 텍스처는 Retire보다 먼저 업로드가 제출된다(리뷰 — 장치 Retire의 마지막
// 사용은 그때까지 제출한 fence다).
TEST(UiRender_ReleaseSubmitsTrackedUploadsFirst) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        constexpr uint8 pixel[] = {1, 2, 3, 255};
        const graphics::GpuFencePoint before = bench.device.LastSubmittedFence();
        auto image =
            renderer.CreateTexture({.width = 1, .height = 1, .trackInitialUpload = true}, pixel);
        REQUIRE(image);
        renderer.ReleaseTexture(image.Value());
        REQUIRE(bench.Settle());
        CHECK(bench.device.LastSubmittedFence().value == before.value + 1);
    }

    REQUIRE(bench.lane.Shutdown());
}

TEST(UiRender_LaneRendererCopiesDrawBufferIndependently) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        const uint8 mask[4 * 4]{};
        auto texture = renderer.CreateTexture({.width = 4,
                                               .height = 4,
                                               .format = UiTextureFormat::R8,
                                               .usage = UiTextureUsage::Dynamic,
                                               .sampling = UiTextureSampling::Mask},
                                              mask);
        auto target = renderer.CreateRenderTarget(32, 16, UiTextureSampling::Image);
        REQUIRE(texture && target);
        REQUIRE(bench.Settle());
        DrawBatch batch(bench.allocator);
        REQUIRE(BuildBoxes(batch, bench.allocator, texture.Value(), 2));
        UiDrawBuffer buffer(bench.allocator);
        // 머티리얼 시간은 Clear를 넘어 남고(호스트가 프레임마다 넣는다) 대상마다 복사된다(41.11절
        // b3b 10항).
        buffer.SetMaterialTime({1.5f, 2.5f, 0.25f});
        buffer.Clear();
        REQUIRE(buffer.AddOffscreen(target.Value(), 32, 16, {0, 0, 0, 1}, batch));
        FrameArena arena(bench.allocator);
        auto packet = renderer.RecordWindows(arena, buffer);
        REQUIRE(packet);
        REQUIRE(packet.Value().Targets().Size() == 1);
        const UiFrameTarget& copy = packet.Value().Targets()[0];
        CHECK(copy.renderTarget == renderer.HandleOf(target.Value()));
        CHECK(copy.window.IsNull() && copy.width == 32 && copy.height == 16);
        CHECK(copy.materialTime.time == 1.5f && copy.materialTime.realTime == 2.5f &&
              copy.materialTime.deltaTime == 0.25f);
        REQUIRE(copy.batch.commands.Size() == batch.Commands().Size());
        REQUIRE(copy.batch.vertices.Size() == batch.Vertices().Size());
        // 명령의 텍스처 id는 렌더 handle과 sampling으로 바뀐다.
        CHECK(copy.batch.textures[0].handle == renderer.HandleOf(texture.Value()));
        CHECK(copy.batch.textures[0].sampling == UiTextureSampling::Mask);
        // 복사본은 프레임 arena에 있다: 원본 batch를 다시 만들어도 바뀌지 않는다(18.7절 lane 분리).
        const usize vertices = copy.batch.vertices.Size();
        const Vec2 first = copy.batch.vertices[0].position;
        REQUIRE(BuildBoxes(batch, bench.allocator, texture.Value(), 5));
        CHECK(batch.Vertices().Size() != vertices);
        CHECK(copy.batch.vertices.Size() == vertices);
        CHECK(copy.batch.vertices[0].position == first);
        CHECK(copy.batch.vertices.Data() != batch.Vertices().Data());
        renderer.ReleaseTexture(texture.Value());
        renderer.ReleaseTexture(target.Value());
        CHECK(renderer.LiveTextures() == 0);
    }

    REQUIRE(bench.lane.Shutdown());
    CHECK(bench.lane.Handles().Count() == 0);
}

TEST(UiRender_LaneRendererMovesScenePacketsOnce) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    laneScenesDestroyed = 0;
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        auto scene =
            renderer.CreateRenderTarget(8, 8, UiTextureSampling::Image, UiTargetBlendSpace::Linear);
        auto target = renderer.CreateRenderTarget(8, 8, UiTextureSampling::Image);
        REQUIRE(scene && target);
        DrawBatch batch(bench.allocator);
        UiDrawBuffer buffer(bench.allocator);
        // 장면은 선형 값을 내므로 감마 타깃에 쌓은 장면 pass는 프레임을 거부한다(53.8절 1항).
        {
            FrameArena arena(bench.allocator);
            UiDrawBuffer wrong(bench.allocator);
            REQUIRE(wrong.AddScenePass(target.Value(), 8, 8, {0, 0, 0, 1}));
            REQUIRE(wrong.AddOffscreen(target.Value(), 8, 8, {0, 0, 0, 1}, batch));
            CHECK(renderer.RecordWindows(arena, wrong).Error() == ErrorCode::InvalidArgument);
        }

        auto extract = buffer.AddScenePass(scene.Value(), 8, 8, {0, 0, 1, 1});
        REQUIRE(extract);
        REQUIRE(extract.Value().Post(LaneScene{3}, &RecordLaneScene));
        REQUIRE(extract.Value().Post(LaneScene{4}, &RecordLaneScene));
        REQUIRE(buffer.AddOffscreen(target.Value(), 8, 8, {0, 0, 0, 1}, batch));
        FrameArena arena(bench.allocator);
        {
            auto packet = renderer.RecordWindows(arena, buffer);
            REQUIRE(packet);
            const UiFramePass& pass = packet.Value().Targets()[0].passes[0];
            CHECK(pass.kind == UiSurfacePassKind::Scene);
            CHECK(pass.target == renderer.HandleOf(scene.Value()));
            REQUIRE(pass.scenes.Size() == 2);
            CHECK(static_cast<const LaneScene*>(pass.scenes[1].object)->value == 4);
            // packet을 옮긴 원본은 비어 아무것도 부수지 않는다.
            UiFramePacket moved = Move(packet.Value());
            CHECK(packet.Value().Targets().IsEmpty());
            // 버퍼의 packet은 arena로 옮겨져 비었다(이동 원본은 세지 않는다).
            CHECK(buffer.Packets()[0].IsEmpty() && buffer.Packets()[1].IsEmpty());
            CHECK(laneScenesDestroyed == 0);
            // 이동 대입은 받는 쪽의 장면을 먼저 부순다: 장면 하나를 가진 다른 packet에 옮겨 담으면
            // 그 장면(5)이 한 번 부서지고, 옮긴 원본은 빈다.
            UiDrawBuffer second(bench.allocator);
            auto secondExtract = second.AddScenePass(scene.Value(), 8, 8, {0, 0, 1, 1});
            REQUIRE(secondExtract);
            REQUIRE(secondExtract.Value().Post(LaneScene{5}, &RecordLaneScene));
            REQUIRE(second.AddOffscreen(target.Value(), 8, 8, {0, 0, 0, 1}, batch));
            auto other = renderer.RecordWindows(arena, second);
            REQUIRE(other);
            other.Value() = Move(moved);
            CHECK(moved.Targets().IsEmpty() && laneScenesDestroyed == 1);
        }

        // packet 소멸자가 남은 장면(3·4)을 한 번씩 부순다 — RenderLane이 프레임 값을 slot 반환 전에
        // 부수므로 arena가 아직 유효하다(RenderBase 5.3절). arena Reset은 저장소만 회수한다.
        CHECK(laneScenesDestroyed == 3);
        (void)arena.Reset();
        CHECK(laneScenesDestroyed == 3);
        renderer.ReleaseTexture(scene.Value());
        renderer.ReleaseTexture(target.Value());
    }

    REQUIRE(bench.lane.Shutdown());
}

// 흐림 pass(Docs/Design/UiToolkit 45.6절 5항)는 원본·σ를 렌더 handle로 옮기고 장면·보관 pass로
// 바뀌지 않는다. 알파 마스크 타깃은 그 읽기 방식으로 명령 텍스처에 간다.
TEST(UiRender_LaneRendererCopiesBlurPasses) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        auto mask = renderer.CreateRenderTarget(16, 8, UiTextureSampling::AlphaMask);
        auto blurred = renderer.CreateRenderTarget(16, 8, UiTextureSampling::AlphaMask);
        auto target = renderer.CreateRenderTarget(32, 16, UiTextureSampling::Image);
        REQUIRE(mask && blurred && target);
        REQUIRE(bench.Settle());
        DrawBatch content(bench.allocator);
        DrawBatch window(bench.allocator);
        REQUIRE(BuildBoxes(window, bench.allocator, blurred.Value(), 1));
        UiDrawBuffer buffer(bench.allocator);
        REQUIRE(buffer.AddRetainedPass(mask.Value(), 16, 8, {}, content));
        REQUIRE(buffer.AddBlurPass(mask.Value(), blurred.Value(), 16, 8, 2.5f));
        REQUIRE(buffer.AddOffscreen(target.Value(), 32, 16, {0, 0, 0, 1}, window));
        FrameArena arena(bench.allocator);
        auto packet = renderer.RecordWindows(arena, buffer);
        REQUIRE(packet);
        const UiFrameTarget& copy = packet.Value().Targets()[0];
        REQUIRE(copy.passes.Size() == 2);
        CHECK(copy.passes[0].kind == UiSurfacePassKind::Retained);
        CHECK(copy.passes[0].target == renderer.HandleOf(mask.Value()));
        const UiFramePass& blur = copy.passes[1];
        CHECK(blur.kind == UiSurfacePassKind::Blur);
        CHECK(blur.source == renderer.HandleOf(mask.Value()));
        CHECK(blur.target == renderer.HandleOf(blurred.Value()));
        CHECK(blur.width == 16 && blur.height == 8 && blur.sigma == 2.5f);
        CHECK(blur.scenes.IsEmpty() && blur.content.commands.IsEmpty());
        REQUIRE(!copy.batch.textures.IsEmpty());
        CHECK(copy.batch.textures[0].sampling == UiTextureSampling::AlphaMask);
        renderer.ReleaseTexture(mask.Value());
        renderer.ReleaseTexture(blurred.Value());
        renderer.ReleaseTexture(target.Value());
    }

    REQUIRE(bench.lane.Shutdown());
}

TEST(UiRender_LaneRendererValidatesTargetsAndTextures) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        // 렌더 타깃은 초기 픽셀을 받지 않고 RGBA8 sRGB만 된다.
        const uint8 pixels[4]{};
        CHECK(renderer
                  .CreateTexture({.width = 1, .height = 1, .usage = UiTextureUsage::RenderTarget},
                                 pixels)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(renderer
                  .CreateTexture({.width = 1,
                                  .height = 1,
                                  .format = UiTextureFormat::R8,
                                  .usage = UiTextureUsage::RenderTarget},
                                 {})
                  .Error() == ErrorCode::InvalidArgument);
        // 거리장 페이지 형식(R16Float)은 화소 2 byte다 — 2×2는 8 byte, 7 byte는 거부한다.
        CHECK(UiTextureBytesPerPixel(UiTextureFormat::R16Float) == 2);
        const uint8 field[8]{};
        const UiTextureDesc fieldDesc{.width = 2,
                                      .height = 2,
                                      .format = UiTextureFormat::R16Float,
                                      .usage = UiTextureUsage::Dynamic};
        CHECK(renderer.CreateTexture(fieldDesc, Span<const uint8>(field, 7)).Error() ==
              ErrorCode::InvalidArgument);
        auto fieldTexture = renderer.CreateTexture(fieldDesc, field);
        REQUIRE(fieldTexture);
        CHECK(renderer.UpdateTexture(fieldTexture.Value(), field));
        REQUIRE(bench.Settle());
        renderer.ReleaseTexture(fieldTexture.Value());
        // 크기를 바꾼 렌더 타깃은 id가 그대로이고 새 렌더 handle을 쓴다(옛 handle은 Retire).
        auto target = renderer.CreateRenderTarget(4, 4, UiTextureSampling::Premultiplied);
        REQUIRE(target);
        const render::RenderHandle before = renderer.HandleOf(target.Value());
        REQUIRE(renderer.ResizeRenderTarget(target.Value(), 8, 4));
        const render::RenderHandle after = renderer.HandleOf(target.Value());
        CHECK(!after.IsNull() && after != before);
        CHECK(renderer.DescribeTexture(target.Value()).Value().width == 8);
        REQUIRE(bench.Settle());
        CHECK(!bench.lane.Handles().Texture(before));
        CHECK(bench.lane.Handles().Texture(after));
        // 모르는 오프스크린 대상은 NotFound다.
        DrawBatch batch(bench.allocator);
        UiDrawBuffer buffer(bench.allocator);
        REQUIRE(buffer.AddOffscreen(SlotHandle{40, 1}, 4, 4, {0, 0, 0, 1}, batch));
        FrameArena arena(bench.allocator);
        CHECK(renderer.RecordWindows(arena, buffer).Error() == ErrorCode::NotFound);
        // 갱신 텍스처가 아니면 UpdateTexture를 거부한다.
        CHECK(renderer.UpdateTexture(target.Value(), pixels).Error() == ErrorCode::InvalidArgument);
        renderer.ReleaseTexture(target.Value());
    }

    REQUIRE(bench.lane.Shutdown());
    CHECK(bench.lane.Handles().Count() == 0);
}

// 영역 갱신은 사각형의 행만 붙여 lane에 넘긴다(Docs/Design/UiToolkit 49.7절).
TEST(UiRender_LaneRendererSendsOnlyTheRowsOfARegion) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        // 4 × 4 회색조 원본이다. 화소 값은 행 * 16 + 열이다.
        constexpr uint32 Side = 4;
        uint8 source[Side * Side];
        for (uint32 index = 0; index < Side * Side; ++index) {
            source[index] = static_cast<uint8>(index / Side * 16 + index % Side);
        }

        auto image = renderer.CreateTexture({.width = Side,
                                             .height = Side,
                                             .format = UiTextureFormat::R8,
                                             .usage = UiTextureUsage::Dynamic,
                                             .sampling = UiTextureSampling::Mask},
                                            source);
        REQUIRE(image);
        REQUIRE(bench.Settle());
        const uint64 before = renderer.TextureContentRevision();
        const usize start = 1 * Side + 2;
        REQUIRE(renderer.UpdateTextureRegion(
            image.Value(), {2, 1, 2, 3}, Side,
            Span<const uint8>(source + start, sizeof(source) - start)));
        REQUIRE(bench.Settle());
        CHECK((bench.device.LastTextureRegion() == graphics::TextureRegion2D{2, 1, 2, 3}));
        CHECK(bench.device.LastTextureRegionPitch() == 2);
        const uint8 expected[] = {0x12, 0x13, 0x22, 0x23, 0x32, 0x33};
        const Span<const uint8> sent = bench.device.LastTextureRegionPixels();
        REQUIRE(sent.Size() == sizeof(expected));
        CHECK(memcmp(sent.Data(), expected, sizeof(expected)) == 0);
        CHECK(renderer.TextureContentRevision() == before + 1);

        // 거부한 갱신은 lane에 가지 않고 revision도 그대로다.
        CHECK(renderer.UpdateTextureRegion(image.Value(), {3, 0, 2, 1}, Side, source).Error() ==
              ErrorCode::InvalidArgument);
        auto target = renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
        REQUIRE(target);
        CHECK(renderer.UpdateTextureRegion(target.Value(), {0, 0, 1, 1}, Side, source).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(renderer.UpdateTextureRegion(UiTextureId{}, {0, 0, 1, 1}, Side, source).Error() ==
              ErrorCode::NotFound);
        CHECK(renderer.TextureContentRevision() == before + 1);
        renderer.ReleaseTexture(image.Value());
        renderer.ReleaseTexture(target.Value());
    }

    REQUIRE(bench.lane.Shutdown());
}

// 텍스처 내용 revision이다(Docs/Design/UiToolkit 41.18절 1항): 화소 갱신·렌더 타깃 크기 변경·
// 알림이 그 텍스처에 전체 revision을 새로 매기고, 실패한 갱신·모르는 id·해제한 id는 올리지 않는다.
TEST(UiRender_LaneRendererCountsTextureContentRevisions) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        const uint8 pixels[2 * 2 * 4]{};
        auto image = renderer.CreateTexture(
            {.width = 2, .height = 2, .usage = UiTextureUsage::Dynamic}, pixels);
        auto target = renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
        REQUIRE(image && target);
        CHECK(renderer.TextureContentRevision() == 0);
        REQUIRE(renderer.UpdateTexture(image.Value(), pixels));
        CHECK(renderer.TextureContentRevision() == 1);
        CHECK(renderer.TextureContentRevision(image.Value()) == 1);
        CHECK(renderer.TextureContentRevision(target.Value()) == 0);
        // 거부된 갱신은 내용을 바꾸지 않는다.
        CHECK(!renderer.UpdateTexture(target.Value(), pixels));
        CHECK(renderer.TextureContentRevision() == 1);
        REQUIRE(renderer.ResizeRenderTarget(target.Value(), 8, 4));
        CHECK(renderer.TextureContentRevision(target.Value()) == 2);
        renderer.NoteTextureContentChanged(target.Value());
        CHECK(renderer.TextureContentRevision(target.Value()) == 3);
        renderer.NoteTextureContentChanged(SlotHandle{40, 1});
        CHECK(renderer.TextureContentRevision() == 3);
        REQUIRE(bench.Settle());
        renderer.ReleaseTexture(image.Value());
        CHECK(renderer.TextureContentRevision(image.Value()) == 0);
        renderer.ReleaseTexture(target.Value());
    }

    REQUIRE(bench.lane.Shutdown());
}

TEST(UiRender_LaneRendererRejectsMismatchedAndMissingResources) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        auto target = renderer.CreateRenderTarget(8, 4, UiTextureSampling::Image);
        const uint8 pixels[4 * 4 * 4]{};
        auto image = renderer.CreateTexture({.width = 4, .height = 4}, pixels);
        REQUIRE(target && image);
        DrawBatch batch(bench.allocator);
        REQUIRE(BuildBoxes(batch, bench.allocator, image.Value(), 1));
        FrameArena arena(bench.allocator);
        {
            // 오프스크린 대상 크기가 렌더 타깃과 다르면 InvalidArgument다(viewport·화면 읽기 크기).
            UiDrawBuffer buffer(bench.allocator);
            REQUIRE(buffer.AddOffscreen(target.Value(), 4, 4, {0, 0, 0, 1}, batch));
            CHECK(renderer.RecordWindows(arena, buffer).Error() == ErrorCode::InvalidArgument);
        }

        // 해제된 텍스처 id를 읽는 명령은 빈 handle이 된다. 명령의 resource는 남으므로 lane은 그
        // 명령을 단색으로 그리지 않고 건너뛴다(18.4절).
        renderer.ReleaseTexture(image.Value());
        UiDrawBuffer buffer(bench.allocator);
        REQUIRE(buffer.AddOffscreen(target.Value(), 8, 4, {0, 0, 0, 1}, batch));
        auto packet = renderer.RecordWindows(arena, buffer);
        REQUIRE(packet);
        const UiFrameBatch& copy = packet.Value().Targets()[0].batch;
        REQUIRE(copy.commands.Size() == 1);
        CHECK(!copy.commands[0].resource.IsNull());
        CHECK(copy.textures[0].handle.IsNull());
        // 화면 읽기: 요청하지 않은 번호는 NotFound다.
        Array<uint8> rgba(bench.allocator);
        CHECK(renderer.TakeCapture(12345, rgba).Error() == ErrorCode::NotFound);
        renderer.ReleaseTexture(target.Value());
    }

    REQUIRE(bench.lane.Shutdown());
    CHECK(bench.lane.Handles().Count() == 0);
}

// 머티리얼 lane 작업(41.11절 b3a): 등록·갱신·해제가 렌더 lane 표로 가고, 텍스처 칸이 없음·살아
// 있음(handle·크기)·해제로 바뀌며, 렌더 타깃 크기 변경·텍스처 해제가 칸 갱신을 다시 낸다. 판정
// 문맥은 b3b가 정하므로 행은 Wait(NoContext)다.
TEST(UiRender_LaneRendererForwardsMaterials) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        auto target = renderer.CreateRenderTarget(32, 16, UiTextureSampling::Image);
        REQUIRE(target);
        const UiTextureId textures[] = {NoUiTexture, target.Value()};
        UiMaterialDesc desc;
        desc.referencedTextureCount = 1;
        desc.textures = textures;
        auto created = renderer.CreateMaterial(desc);
        REQUIRE(created);
        const UiMaterialId id = created.Value();
        CHECK(renderer.LiveMaterials() == 1);
        REQUIRE(bench.Settle());
        const UiMaterialRow* row = bench.laneRenderer.Materials().Find(id);
        REQUIRE(row != nullptr && row->textures.Size() == 2);
        CHECK(row->verdict == UiMaterialVerdict::Wait &&
              row->reason == UiMaterialReason::NoContext);
        CHECK(row->textures[0].kind == UiMaterialTextureKind::None);
        CHECK(row->textures[1].kind == UiMaterialTextureKind::Live);
        CHECK(row->textures[1].handle == renderer.HandleOf(target.Value()));
        CHECK(row->textures[1].extent.x == 32 && row->textures[1].extent.y == 16);

        // 크기 변경은 새 handle·크기로, 해제는 Missing으로 칸을 다시 낸다.
        REQUIRE(renderer.ResizeRenderTarget(target.Value(), 64, 8));
        REQUIRE(bench.Settle());
        CHECK(row->textures[1].extent.x == 64 && row->textures[1].extent.y == 8);
        CHECK(row->textures[1].handle == renderer.HandleOf(target.Value()));
        renderer.ReleaseTexture(target.Value());
        REQUIRE(bench.Settle());
        CHECK(row->textures[1].kind == UiMaterialTextureKind::Missing);

        // 게임 lane 검사: 수가 틀리면 InvalidArgument, 모르는 id는 NotFound다.
        const UiTextureId none[] = {NoUiTexture};
        auto tooFew = renderer.UpdateMaterial(id, {}, Span<const UiTextureId>());
        REQUIRE(!tooFew);
        CHECK(tooFew.Error() == ErrorCode::InvalidArgument);
        REQUIRE(renderer.UpdateMaterial(id, {}, none));
        // 갱신은 보류했다가 Flush(RecordWindows 맨 앞)가 보낸다(41.12절 4항).
        renderer.FlushMaterialUpdates();
        auto unknown = renderer.SetDefaultMaterial(UiMaterialId{9, 1});
        REQUIRE(!unknown);
        CHECK(unknown.Error() == ErrorCode::NotFound);

        // 대체·품질·해제도 lane 작업이다(해제하면 대체도 지워진다).
        REQUIRE(renderer.SetDefaultMaterial(id));
        REQUIRE(renderer.SetMaterialQuality(material::MaterialQualityLevel::High));
        REQUIRE(bench.Settle());
        CHECK(bench.laneRenderer.Materials().Default() == id);
        CHECK(bench.laneRenderer.MaterialQuality() == material::MaterialQualityLevel::High);
        CHECK(row->textures.Size() == 1);
        renderer.ReleaseMaterial(id);
        REQUIRE(bench.Settle());
        CHECK(renderer.LiveMaterials() == 0);
        CHECK(bench.laneRenderer.Materials().Find(id) == nullptr);
        CHECK(bench.laneRenderer.Materials().Default() == NoUiMaterial);
        // 열지 않은 lane 렌더러는 GPU 캐시가 없다(진단 모두 0 — 41.15절 b7b2 1항).
        const UiMaterialDiagnostics diagnostics = bench.laneRenderer.MaterialDiagnostics();
        CHECK(diagnostics.gpuStates == 0 && diagnostics.pipelines == 0 &&
              diagnostics.failedPipelines == 0 && diagnostics.unknownReports == 0 &&
              diagnostics.tintReports == 0 && diagnostics.unresolvedReports == 0 &&
              !diagnostics.noProjectReported && !diagnostics.projectSet);
    }

    REQUIRE(bench.lane.Shutdown());
}

// 갱신 묶기(41.12절 4항): 같은 프레임의 두 갱신은 Flush 한 번에 마지막 값 하나로 가고(렌더 lane
// revision 한 번), Flush 전에는 렌더 lane이 그대로다. RecordWindows가 Flush한다. 키가 다른 표는
// 바로 InvalidArgument, 보류 중 해제된 텍스처는 Missing으로 가고, Release는 보류를 버린다. 첫
// CreateMaterial이 렌더러 생존 표지를 만든다(6항).
TEST(UiRender_LaneRendererCoalescesMaterialUpdates) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        CHECK(!renderer.LifetimeToken().Lock());
        Array<material::MaterialParameterInfo> parameters(bench.allocator);
        REQUIRE(parameters.TryEmplaceBack(bench.allocator));
        parameters[0].key.parameterId = Guid{1, 1};
        auto first = renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
        auto second = renderer.CreateRenderTarget(8, 8, UiTextureSampling::Image);
        auto frame = renderer.CreateRenderTarget(2, 2, UiTextureSampling::Image);
        REQUIRE(first && second && frame);
        const UiTextureId none[] = {NoUiTexture};
        UiMaterialDesc desc;
        desc.parameters = parameters.View();
        desc.textures = none;
        auto created = renderer.CreateMaterial(desc);
        REQUIRE(created);
        const UiMaterialId id = created.Value();
        CHECK(renderer.LifetimeToken().Lock());
        REQUIRE(bench.Settle());
        const UiMaterialRow* row = bench.laneRenderer.Materials().Find(id);
        REQUIRE(row != nullptr);
        const uint64 revision = row->revision;
        CHECK(!renderer.HasPendingMaterialUpdates());

        parameters[0].defaults[0] = 1.0;
        const UiTextureId withFirst[] = {first.Value()};
        REQUIRE(renderer.UpdateMaterial(id, parameters.View(), withFirst));
        parameters[0].defaults[0] = 2.0;
        const UiTextureId withSecond[] = {second.Value()};
        REQUIRE(renderer.UpdateMaterial(id, parameters.View(), withSecond));
        CHECK(renderer.HasPendingMaterialUpdates());
        REQUIRE(bench.Settle());
        CHECK(row->source.parameters[0].defaults[0] == 0.0);
        CHECK(row->revision == revision);

        DrawBatch empty(bench.allocator);
        UiDrawBuffer buffer(bench.allocator);
        REQUIRE(buffer.AddOffscreen(frame.Value(), 2, 2, {0, 0, 0, 1}, empty));
        FrameArena arena(bench.allocator);
        auto packet = renderer.RecordWindows(arena, buffer);
        REQUIRE(packet);
        CHECK(!renderer.HasPendingMaterialUpdates());
        REQUIRE(bench.Settle());
        CHECK(row->source.parameters[0].defaults[0] == 2.0);
        CHECK(row->revision == revision + 1);
        REQUIRE(row->textures.Size() == 1);
        CHECK(row->textures[0].handle == renderer.HandleOf(second.Value()));

        // 키가 다른 표는 바로 거부한다(보류가 생기지 않는다).
        Array<material::MaterialParameterInfo> other(bench.allocator);
        REQUIRE(other.TryEmplaceBack(bench.allocator));
        other[0].key.parameterId = Guid{2, 1};
        auto wrongKey = renderer.UpdateMaterial(id, other.View(), none);
        REQUIRE(!wrongKey);
        CHECK(wrongKey.Error() == ErrorCode::InvalidArgument);
        CHECK(!renderer.HasPendingMaterialUpdates());

        // 보류 중 해제된 텍스처는 Flush 때 Missing으로 간다.
        REQUIRE(renderer.UpdateMaterial(id, parameters.View(), withFirst));
        renderer.ReleaseTexture(first.Value());
        renderer.FlushMaterialUpdates();
        REQUIRE(bench.Settle());
        CHECK(row->textures[0].kind == UiMaterialTextureKind::Missing);

        // Release는 보류를 버리고, 그 뒤 갱신은 NotFound다.
        REQUIRE(renderer.UpdateMaterial(id, parameters.View(), withSecond));
        CHECK(renderer.HasPendingMaterialUpdates());
        renderer.ReleaseMaterial(id);
        CHECK(!renderer.HasPendingMaterialUpdates());
        auto released = renderer.UpdateMaterial(id, parameters.View(), withSecond);
        REQUIRE(!released);
        CHECK(released.Error() == ErrorCode::NotFound);
        renderer.ReleaseTexture(second.Value());
        renderer.ReleaseTexture(frame.Value());
        REQUIRE(bench.Settle());
    }

    REQUIRE(bench.lane.Shutdown());
}

// 텍스처 해제는 그 텍스처를 쓰던 머티리얼의 보류 갱신을 먼저 보낸다(41.15절 b7b1 7항): 해제 직전에
// 칸을 비운 머티리얼은 Missing이 아니라 None이고, 비우지 않은 머티리얼은 Missing이다. 관계없는
// 머티리얼의 보류는 남아 다음 프레임 다시 그리기를 요청한다(41.12절 4항).
TEST(UiRender_LaneRendererReleaseSendsPendingMaterialUpdatesFirst) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        auto surface = renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
        REQUIRE(surface);
        const UiTextureId withSurface[] = {surface.Value()};
        const UiTextureId none[] = {NoUiTexture};
        UiMaterialDesc desc;
        desc.textures = withSurface;
        auto cleared = renderer.CreateMaterial(desc);
        auto kept = renderer.CreateMaterial(desc);
        auto unrelated = renderer.CreateMaterial(UiMaterialDesc{});
        REQUIRE(cleared && kept && unrelated);
        REQUIRE(bench.Settle());
        const UiMaterialRow* clearedRow = bench.laneRenderer.Materials().Find(cleared.Value());
        const UiMaterialRow* keptRow = bench.laneRenderer.Materials().Find(kept.Value());
        REQUIRE(clearedRow != nullptr && keptRow != nullptr);
        REQUIRE(clearedRow->textures.Size() == 1 && keptRow->textures.Size() == 1);
        CHECK(clearedRow->textures[0].kind == UiMaterialTextureKind::Live);

        // 칸을 비운 갱신은 보류 중이다(Flush 전) — 해제가 그것만 먼저 보낸다.
        REQUIRE(renderer.UpdateMaterial(cleared.Value(), {}, none));
        REQUIRE(renderer.UpdateMaterial(unrelated.Value(), {}, {}));
        renderer.ReleaseTexture(surface.Value());
        CHECK(renderer.HasPendingMaterialUpdates());
        REQUIRE(bench.Settle());
        CHECK(clearedRow->textures[0].kind == UiMaterialTextureKind::None);
        CHECK(keptRow->textures[0].kind == UiMaterialTextureKind::Missing);
        renderer.FlushMaterialUpdates();
        CHECK(!renderer.HasPendingMaterialUpdates());
        renderer.ReleaseMaterial(cleared.Value());
        renderer.ReleaseMaterial(kept.Value());
        renderer.ReleaseMaterial(unrelated.Value());
        REQUIRE(bench.Settle());
    }

    REQUIRE(bench.lane.Shutdown());
}

// 게시가 실패한 갱신은 보류로 남아 다시 시도하지만 다시 그리기를 요청하지 않는다(41.12절 4항 —
// 실패가 이어져도 매 프레임 그리지 않는다). 새 갱신은 다시 요청하고, Release는 재시도도 버린다.
TEST(UiRender_LaneRendererMaterialRetryDoesNotRepaint) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
    auto created = renderer.CreateMaterial(UiMaterialDesc{});
    REQUIRE(created);
    REQUIRE(bench.Settle());
    REQUIRE(bench.lane.Shutdown());

    REQUIRE(renderer.UpdateMaterial(created.Value(), {}, {}));
    CHECK(renderer.HasPendingMaterialUpdates());
    renderer.FlushMaterialUpdates();
    CHECK(!renderer.HasPendingMaterialUpdates());
    renderer.FlushMaterialUpdates();
    CHECK(!renderer.HasPendingMaterialUpdates());

    REQUIRE(renderer.UpdateMaterial(created.Value(), {}, {}));
    CHECK(renderer.HasPendingMaterialUpdates());
    renderer.FlushMaterialUpdates();
    CHECK(!renderer.HasPendingMaterialUpdates());

    renderer.ReleaseMaterial(created.Value());
    CHECK(!renderer.HasPendingMaterialUpdates());
    REQUIRE(renderer.UpdateMaterial(created.Value(), {}, {}).Error() == ErrorCode::NotFound);
}

// 머티리얼 발급자 수명(41.11절 b3a 리뷰): 해제 뒤 같은 index 재사용, 해제한 텍스처는 Missing 칸,
// LaneUiRenderer를 부수면 렌더 lane 표가 비어 같은 laneRenderer에 다시 만들 수 있다, lane을 멈춘 뒤
// 등록은 실패하고 게임 lane 기록이 남지 않는다.
TEST(UiRender_LaneRendererMaterialLifetime) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    UiMaterialDesc desc;
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        auto first = renderer.CreateMaterial(desc);
        REQUIRE(first);
        renderer.ReleaseMaterial(first.Value());
        auto second = renderer.CreateMaterial(desc);
        REQUIRE(second);
        CHECK(second.Value().index == first.Value().index);
        REQUIRE(bench.Settle());
        CHECK(bench.laneRenderer.Materials().Find(first.Value()) == nullptr);
        CHECK(bench.laneRenderer.Materials().Find(second.Value()) != nullptr);

        auto target = renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
        REQUIRE(target);
        renderer.ReleaseTexture(target.Value());
        const UiTextureId released[] = {target.Value()};
        UiMaterialDesc textured;
        textured.referencedTextureCount = 1;
        textured.textures = released;
        auto missing = renderer.CreateMaterial(textured);
        REQUIRE(missing);
        REQUIRE(bench.Settle());
        const UiMaterialRow* row = bench.laneRenderer.Materials().Find(missing.Value());
        REQUIRE(row != nullptr && row->textures.Size() == 1);
        CHECK(row->textures[0].kind == UiMaterialTextureKind::Missing);
    }

    REQUIRE(bench.Settle());
    CHECK(bench.laneRenderer.Materials().LiveCount() == 0);
    {
        LaneUiRenderer again(bench.allocator, bench.lane, bench.laneRenderer);
        auto created = again.CreateMaterial(desc);
        REQUIRE(created);
        REQUIRE(bench.Settle());
        CHECK(bench.laneRenderer.Materials().Find(created.Value()) != nullptr);
        REQUIRE(bench.lane.Shutdown());
        auto refused = again.CreateMaterial(desc);
        REQUIRE(!refused);
        CHECK(again.LiveMaterials() == 1);
    }
}

// 바깥 텍스처의 handle과 크기를 바꾼다(Docs/Design/RenderTargetTexture 6.1절): id와 머티리얼은
// 그대로이고 머티리얼 칸이 새 handle을 읽는다. 옛 handle은 바로 Retire해도 된다. 받지 않는 값이면
// 아무것도 바뀌지 않는다.
TEST(UiRender_LaneRendererReplacesExternalTextures) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer owner(bench.allocator, bench.lane, bench.laneRenderer);
        LaneUiRenderer user(bench.allocator, bench.lane, bench.laneRenderer);
        auto first = owner.CreateRenderTarget(8, 4, UiTextureSampling::Image);
        auto second = owner.CreateRenderTarget(16, 32, UiTextureSampling::Image);
        REQUIRE(first && second);
        REQUIRE(bench.Settle());
        const render::RenderHandle before = owner.HandleOf(first.Value());
        const render::RenderHandle after = owner.HandleOf(second.Value());
        auto external = user.RegisterExternalTexture(before, 8, 4);
        REQUIRE(external);
        const UiTextureId slots[] = {external.Value()};
        UiMaterialDesc desc;
        desc.referencedTextureCount = 1;
        desc.textures = slots;
        auto material = user.CreateMaterial(desc);
        REQUIRE(material);
        REQUIRE(bench.Settle());

        CHECK(user.UpdateExternalTexture(external.Value(), {}, 16, 32).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(user.UpdateExternalTexture(external.Value(), after, 0, 32).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(owner.UpdateExternalTexture(first.Value(), after, 16, 32).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(user.UpdateExternalTexture(UiTextureId{}, after, 16, 32).Error() ==
              ErrorCode::NotFound);
        CHECK(user.HandleOf(external.Value()) == before);

        // 같은 handle과 크기로 불러도 내용이 바뀐 것으로 센다(늦게 올라온 mip).
        const uint64 content = user.TextureContentRevision(external.Value());
        REQUIRE(user.UpdateExternalTexture(external.Value(), before, 8, 4));
        CHECK(user.HandleOf(external.Value()) == before);
        const uint64 refreshed = user.TextureContentRevision(external.Value());
        CHECK(refreshed > content);
        // 다시 저장한 에셋이 한 채널이 되었다.
        CHECK(user.UpdateExternalTexture(external.Value(), after, 16, 32,
                                         UiTextureSampling::Premultiplied)
                  .Error() == ErrorCode::InvalidArgument);
        REQUIRE(user.UpdateExternalTexture(external.Value(), after, 16, 32,
                                           UiTextureSampling::Grayscale));
        CHECK(user.HandleOf(external.Value()) == after);
        CHECK(user.TextureContentRevision(external.Value()) > refreshed);
        auto described = user.DescribeTexture(external.Value());
        REQUIRE(described);
        CHECK(described.Value().width == 16 && described.Value().height == 32);
        CHECK(described.Value().sampling == UiTextureSampling::Grayscale);
        CHECK(described.Value().format == UiTextureFormat::External);
        owner.ReleaseTexture(first.Value());
        REQUIRE(bench.Settle());
        const UiMaterialRow* row = bench.laneRenderer.Materials().Find(material.Value());
        REQUIRE(row != nullptr && row->textures.Size() == 1);
        CHECK(row->textures[0].kind == UiMaterialTextureKind::Live);
        CHECK(row->textures[0].handle == after);
        CHECK(row->textures[0].extent.x == 16 && row->textures[0].extent.y == 32);

        user.ReleaseMaterial(material.Value());
        user.ReleaseTexture(external.Value());
        owner.ReleaseTexture(second.Value());
    }

    REQUIRE(bench.lane.Shutdown());
    CHECK(bench.lane.Handles().Count() == 0);
}

// 바깥 텍스처(Docs/Design/UiToolkit 41.16절 5항 AB1): 남이 만든 handle을 id로 이어 그리기 명령이 그
// handle을 읽고, 해제·소멸은 id만 치워 handle을 Retire하지 않는다. 쓸 수 없는 handle과 External
// 형식의 다른 입구는 거부한다.
TEST(UiRender_LaneRendererRegistersExternalTextures) {
    testing::LaneBench bench;
    REQUIRE(bench.Start());
    {
        LaneUiRenderer owner(bench.allocator, bench.lane, bench.laneRenderer);
        const uint8 pixels[2 * 2 * 4]{};
        auto made = owner.CreateTexture({.width = 2, .height = 2}, pixels);
        auto second = owner.CreateTexture({.width = 2, .height = 2}, pixels);
        auto target = owner.CreateRenderTarget(16, 8, UiTextureSampling::Image);
        REQUIRE(made && second && target);
        REQUIRE(bench.Settle());
        const render::RenderHandle handle = owner.HandleOf(made.Value());
        REQUIRE(!handle.IsNull());

        // 거부: null handle·크기 0, External 형식으로 만들기.
        CHECK(owner.RegisterExternalTexture({}, 2, 2).Error() == ErrorCode::InvalidArgument);
        CHECK(owner.RegisterExternalTexture(handle, 0, 2).Error() == ErrorCode::InvalidArgument);
        CHECK(owner.RegisterExternalTexture(handle, 2, 0).Error() == ErrorCode::InvalidArgument);
        CHECK(
            owner.CreateTexture({.width = 2, .height = 2, .format = UiTextureFormat::External}, {})
                .Error() == ErrorCode::InvalidArgument);
        NullUiRenderer null(bench.allocator);
        CHECK(null.CreateTexture({.width = 2, .height = 2, .format = UiTextureFormat::External}, {})
                  .Error() == ErrorCode::InvalidArgument);

        CHECK(owner.RegisterExternalTexture(handle, 2, 2, UiTextureSampling::AlphaMask).Error() ==
              ErrorCode::InvalidArgument);

        // 아직 잇지 않은 handle(Pending)은 NotReady다.
        auto reserved = bench.lane.ReserveHandle(render::RenderResourceKind::Texture);
        REQUIRE(reserved);
        CHECK(owner.RegisterExternalTexture(reserved.Value(), 2, 2).Error() == ErrorCode::NotReady);
        REQUIRE(bench.lane.Retire(reserved.Value()));

        {
            // 다른 렌더러(같은 lane)가 이은 id다. 설명은 External·Static·Image이고 논리 크기를
            // 쓴다.
            LaneUiRenderer user(bench.allocator, bench.lane, bench.laneRenderer);
            auto external = user.RegisterExternalTexture(handle, 64, 32);
            REQUIRE(external);
            CHECK(user.HandleOf(external.Value()) == handle);
            auto described = user.DescribeTexture(external.Value());
            REQUIRE(described);
            CHECK(described.Value().format == UiTextureFormat::External);
            CHECK(described.Value().usage == UiTextureUsage::Static);
            CHECK(described.Value().sampling == UiTextureSampling::Image);
            CHECK(described.Value().width == 64 && described.Value().height == 32);
            CHECK(UiTextureBytesPerPixel(UiTextureFormat::External) == 0);

            // 픽셀 입구는 거부한다.
            CHECK(user.UpdateTexture(external.Value(), pixels).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(user.ResizeRenderTarget(external.Value(), 4, 4).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(user.RequestCapture(external.Value()).Error() == ErrorCode::InvalidArgument);
            CHECK(user.IsInitialUploadComplete(external.Value()).Error() ==
                  ErrorCode::InvalidArgument);
            {
                // 오프스크린 대상으로도 쓰지 않는다(렌더 타깃이 아니다).
                DrawBatch empty(bench.allocator);
                UiDrawBuffer wrong(bench.allocator);
                REQUIRE(wrong.AddOffscreen(external.Value(), 64, 32, {0, 0, 0, 1}, empty));
                FrameArena wrongArena(bench.allocator);
                CHECK(user.RecordWindows(wrongArena, wrong).Error() == ErrorCode::InvalidArgument);
            }

            // 머티리얼 칸은 바깥 handle과 논리 크기를 Live로 받고, 해제하면 Missing이 된다.
            const UiTextureId slots[] = {external.Value()};
            UiMaterialDesc materialDesc;
            materialDesc.referencedTextureCount = 1;
            materialDesc.textures = slots;
            auto material = user.CreateMaterial(materialDesc);
            REQUIRE(material);
            REQUIRE(bench.Settle());
            const UiMaterialRow* row = bench.laneRenderer.Materials().Find(material.Value());
            REQUIRE(row != nullptr && row->textures.Size() == 1);
            CHECK(row->textures[0].kind == UiMaterialTextureKind::Live);
            CHECK(row->textures[0].handle == handle);
            CHECK(row->textures[0].extent.x == 64 && row->textures[0].extent.y == 32);

            // 그리기 명령은 바깥 handle과 Image 샘플을 읽는다.
            DrawBatch batch(bench.allocator);
            REQUIRE(BuildBoxes(batch, bench.allocator, external.Value(), 1));
            auto userTarget = user.CreateRenderTarget(16, 8, UiTextureSampling::Image);
            REQUIRE(userTarget);
            UiDrawBuffer buffer(bench.allocator);
            REQUIRE(buffer.AddOffscreen(userTarget.Value(), 16, 8, {0, 0, 0, 1}, batch));
            FrameArena arena(bench.allocator);
            auto packet = user.RecordWindows(arena, buffer);
            REQUIRE(packet);
            REQUIRE(packet.Value().Targets().Size() == 1);
            const UiFrameBatch& copied = packet.Value().Targets()[0].batch;
            REQUIRE(copied.textures.Size() == 1);
            CHECK(copied.textures[0].handle == handle);
            CHECK(copied.textures[0].sampling == UiTextureSampling::Image);

            // 새 판의 handle로 바꾸면 id는 그대로고, 머티리얼 칸과 그리기 명령이 새 handle을
            // 읽는다. 창은 목록이 같아도 다시 그린다(내용 revision과 머티리얼 보류).
            const uint64 seen = user.TextureContentRevision();
            CHECK(!user.HasPendingMaterialUpdates());
            const render::RenderHandle fresh = owner.HandleOf(second.Value());
            REQUIRE(user.UpdateExternalTexture(external.Value(), fresh, 8, 4));
            CHECK(user.HandleOf(external.Value()) == fresh);
            CHECK(user.TextureContentRevision(external.Value()) > seen);
            CHECK(user.HasPendingMaterialUpdates());
            REQUIRE(bench.Settle());
            CHECK(row->textures[0].kind == UiMaterialTextureKind::Live);
            CHECK(row->textures[0].handle == fresh);
            CHECK(row->textures[0].extent.x == 8 && row->textures[0].extent.y == 4);
            FrameArena freshArena(bench.allocator);
            UiDrawBuffer freshBuffer(bench.allocator);
            REQUIRE(freshBuffer.AddOffscreen(userTarget.Value(), 16, 8, {0, 0, 0, 1}, batch));
            auto freshPacket = user.RecordWindows(freshArena, freshBuffer);
            REQUIRE(freshPacket);
            CHECK(freshPacket.Value().Targets()[0].batch.textures[0].handle == fresh);
            CHECK(!user.HasPendingMaterialUpdates());

            // 같은 handle로 부르면 그 내용이 바뀐 것이다(더 큰 mip이 올라왔을 때). 다시 그린다.
            const uint64 replaced = user.TextureContentRevision(external.Value());
            REQUIRE(user.UpdateExternalTexture(external.Value(), fresh, 8, 4));
            CHECK(user.HandleOf(external.Value()) == fresh);
            CHECK(user.TextureContentRevision(external.Value()) > replaced);
            CHECK(user.HasPendingMaterialUpdates());
            REQUIRE(bench.Settle());
            CHECK(row->textures[0].handle == fresh);
            FrameArena sameArena(bench.allocator);
            UiDrawBuffer sameBuffer(bench.allocator);
            REQUIRE(sameBuffer.AddOffscreen(userTarget.Value(), 16, 8, {0, 0, 0, 1}, batch));
            REQUIRE(user.RecordWindows(sameArena, sameBuffer));
            CHECK(!user.HasPendingMaterialUpdates());

            // 바꿀 수 없으면 앞의 텍스처가 남는다.
            CHECK(user.UpdateExternalTexture(external.Value(), {}, 2, 2).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(user.UpdateExternalTexture(external.Value(), handle, 0, 2).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(user.UpdateExternalTexture(userTarget.Value(), handle, 2, 2).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(user.UpdateExternalTexture({}, handle, 2, 2).Error() == ErrorCode::NotFound);
            CHECK(user.HandleOf(external.Value()) == fresh);

            // 해제는 id만 치운다 — handle은 살아 있다. 머티리얼 칸은 Missing이다.
            user.ReleaseTexture(external.Value());
            CHECK(user.HandleOf(external.Value()).IsNull());
            REQUIRE(bench.Settle());
            CHECK(row->textures[0].kind == UiMaterialTextureKind::Missing);
            user.ReleaseMaterial(material.Value());
            auto state = bench.lane.Handles().State(handle);
            REQUIRE(state);
            CHECK(state.Value() == render::RenderResourceState::Ready);

            // 해제하지 않은 채 렌더러가 부서져도 handle은 살아 있다.
            REQUIRE(user.RegisterExternalTexture(handle, 2, 2));
            user.ReleaseTexture(userTarget.Value());
        }

        REQUIRE(bench.Settle());
        auto alive = bench.lane.Handles().State(handle);
        REQUIRE(alive);
        CHECK(alive.Value() == render::RenderResourceState::Ready);

        // 주인이 Retire한 handle은 잇지 않는다.
        owner.ReleaseTexture(made.Value());
        auto retired = owner.RegisterExternalTexture(handle, 2, 2);
        CHECK(!retired);
        if (!retired) {
            CHECK(retired.Error() == ErrorCode::StaleHandle);
        }

        owner.ReleaseTexture(second.Value());
        owner.ReleaseTexture(target.Value());
        CHECK(owner.LiveTextures() == 0);
    }

    REQUIRE(bench.lane.Shutdown());
    CHECK(bench.lane.Handles().Count() == 0);
}

// 혼합 공간 묶음(Docs/Design/UiToolkit 53.8절 4항): 창이 어느 공간이든 감마·선형 고정 파이프라인
// 묶음을 둘 다 만든다. 셰이더 교체는 두 묶음을 다 바꾸고 닫기는 둘 다 Retire한다. 두 형식이 아닌
// 창은 아무것도 만들지 않고 거부한다.
TEST(UiRender_LaneRendererBuildsGammaAndLinearSets) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    testing::UiShaderRegistry types(allocator);
    REQUIRE(types.ready);
    render::testing::RegistryShaderSet shaders(allocator, device, types.registry,
                                               &testing::FillUiLayout);
    REQUIRE(shaders.ready);

    UiLaneRenderer unsupported(allocator);
    CHECK(unsupported.Open(device, shaders.set, graphics::PixelFormat::BGRA8UnormSrgb).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!unsupported.IsOpen());
    CHECK(device.PipelineCreateCalls() == 0);

    UiLaneRenderer linear(allocator);
    REQUIRE(linear.Open(device, shaders.set, testing::LinearWindow));
    CHECK(device.PipelineCreateCalls() == testing::UiOpenPipelineCount);
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount);

    // 교체는 두 묶음을 새로 만들고 옛 두 묶음을 모두 Retire한다.
    render::testing::RegistryShaderSet swapped(allocator, device, types.registry,
                                               &testing::FillUiLayout);
    REQUIRE(swapped.ready);
    REQUIRE(linear.ReloadShaders(device, swapped.set));
    CHECK(device.PipelineCreateCalls() == 2 * testing::UiOpenPipelineCount);
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount);
    linear.Close(device);
    CHECK(device.LivePipelines() == 0);

    const uint64 before = device.PipelineCreateCalls();
    UiLaneRenderer gamma(allocator);
    REQUIRE(gamma.Open(device, shaders.set, testing::SurfaceFormat));
    CHECK(device.PipelineCreateCalls() == before + testing::UiOpenPipelineCount);
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount);
    gamma.Close(device);
    CHECK(device.LivePipelines() == 0);
}

// UI는 캐시를 거치지 않지만 집합의 기록에는 남는다(Docs/Design/PipelinePrewarm 4.1절).
TEST(UiRender_LaneRendererWritesTheCreationLog) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    testing::UiShaderRegistry types(allocator);
    REQUIRE(types.ready);
    render::PipelineCreationLog log;
    render::testing::RegistryShaderSet shaders(allocator, device, types.registry,
                                               &testing::FillUiLayout, 0,
                                               shader::ShaderRenderPathForwardPlus, &log);
    REQUIRE(shaders.ready);
    UiLaneRenderer renderer(allocator);
    REQUIRE(renderer.Open(device, shaders.set, testing::LinearWindow));
    CHECK(log.Stats().Created() == testing::UiOpenPipelineCount && log.Stats().failed == 0);
    CHECK(log.Stats().Created() == device.PipelineCreateCalls());
    render::PipelineCreationRecord slowest[render::PipelineCreationLog::SlowestCount];
    const usize count = log.Slowest(slowest);
    CHECK(count == render::PipelineCreationLog::SlowestCount);
    for (usize index = 0; index < count; ++index) {
        CHECK(slowest[index].shaders[0][0] != '\0' && slowest[index].shaders[1][0] != '\0');
    }

    renderer.Close(device);
}

// 창 없이 표면만 담은 대상은 자기 그래프로 표면을 모두 그리고, 끝나면 뒤의 그래프가 읽을 수 있는
// 상태로 둔다(53.11.7절 UH6e4).
TEST(UiRender_LaneRendererDrawsSurfacesWithoutAWindow) {
    testing::LaneBench bench;
    testing::UiShaderRegistry types(bench.allocator);
    REQUIRE(types.ready);
    render::testing::RegistryShaderSet shaders(bench.allocator, bench.device, types.registry,
                                               &testing::FillUiLayout);
    REQUIRE(shaders.ready);
    REQUIRE(bench.Start());
    REQUIRE(bench.laneRenderer.Open(bench.device, shaders.set, testing::LinearWindow));
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        auto first = renderer.CreateRenderTarget(16, 8, UiTextureSampling::Premultiplied);
        auto second = renderer.CreateRenderTarget(16, 8, UiTextureSampling::Premultiplied);
        auto target = renderer.CreateRenderTarget(16, 8, UiTextureSampling::Image);
        REQUIRE(first && second && target);
        REQUIRE(bench.Settle());

        DrawBatch content(bench.allocator);
        REQUIRE(BuildBoxes(content, bench.allocator, {}, 1));
        DrawBatch reader(bench.allocator);
        REQUIRE(BuildBoxes(reader, bench.allocator, second.Value(), 1));
        UiDrawBuffer buffer(bench.allocator);
        REQUIRE(buffer.AddRetainedPass(first.Value(), 16, 8, {}, content));
        REQUIRE(buffer.AddRetainedPass(second.Value(), 16, 8, {}, content));
        REQUIRE(buffer.AddSurfaces());
        {
            FrameArena arena(bench.allocator);
            auto packet = renderer.RecordWindows(arena, buffer);
            REQUIRE(packet);
            REQUIRE(packet.Value().Targets().Size() == 1);
            const UiFrameTarget& copy = packet.Value().Targets()[0];
            CHECK(copy.surfacesOnly && copy.window.IsNull() && copy.renderTarget.IsNull());
            CHECK(copy.batch.commands.IsEmpty());
            REQUIRE(copy.passes.Size() == 2);
            CHECK(copy.passes[0].target == renderer.HandleOf(first.Value()));
            CHECK(copy.passes[1].target == renderer.HandleOf(second.Value()));
        }

        // 뒤의 대상은 표면을 그래프 밖 자원으로 읽는다. 표면만 그린 그래프가 읽기 상태로 돌려
        // 두지 않으면 검증 오류가 난다.
        REQUIRE(buffer.AddOffscreen(target.Value(), 16, 8, {0, 0, 0, 1}, reader));
        REQUIRE(renderer.DrawWindows(buffer));
        REQUIRE(bench.Settle());
        CHECK(bench.laneRenderer.Statistics().graphsExecuted == 2);
        CHECK(bench.laneRenderer.Statistics().targetsFailed == 0);
        CHECK(renderer.DroppedTargetCount() == 0);
        CHECK(bench.device.ValidationErrorCount() == 0);
        // 표면 둘과 오프스크린 대상 모두 실제로 그렸다.
        CHECK(bench.device.BoundPipelineFormats().Size() >= 3);

        renderer.ReleaseTexture(first.Value());
        renderer.ReleaseTexture(second.Value());
        renderer.ReleaseTexture(target.Value());
    }

    REQUIRE(bench.Settle());
    bench.laneRenderer.Close(bench.device);
    REQUIRE(bench.lane.Shutdown());
}

// 선형 창으로 연 렌더러는 감마 표면의 보관 pass·표면 흐림 pass·오프스크린 대상 pass를 감마
// 묶음으로, 창(스왑 체인) 대상 pass만 선형 묶음으로 그린다. 유리가 쓰는 배경 복사 텍스처도 그 pass
// 대상 형식이다(53.8절 1·4항).
TEST(UiRender_LaneRendererDrawsEachTargetWithItsBlendSpaceSet) {
    testing::LaneBench bench;
    testing::UiShaderRegistry types(bench.allocator);
    REQUIRE(types.ready);
    render::testing::RegistryShaderSet shaders(bench.allocator, bench.device, types.registry,
                                               &testing::FillUiLayout);
    REQUIRE(shaders.ready);
    REQUIRE(bench.Start());
    REQUIRE(bench.laneRenderer.Open(bench.device, shaders.set, testing::LinearWindow));
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        // 기록 장치는 OS 창을 보지 않는다(null이 아니기만 하면 된다).
        int fakeNativeWindow = 0;
        UiWindowSurfaceDesc windowDesc;
        windowDesc.nativeWindow = &fakeNativeWindow;
        windowDesc.width = 32;
        windowDesc.height = 16;
        auto surface = renderer.CreateWindowSurface(windowDesc);
        auto mask = renderer.CreateRenderTarget(16, 8, UiTextureSampling::AlphaMask);
        auto blurred = renderer.CreateRenderTarget(16, 8, UiTextureSampling::AlphaMask);
        auto target = renderer.CreateRenderTarget(32, 16, UiTextureSampling::Image);
        REQUIRE(surface && mask && blurred && target);
        REQUIRE(bench.Settle());

        // 보관 pass와 창 pass에 유리를 하나씩 두어 pass마다 배경 복사가 일어나게 한다.
        PaintList content(bench.allocator);
        REQUIRE(content.TryAddBox({Geometry::Root({8, 4}, {}), {1, 1, 1, 1}, 0}));
        REQUIRE(content.TryAddGlass(Geometry::Root({8, 4}, {}), GlassPaint{}, 1));
        DrawBatch retained(bench.allocator);
        REQUIRE(retained.Build(content));
        PaintList windowContent(bench.allocator);
        REQUIRE(windowContent.TryAddBox({Geometry::Root({16, 8}, {}), {1, 1, 1, 1}, 0}));
        REQUIRE(windowContent.TryAddGlass(Geometry::Root({16, 8}, {}), GlassPaint{}, 1));
        DrawBatch window(bench.allocator);
        REQUIRE(window.Build(windowContent));
        DrawBatch offscreen(bench.allocator);
        REQUIRE(BuildBoxes(offscreen, bench.allocator, blurred.Value(), 1));
        UiDrawBuffer buffer(bench.allocator);
        REQUIRE(buffer.AddRetainedPass(mask.Value(), 16, 8, {}, retained));
        REQUIRE(buffer.AddBlurPass(mask.Value(), blurred.Value(), 16, 8, 2.5f));
        REQUIRE(buffer.AddWindow(surface.Value(), 32, 16, {0, 0, 0, 1}, window));
        REQUIRE(buffer.AddOffscreen(target.Value(), 32, 16, {0, 0, 0, 1}, offscreen));
        REQUIRE(renderer.DrawWindows(buffer));
        REQUIRE(bench.Settle());
        // 대상마다 그래프 하나다(창, 오프스크린). 오프스크린 대상은 창 그래프가 만든 흐림 표면을
        // 그래프 밖 자원으로 읽으므로, 만든 그래프가 표면을 읽기 상태로 돌려 두어야 검증 오류가
        // 없다.
        CHECK(bench.laneRenderer.Statistics().graphsExecuted == 2);
        CHECK(bench.laneRenderer.Statistics().surfaceBlurs == 1);
        CHECK(bench.device.ValidationErrorCount() == 0);

        // 묶은 순서: 보관 pass·흐림 사슬(감마), 창 대상 pass(선형), 오프스크린 대상
        // pass(감마)다 — 형식이 바뀌는 곳은 정확히 두 번이다.
        const Span<const graphics::PixelFormat> bound = bench.device.BoundPipelineFormats();
        REQUIRE(bound.Size() >= 3);
        CHECK(bound[0] == testing::SurfaceFormat);
        CHECK(bound[bound.Size() - 1] == testing::SurfaceFormat);
        usize changes = 0;
        usize windowBinds = 0;
        for (usize index = 0; index < bound.Size(); ++index) {
            CHECK(
                (bound[index] == testing::LinearWindow || bound[index] == testing::SurfaceFormat));
            windowBinds += bound[index] == testing::LinearWindow ? 1 : 0;
            changes += index != 0 && bound[index] != bound[index - 1] ? 1 : 0;
        }

        CHECK(windowBinds != 0);
        CHECK(changes == 2);

        // 배경 복사 대상 텍스처는 보관 pass에서 감마, 창 pass에서 선형 형식이다.
        const Span<const graphics::PixelFormat> copies = bench.device.CopyPassTargetFormats();
        REQUIRE(copies.Size() == 2);
        CHECK(copies[0] == testing::SurfaceFormat);
        CHECK(copies[1] == testing::LinearWindow);

        renderer.ReleaseTexture(mask.Value());
        renderer.ReleaseTexture(blurred.Value());
        renderer.ReleaseTexture(target.Value());
        REQUIRE(renderer.DestroyWindowSurface(surface.Value()));
    }

    REQUIRE(bench.Settle());
    bench.laneRenderer.Close(bench.device);
    REQUIRE(bench.lane.Shutdown());
}

} // namespace rocks::ui
