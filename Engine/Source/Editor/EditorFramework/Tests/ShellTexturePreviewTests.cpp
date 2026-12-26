#include "TexturePreviewTestBench.h"

#include "../Private/Rendering/TexturePreviewLaneRenderer.h"
#include "../Private/Rendering/TexturePreviewPacket.h"
#include "../Private/Rendering/TexturePreviewShading.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Rendering/ShellTexturePreview.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderTargetResource.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SceneLaneRenderer.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiLaneRenderer.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 텍스처 미리보기 서비스와 lane 렌더러 시험이다(Docs/Design/TextureEditor.ko.md 7.2절). Inline 렌더
// lane과 기록 장치를 쓴다: 그리기마다 전체화면 pass 둘(배경·텍스처), 셰이더 상수 전체가 장치에 감,
// 장치에 없는 텍스처는 건너뜀, 텍스처 연결이 없을 때의 오류와 걸지 않음. 그림 자체는 셸 self-test가
// 본다.
namespace shell_texture_preview_tests_file {

using namespace rocks;
using namespace rocks::editor;
using render::testing::RecordingDevice;
using texture_preview_test::PreviewProcessor;
using texture_preview_test::TexturePreviewTestBench;

namespace {

constexpr uint32 TargetSide = 8;
constexpr uint32 SourceSide = 2;
constexpr usize SourceBytes = SourceSide * SourceSide * 4;
constexpr uint32 DrawConstantSizeShift = 32;
// 기록 장치의 상수 첫 값 배율이다(RecordingDevice::SetDrawConstants).
constexpr float RecordedConstantScale = 255.0f;

void RenderPacket(render::RenderFrameContext& context, TexturePreviewPacket& packet) noexcept {
    packet.renderer->Render(context, packet);
}

struct PreviewBench {
    SystemAllocator allocator;
    RecordingDevice device{allocator};
    render::RenderLane lane{allocator, device};
    PreviewProcessor processor{allocator, device};
    ui::UiLaneRenderer uiLane{allocator};

    bool Start() noexcept {
        render::RenderLaneConfig config;
        config.mode = render::RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        config.processor = &processor;
        return lane.Start(config) && lane.IsReady();
    }

    bool Settle() noexcept {
        auto marker = lane.PostMarker();
        return marker && lane.WaitMarker(marker.Value());
    }

    bool Submit(Span<const TexturePreviewDraw> draws) noexcept {
        auto ticket = lane.BeginFrame();
        if (!ticket) {
            return false;
        }

        auto copy = lane.Arena(ticket.Value()).TryNewArray<TexturePreviewDraw>(draws.Size());
        if (!copy) {
            lane.AbandonFrame(Move(ticket.Value()));
            return false;
        }

        for (usize index = 0; index < draws.Size(); ++index) {
            copy.Value()[index] = draws[index];
        }

        TexturePreviewPacket packet;
        packet.renderer = &processor.preview;
        packet.draws = Span<const TexturePreviewDraw>(copy.Value().Data(), draws.Size());
        return lane.SubmitFrame(Move(ticket.Value()), Move(packet), &RenderPacket) && Settle();
    }

    uint32 CountOps(RecordingDevice::Op op) const noexcept {
        uint32 count = 0;
        for (const RecordingDevice::Call& call : device.Calls()) {
            count += call.op == op ? 1u : 0u;
        }

        return count;
    }
};

} // namespace

TEST(ShellTexturePreview_LaneDrawsBackgroundAndTexture) {
    PreviewBench bench;
    REQUIRE(bench.Start());
    CHECK(bench.processor.reopened == ErrorCode::Busy);
    {
        ui::LaneUiRenderer renderer(bench.allocator, bench.lane, bench.uiLane);
        const uint8 pixels[SourceBytes]{};
        auto source = renderer.CreateTexture({.width = SourceSide, .height = SourceSide}, pixels);
        auto target =
            renderer.CreateRenderTarget(TargetSide, TargetSide, ui::UiTextureSampling::Image);
        auto other =
            renderer.CreateRenderTarget(TargetSide, TargetSide, ui::UiTextureSampling::Image);
        REQUIRE(source && target && other);
        REQUIRE(bench.Settle());

        TextureRenderInfo info;
        info.format = graphics::PixelFormat::RGBA8Unorm;
        info.width = SourceSide;
        info.height = SourceSide;
        info.mips = 1;
        TexturePreviewDraw draws[2];
        draws[0].target = renderer.HandleOf(target.Value());
        draws[0].texture = renderer.HandleOf(source.Value());
        draws[0].constants = MakeTexturePreviewConstants(info, TexturePreviewView{});
        draws[1] = draws[0];
        draws[1].target = renderer.HandleOf(other.Value());
        REQUIRE(bench.Submit(draws));
        CHECK(bench.CountOps(RecordingDevice::Op::Draw) == 4);
        CHECK(bench.lane.Failure() == ErrorCode::None);

        uint32 constants = 0;
        uint32 backgrounds = 0;
        const uint64 expected =
            (static_cast<uint64>(sizeof(render::TextureInspectorConstants))
             << DrawConstantSizeShift) |
            static_cast<uint32>(draws[0].constants.exposure[0] * RecordedConstantScale);
        for (const RecordingDevice::Call& call : bench.device.Calls()) {
            if (call.op != RecordingDevice::Op::SetDrawConstants) {
                continue;
            }

            if (call.value >> DrawConstantSizeShift ==
                sizeof(render::TexturePreviewBackgroundConstants)) {
                ++backgrounds;
            } else {
                ++constants;
                CHECK(call.value == expected);
            }
        }

        CHECK(constants == 2 && backgrounds == 2);

        // 장치에 없는 텍스처와 표시 셰이더가 없는 그리기만 건너뛴다.
        draws[0].texture = render::RenderHandle{};
        REQUIRE(bench.Submit(draws));
        CHECK(bench.CountOps(RecordingDevice::Op::Draw) == 6);
        draws[0] = draws[1];
        draws[0].kind = TexturePreviewKindCount;
        REQUIRE(bench.Submit(draws));
        CHECK(bench.CountOps(RecordingDevice::Op::Draw) == 8);
        CHECK(bench.lane.Failure() == ErrorCode::None);
        renderer.ReleaseTexture(source.Value());
        renderer.ReleaseTexture(target.Value());
        renderer.ReleaseTexture(other.Value());
    }

    REQUIRE(bench.lane.Shutdown());
    CHECK(bench.lane.Handles().Count() == 0);
}

// 정수 cube는 면을 층으로 읽는 view로 그리고, 그린 뒤 그 view를 놓는다. float cube는 그대로 묶는다.
TEST(ShellTexturePreview_LaneReadsIntegerCubeAsArray) {
    PreviewBench bench;
    REQUIRE(bench.Start());
    {
        ui::LaneUiRenderer renderer(bench.allocator, bench.lane, bench.uiLane);
        auto target =
            renderer.CreateRenderTarget(TargetSide, TargetSide, ui::UiTextureSampling::Image);
        REQUIRE(target);
        uint32 views = 0;
        for (const graphics::PixelFormat format :
             {graphics::PixelFormat::RGBA8Unorm, graphics::PixelFormat::R32Uint,
              graphics::PixelFormat::R32Sint}) {
            auto source = bench.lane.ReserveHandle(render::RenderResourceKind::Texture);
            REQUIRE(source);
            render::RenderTargetCreation creation;
            creation.handle = source.Value();
            creation.desc.dimension = graphics::TextureDimension::TextureCube;
            creation.desc.width = SourceSide;
            creation.desc.height = SourceSide;
            creation.desc.format = format;
            creation.desc.usage = graphics::TextureUsage::RenderTarget;
            REQUIRE(bench.lane.PostResource(Move(creation), &render::CreateRenderTargetOnLane));
            REQUIRE(bench.Settle());

            const TexturePreviewComponent component =
                DescribeTexturePreview(format, graphics::ChannelSwizzle{}).component;
            TexturePreviewDraw draw[1];
            draw[0].target = renderer.HandleOf(target.Value());
            draw[0].texture = source.Value();
            draw[0].kind =
                FindTexturePreviewKind(graphics::TextureDimension::TextureCube, component);
            const uint32 before = bench.CountOps(RecordingDevice::Op::Draw);
            const usize retires = bench.device.PendingRetireCount();
            REQUIRE(bench.Submit(draw));
            views += component != TexturePreviewComponent::Float ? 1u : 0u;
            CHECK(bench.CountOps(RecordingDevice::Op::Draw) == before + 2);
            CHECK(bench.CountOps(RecordingDevice::Op::CreateTextureView) == views);
            CHECK(bench.device.PendingRetireCount() <= retires + 1);
            CHECK(bench.lane.Failure() == ErrorCode::None);
            REQUIRE(bench.lane.Retire(source.Value()));
        }

        CHECK(views == 2);
        renderer.ReleaseTexture(target.Value());
    }

    REQUIRE(bench.lane.Shutdown());
    CHECK(bench.lane.Handles().Count() == 0 && bench.device.PendingRetireCount() == 0);
}

// 셰이더 집합을 바꾸면 새 집합의 파이프라인으로 그린다. 열지 않은 렌더러는 받지 않는다.
TEST(ShellTexturePreview_LaneAdoptsReloadedShaders) {
    PreviewBench bench;
    CHECK(bench.processor.Reload().Error() == ErrorCode::NotReady);
    REQUIRE(bench.Start());
    {
        ui::LaneUiRenderer renderer(bench.allocator, bench.lane, bench.uiLane);
        const uint8 pixels[SourceBytes]{};
        auto source = renderer.CreateTexture({.width = SourceSide, .height = SourceSide}, pixels);
        auto target =
            renderer.CreateRenderTarget(TargetSide, TargetSide, ui::UiTextureSampling::Image);
        REQUIRE(source && target);
        REQUIRE(bench.Settle());

        TextureRenderInfo info;
        info.format = graphics::PixelFormat::RGBA8Unorm;
        info.width = SourceSide;
        info.height = SourceSide;
        info.mips = 1;
        TexturePreviewDraw draw[1];
        draw[0].target = renderer.HandleOf(target.Value());
        draw[0].texture = renderer.HandleOf(source.Value());
        draw[0].constants = MakeTexturePreviewConstants(info, TexturePreviewView{});
        REQUIRE(bench.Submit(draw));
        const uint32 before = bench.CountOps(RecordingDevice::Op::Draw);
        REQUIRE(bench.processor.Reload());
        REQUIRE(bench.Submit(draw));
        CHECK(bench.CountOps(RecordingDevice::Op::Draw) == before * 2);
        CHECK(bench.lane.Failure() == ErrorCode::None);
        renderer.ReleaseTexture(source.Value());
        renderer.ReleaseTexture(target.Value());
    }

    REQUIRE(bench.lane.Shutdown());
}

// 장면 연결(텍스처 캐시)이 없으면 텍스처를 얻지 못하고 그리기를 걸지 않는다.
TEST(ShellTexturePreview_NeedsTextureCache) {
    PreviewBench bench;
    REQUIRE(bench.Start());
    {
        ui::LaneUiRenderer renderer(bench.allocator, bench.lane, bench.uiLane);
        WorkerScheduler scheduler(bench.allocator);
        render::SceneLaneRenderer sceneLane(
            bench.allocator, render::RendererDesc{&scheduler, render::DefaultFrameSlots},
            render::RendererGpuDesc{});
        ShellSceneRendering scenes(bench.allocator, bench.lane, bench.device, sceneLane, renderer);
        ShellTexturePreview textures(bench.allocator, scenes, bench.processor.preview);
        CHECK(!textures.IsReady());

        AssetId id;
        id.value.high = 1;
        CHECK(textures.Acquire(id).Error() == ErrorCode::NotReady);
        textures.Release(id);
        TextureRenderInfo info;
        CHECK(!textures.Find(id, info));

        auto target = scenes.CreateRenderTarget(TargetSide, TargetSide);
        REQUIRE(target);
        TexturePreviewView view;
        view.texture = id;
        CHECK(textures.Draw(target.Value(), view).Error() == ErrorCode::NotReady);
        CHECK(!textures.IsPending(target.Value()));
        CHECK(textures.Draw(ui::UiTextureId{}, view).Error() == ErrorCode::InvalidArgument);
        view.lod = platform::PlatformMath::Infinity<float>();
        CHECK(textures.Draw(target.Value(), view).Error() == ErrorCode::InvalidArgument);

        CHECK(textures.ShareTexture(id).Error() == ErrorCode::NotReady);

        // 건 것이 없으면 프레임을 보내지 않는다.
        textures.Cancel(target.Value());
        textures.Frame();
        CHECK(textures.FramesSubmitted() == 0);
        CHECK(bench.CountOps(RecordingDevice::Op::Draw) == 0);
        scenes.ReleaseRenderTarget(target.Value());
    }

    REQUIRE(bench.lane.Shutdown());
}

// 그리기 하나는 전체화면 pass 둘(배경·텍스처)이다.
constexpr uint32 DrawsPerRequest = 2;
constexpr uint64 CachedTexture = 11;

// 텍스처 하나를 올리고 타깃을 만든다.
bool OpenCachedTexture(TexturePreviewTestBench& bench, TexturePreviewView& view,
                       ui::UiTextureId& target) noexcept {
    view.texture = asset_test::FixedId(CachedTexture);
    if (!bench.assets.AddTexture({CachedTexture}) || !bench.Start() ||
        !bench.textures->Acquire(view.texture)) {
        return false;
    }

    auto made = bench.scenes->CreateRenderTarget(TargetSide, TargetSide);
    if (!made) {
        return false;
    }

    target = made.Value();
    return true;
}

// 올라오기 전에는 걸지 않는다. 같은 타깃에 두 번 걸면 한 번 그리고, 보낸 뒤에는 남지 않는다.
TEST(ShellTexturePreview_DrawsReadyTextureOnce) {
    TexturePreviewTestBench bench;
    TexturePreviewView view;
    ui::UiTextureId target;
    REQUIRE(OpenCachedTexture(bench, view, target));
    ShellTexturePreview& textures = *bench.textures;
    CHECK(textures.IsReady());
    CHECK(textures.Draw(target, view).Error() == ErrorCode::NotReady);
    CHECK(textures.ShareTexture(view.texture).Error() == ErrorCode::NotReady);
    CHECK(!textures.IsPending(target));

    REQUIRE(bench.assets.RunFrame());
    TextureRenderInfo info;
    REQUIRE(textures.Find(view.texture, info));
    CHECK(info.state == TextureRenderState::Ready && !info.refreshing);
    // 이은 UI 텍스처는 캐시의 텍스처 그대로다.
    auto shared = textures.ShareTexture(view.texture);
    REQUIRE(shared);
    CHECK(bench.renderer->HandleOf(shared.Value()) == info.handle);
    textures.UnshareTexture(shared.Value());
    CHECK(bench.renderer->HandleOf(shared.Value()).IsNull());
    REQUIRE(textures.Draw(target, view));
    view.desaturate = true;
    REQUIRE(textures.Draw(target, view));
    CHECK(textures.IsPending(target));
    textures.Frame();
    CHECK(textures.FramesSubmitted() == 1 && !textures.IsPending(target));
    CHECK(bench.Draws() == DrawsPerRequest);
    textures.Frame();
    CHECK(textures.FramesSubmitted() == 1);
    CHECK(bench.assets.lane.Failure() == ErrorCode::None);
    bench.scenes->ReleaseRenderTarget(target);
    textures.Release(view.texture);
}

// 건 뒤에 취소하거나 타깃·텍스처를 놓으면 보내지 않는다.
TEST(ShellTexturePreview_DropsReleasedRequests) {
    TexturePreviewTestBench bench;
    TexturePreviewView view;
    ui::UiTextureId target;
    REQUIRE(OpenCachedTexture(bench, view, target));
    REQUIRE(bench.assets.RunFrame());
    ShellTexturePreview& textures = *bench.textures;
    REQUIRE(textures.Draw(target, view));
    textures.Cancel(target);
    CHECK(!textures.IsPending(target));
    textures.Frame();

    auto other = bench.scenes->CreateRenderTarget(TargetSide, TargetSide);
    REQUIRE(other);
    REQUIRE(textures.Draw(other.Value(), view));
    bench.scenes->ReleaseRenderTarget(other.Value());
    textures.Frame();
    CHECK(!textures.IsPending(other.Value()));

    REQUIRE(textures.Draw(target, view));
    textures.Release(view.texture);
    textures.Frame();
    CHECK(!textures.IsPending(target));
    CHECK(textures.FramesSubmitted() == 0 && bench.Draws() == 0);
    bench.scenes->ReleaseRenderTarget(target);
}

// 프레임을 보내지 못하면 건 것을 남겨 다음에 보낸다.
TEST(ShellTexturePreview_RetriesAfterFailedSubmit) {
    TexturePreviewTestBench bench;
    TexturePreviewView view;
    ui::UiTextureId target;
    REQUIRE(OpenCachedTexture(bench, view, target));
    REQUIRE(bench.assets.RunFrame());
    ShellTexturePreview& textures = *bench.textures;
    REQUIRE(textures.Draw(target, view));
    {
        // 다른 프레임 ticket이 나가 있으면 lane이 거절한다.
        auto held = bench.assets.lane.BeginFrame();
        REQUIRE(held);
        textures.Frame();
        CHECK(textures.IsPending(target) && textures.FramesSubmitted() == 0);
        bench.assets.lane.AbandonFrame(Move(held.Value()));
    }

    textures.Frame();
    CHECK(!textures.IsPending(target) && textures.FramesSubmitted() == 1);
    CHECK(bench.Draws() == DrawsPerRequest);
    bench.scenes->ReleaseRenderTarget(target);
    textures.Release(view.texture);
}

// 다시 저장하면 새 판이 올라올 때까지 옛 판을 그리고, 그 뒤에는 새 판이다(걸어 둔 그리기도).
TEST(ShellTexturePreview_FollowsSavedVersion) {
    texture_cache_test::TextureRenderCacheRig version;
    texture_cache_test::TextureNode changed{CachedTexture};
    changed.alpha = TextureSwizzle::Zero;
    REQUIRE(version.ready && version.AddTexture(changed));
    TexturePreviewTestBench bench;
    TexturePreviewView view;
    ui::UiTextureId target;
    REQUIRE(OpenCachedTexture(bench, view, target));
    REQUIRE(bench.assets.RunFrame());
    ShellTexturePreview& textures = *bench.textures;
    TextureRenderInfo old;
    REQUIRE(textures.Find(view.texture, old));

    REQUIRE(bench.assets.Save(version, {CachedTexture}));
    (void)bench.assets.cache->Update();
    TextureRenderInfo now;
    REQUIRE(textures.Find(view.texture, now));
    CHECK(now.refreshing && now.state == TextureRenderState::Ready && now.handle == old.handle);
    REQUIRE(textures.Draw(target, view));
    textures.Frame();
    CHECK(bench.Draws() == DrawsPerRequest);

    REQUIRE(textures.Draw(target, view));
    REQUIRE(bench.assets.RunFrame());
    CHECK(bench.PublishSaved() == 1);
    REQUIRE(textures.Find(view.texture, now));
    CHECK(!now.refreshing && now.state == TextureRenderState::Ready);
    CHECK(!(now.handle == old.handle));
    CHECK(now.swizzle.alpha == graphics::SwizzleSource::Zero);
    textures.Frame();
    CHECK(bench.Draws() == DrawsPerRequest * 2);
    bench.assets.cache->ReleaseRetired(1);
    CHECK(bench.assets.lane.Failure() == ErrorCode::None);
    bench.scenes->ReleaseRenderTarget(target);
    textures.Release(view.texture);
}

// 건 뒤에 텍스처를 놓고 다시 얻으면 올라올 때까지 남겨 두었다가 그린다.
TEST(ShellTexturePreview_WaitsForReloadedTexture) {
    TexturePreviewTestBench bench;
    TexturePreviewView view;
    ui::UiTextureId target;
    REQUIRE(OpenCachedTexture(bench, view, target));
    REQUIRE(bench.assets.RunFrame());
    ShellTexturePreview& textures = *bench.textures;
    REQUIRE(textures.Draw(target, view));
    textures.Release(view.texture);
    REQUIRE(textures.Acquire(view.texture));
    textures.Frame();
    CHECK(textures.IsPending(target) && textures.FramesSubmitted() == 0);

    REQUIRE(bench.assets.RunFrame());
    textures.Frame();
    CHECK(!textures.IsPending(target) && textures.FramesSubmitted() == 1);
    CHECK(bench.Draws() == DrawsPerRequest);
    bench.scenes->ReleaseRenderTarget(target);
    textures.Release(view.texture);
}

} // namespace shell_texture_preview_tests_file
