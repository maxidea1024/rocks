#include "VirtualTextureSelfTest.h"
#include "SandboxShaders.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/FrameArena.h>
#include <Graphics/DeviceCaps.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/CopyTextureRegionPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualTextureCells.h>
#include <Renderer/VirtualTextureGpu.h>
#include <stdio.h>

// 본문은 rocks 안 이름 공간에 둔다(유니티 묶음 모호성 — PixelStorageSelfTest.cpp와 같다).
namespace rocks::virtual_texture_self_test {

namespace {

using graphics::PixelFormat;
using render::VirtualTexturePage;

constexpr render::RenderSceneId TestScene{3, 1, 0};

constexpr uint32 TileSize = 16;
constexpr uint32 TileBorder = 4;
constexpr uint32 PaddedTile = TileSize + TileBorder * 2;
constexpr uint32 LayerCount = 2;
// 중간 텍스처에서 한 줄에 놓는 타일 수다.
constexpr uint32 AtlasColumns = 8;

constexpr uint32 ScreenWidth = 64;
constexpr uint32 ScreenHeight = 48;
constexpr uint32 FeedbackTile = 4;
// 피드백이 모든 픽셀을 한 번 지나는 프레임 수다.
constexpr uint32 FeedbackRound = FeedbackTile * FeedbackTile;
// 자리 잡기를 기다리는 상한이다. 넘으면 통계를 적고 실패한다.
constexpr uint32 MaxSettleFrames = 400;
// 8 bit 값의 허용 차이다. 표본 자리의 정밀도(1/256 texel)와 반올림이다.
constexpr int32 ColorTolerance = 2;

TraceScopeName PatternDrawName("SelfTest.VirtualTexturePattern");
TraceScopeName PatternCopyName("SelfTest.VirtualTextureCopy");
TraceScopeName ScreenDrawName("SelfTest.VirtualTextureScreen");

// VirtualTexturePattern.rsf의 그리기별 상수다.
struct PatternConstants {
    uint32 page[4] = {};
    int32 tile[4] = {};
    int32 extent[4] = {};
};

// VirtualTextureRead.rsf의 그리기별 상수다.
struct ReadConstants {
    render::VirtualTextureLookupConstants lookup{};
    render::VirtualTextureFeedbackConstants feedback{};
    float view[4] = {};
    // view의 왼쪽 위 UV에서 float로 줄이며 잃은 만큼, Wrap인지, 0이다.
    float viewLow[4] = {};
};

static_assert(sizeof(ReadConstants) == 112);

// 화면 왼쪽 위의 UV와 픽셀마다의 변화량이다.
struct TestCamera {
    double originX = 0.0;
    double originY = 0.0;
    float stepX = 0.0f;
    float stepY = 0.0f;
    bool wraps = false;
};

// 화면이 보는 자리다(level 0의 texel). 픽셀 하나가 texelsPerPixel texel이고, level은 그때 읽을
// 것이다.
struct TestView {
    const char* step = nullptr;
    double texelX = 0.0;
    double texelY = 0.0;
    float texelsPerPixel = 1.0f;
    uint32 level = 0;
    // 좌표를 되풀이한다. adaptive에만 있다.
    bool wraps = false;
};

// 가상 텍스처의 모양과 그것을 보는 화면이다. 정사각형이 아니고, 가장 거친 level은 2 × 1 페이지다.
struct TestShape {
    uint32 PagesWide(uint32 level) const noexcept {
        return math::Max(columns >> level, 1u);
    }

    uint32 PagesHigh(uint32 level) const noexcept {
        return math::Max(rows >> level, 1u);
    }

    TestCamera CameraOf(const TestView& view) const noexcept {
        TestCamera camera;
        camera.originX = view.texelX / (double{TileSize} * columns);
        camera.originY = view.texelY / (double{TileSize} * rows);
        camera.stepX = view.texelsPerPixel / static_cast<float>(columns * TileSize);
        camera.stepY = view.texelsPerPixel / static_cast<float>(rows * TileSize);
        camera.wraps = view.wraps;
        return camera;
    }

    const char* name = nullptr;
    uint32 columns = 1;
    uint32 rows = 1;
    uint32 maxLevel = 0;
    // adaptive의 셰이더로 읽는다. 작으면 칸은 없다.
    bool isAdaptive = false;
    // 마지막 화면은 edit을 비춘다. level은 2다.
    Span<const TestView> views;
    // 바꿔 보는 level 2의 페이지다. 둘레의 페이지와 그 조상이 모두 있어야 한다.
    VirtualTexturePage edit;
};

constexpr TestView PlainViews[] = {
    // 확대해서 페이지 경계를 지나는 화면이다.
    {"magnified", 76.8, 51.2, 0.5f, 0},
    // 가상 텍스처의 네 끝을 벗어나는 화면이다. 픽셀 하나가 4.4 texel이라 level 2다.
    {"beyond the edges", -11.0, -26.9, 4.4f, 2},
};

// 긴 축이 페이지 2^20개라 칸 하나가 1024 × 1024 페이지다. 1 근처에서 float 하나의 간격이 texel
// 하나라, UV의 낮은 쪽을 잃으면 무늬가 밀린다.
constexpr uint32 LargeColumns = 1u << 20;
constexpr uint32 LargeRows = 1u << 19;
constexpr double LargeWidth = double{LargeColumns} * TileSize;
constexpr double LargeHeight = double{LargeRows} * TileSize;
constexpr TestView AdaptiveViews[] = {
    // 칸 넷이 만나는 자리다.
    {"where four cells meet", (LargeColumns - 1024.0) * TileSize - 13.2,
     (LargeRows - 1024.0) * TileSize - 9.8, 0.5f, 0},
    {"beyond the near edges", -40.3, -60.7, 1.0f, 0},
    // UV의 낮은 쪽이 여러 페이지인 자리다. 화면 전체가 모서리의 texel 하나다.
    {"far beyond the edges", -100.3 * LargeWidth, 100.7 * LargeHeight, 1.0f, 0},
    {"wrapped around the corner", -20.3, -30.7, 1.0f, 0, true},
    // 칸보다 거친 level이다.
    {"coarser than the cells", 0.3 * LargeWidth, 0.4 * LargeHeight, 2252.8f, 11},
    {"beyond the far edges", LargeWidth - 200.6, LargeHeight - 150.4, 4.4f, 2},
};

constexpr TestShape PlainShape{"plain", 16, 8, 3, false, PlainViews, {2, 1, 1}};
// 칸으로 나누기에는 작다. 보통의 것과 같은 화면이 나와야 한다.
constexpr TestShape SmallAdaptiveShape{"small adaptive", 16, 8, 3, true, PlainViews, {2, 1, 1}};
constexpr TestShape AdaptiveShape{"adaptive",
                                  LargeColumns,
                                  LargeRows,
                                  19,
                                  true,
                                  AdaptiveViews,
                                  {2, LargeColumns / 4 - 2, LargeRows / 4 - 2}};

// 8 bit 색 다섯 채널이다: layer 0의 rgba와 layer 1이다.
struct PatternColor {
    double channels[5] = {};
};

// VirtualTexturePattern.rsf PatternPS의 CPU 거울이다.
PatternColor PatternTexel(const TestShape& shape, int32 x, int32 y, uint32 level,
                          uint32 epoch) noexcept {
    const int32 width = static_cast<int32>(shape.PagesWide(level) * TileSize);
    const int32 height = static_cast<int32>(shape.PagesHigh(level) * TileSize);
    const uint32 texelX = static_cast<uint32>(math::Clamp(x, 0, width - 1));
    const uint32 texelY = static_cast<uint32>(math::Clamp(y, 0, height - 1));
    const uint32 odd = (texelX + texelY + epoch) & 1u;
    PatternColor color;
    const uint32 shade = level & 3u;
    color.channels[0] = (texelX / TileSize & 15u) * 16.0;
    color.channels[1] = (texelY / TileSize & 15u) * 16.0;
    color.channels[2] = 64.0 + 64.0 * odd;
    color.channels[3] = 16.0 + 32.0 * shade;
    color.channels[4] = 24.0 + 48.0 * shade;
    return color;
}

// 페이지마다 색이 다른 무늬를 중간 텍스처에 그려 풀에 복사한다.
class PatternProducer final : public render::VirtualTextureProducer {
public:
    PatternProducer(Allocator& allocator, graphics::Device& device, const TestShape& shape) noexcept
        : device_(device), shape_(shape), epochs_(allocator) {
    }

    bool Open() noexcept {
        graphics::PipelineDesc desc;
        desc.colorTargetCount = LayerCount;
        desc.colorFormats[0] = PixelFormat::RGBA8Unorm;
        desc.colorFormats[1] = PixelFormat::R8Unorm;
        desc.drawConstantBytes = sizeof(PatternConstants);
        auto pipeline = ::sandbox::shaders::CreateGraphicsPipeline(
            device_, ::sandbox::shaders::FullScreenVS, ::sandbox::shaders::VirtualTexturePatternPS,
            desc);
        if (pipeline) {
            pipeline_ = pipeline.Value();
        }

        return pipeline.IsOk();
    }

    void Close() noexcept {
        if (!pipeline_.IsNull()) {
            device_.Retire(pipeline_);
        }
    }

    bool Prepare(const VirtualTexturePage&) noexcept override {
        return true;
    }

    Result<void> Produce(const render::VirtualTextureProduceContext& context,
                         Span<const render::VirtualTexturePageTarget> pages) noexcept override {
        render::RenderGraph& graph = context.graph;
        const uint32 count = static_cast<uint32>(pages.Size());
        auto memory =
            graph.Arena().TryAllocate(count * sizeof(PatternConstants), alignof(PatternConstants));
        auto regionMemory = graph.Arena().TryAllocate(count * sizeof(graphics::TextureCopyRegion),
                                                      alignof(graphics::TextureCopyRegion));
        if (!memory || !regionMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto* draws = static_cast<PatternConstants*>(memory.Value());
        auto* regions = static_cast<graphics::TextureCopyRegion*>(regionMemory.Value());
        for (uint32 index = 0; index < count; ++index) {
            const VirtualTexturePage& page = pages[index].page;
            const IntVec2 origin(static_cast<int32>(index % AtlasColumns * PaddedTile),
                                 static_cast<int32>(index / AtlasColumns * PaddedTile));
            PatternConstants& draw = draws[index];
            draw = PatternConstants{
                {page.x, page.y, page.level, epoch},
                {origin.x, origin.y, static_cast<int32>(TileBorder), static_cast<int32>(TileSize)},
                {static_cast<int32>(shape_.PagesWide(page.level) * TileSize),
                 static_cast<int32>(shape_.PagesHigh(page.level) * TileSize), 0, 0}};
            graphics::TextureCopyRegion& region = regions[index];
            region = graphics::TextureCopyRegion{};
            region.sourceOffset = origin;
            region.destinationOffset = context.TileOrigin(pages[index].tile);
            region.size = IntVec2(static_cast<int32>(PaddedTile), static_cast<int32>(PaddedTile));
            if (auto noted = epochs_.InsertOrAssign(page.Key(), epoch); !noted) {
                return Result<void>::Failure(noted.Error());
            }
        }

        produced += count;
        render::GraphTexture layers[LayerCount];
        render::GraphPassAccesses accesses(graph);
        for (uint32 layer = 0; layer < LayerCount; ++layer) {
            graphics::TextureDesc desc;
            desc.width = AtlasColumns * PaddedTile;
            desc.height = (count + AtlasColumns - 1) / AtlasColumns * PaddedTile;
            desc.format = context.layout.layers[layer];
            desc.usage = graphics::TextureUsage::RenderTarget;
            auto created = graph.CreateTexture(desc, "VirtualTexturePattern");
            if (!created) {
                return Result<void>::Failure(created.Error());
            }

            layers[layer] = created.Value();
            accesses.RenderTarget(layers[layer]);
        }

        const graphics::PipelineHandle pipeline = pipeline_;
        auto drawn = graph.AddPass(
            PatternDrawName, render::GraphPassKind::Raster, render::GraphPassFlags::None, accesses,
            [pipeline, draws, count](render::GraphPassContext& pass) noexcept {
                graphics::CommandContext& commands = pass.Commands();
                commands.SetPipeline(pipeline);
                for (uint32 index = 0; index < count; ++index) {
                    // 삼각형이 타일을 덮도록 화면을 타일로 좁힌다.
                    const PatternConstants& draw = draws[index];
                    const auto x = static_cast<uint32>(draw.tile[0]);
                    const auto y = static_cast<uint32>(draw.tile[1]);
                    commands.SetViewport(
                        graphics::Viewport{static_cast<float>(x), static_cast<float>(y),
                                           static_cast<float>(PaddedTile),
                                           static_cast<float>(PaddedTile), 0.0f, 1.0f});
                    commands.SetScissor(graphics::ScissorRect{x, y, PaddedTile, PaddedTile});
                    if (commands.SetDrawConstants(graphics::DrawConstantBytes(draw))) {
                        render::DrawFullscreenTriangle(commands);
                    }
                }
            });
        if (!drawn) {
            return Result<void>::Failure(drawn.Error());
        }

        for (uint32 layer = 0; layer < LayerCount; ++layer) {
            auto copied = render::AddCopyTextureRegionPass(
                graph, PatternCopyName, context.layers[layer], layers[layer],
                Span<const graphics::TextureCopyRegion>(regions, count));
            if (!copied) {
                return Result<void>::Failure(copied.Error());
            }
        }

        return Result<void>::Success();
    }

    // 페이지를 마지막으로 그린 차례의 무늬다.
    uint32 EpochOf(const VirtualTexturePage& page) const noexcept {
        const uint32* found = epochs_.Find(page.Key());
        return found != nullptr ? *found : 0u;
    }

    uint32 epoch = 0;
    uint32 produced = 0;

private:
    graphics::Device& device_;
    const TestShape& shape_;
    graphics::PipelineHandle pipeline_;
    HashMap<uint64, uint32> epochs_;
};

// 가상 텍스처 하나를 프레임마다 그리고 화면을 CPU 계산과 견준다.
class VirtualTextureBench {
public:
    // shape은 bench보다 오래 살아야 한다.
    VirtualTextureBench(const char* backend, const TestShape& shape, graphics::Device& device,
                        Allocator& allocator, render::ShaderSet& set) noexcept
        : backend_(backend), shape_(shape), device_(device), allocator_(allocator), set_(set),
          handles_(allocator), pool_(allocator, device), arena_(allocator),
          cache_(allocator, device), retired_(allocator), textures_(allocator),
          producer_(allocator, device, shape), earlier_(allocator), page_(allocator),
          level_(allocator) {
        hasFeedback_ =
            device.Caps().features.pixelStores && device.Caps().limits.pixel.storageImages > 0;
    }

    bool Open() noexcept {
        render::VirtualTextureSettings settings;
        settings.feedbackTileSize = FeedbackTile;
        settings.poolSizeMegabytes = 1;
        settings.budget.pages = 4;
        textures_.SetSettings(settings);
        graphics::PipelineDesc desc;
        desc.colorTargetCount = 2;
        desc.colorFormats[0] = PixelFormat::RGBA8Unorm;
        desc.colorFormats[1] = PixelFormat::RGBA8Unorm;
        desc.drawConstantBytes = sizeof(ReadConstants);
        if (hasFeedback_) {
            desc.bindings.writableTextures[0] = "Board";
        }

        auto pipeline = ::sandbox::shaders::CreateGraphicsPipeline(
            device_, ::sandbox::shaders::FullScreenVS, PixelShader(), desc);
        Check(pipeline.IsOk(), "the pipeline that reads the pages is created");
        if (pipeline) {
            pipeline_ = pipeline.Value();
        }

        Check(producer_.Open(), "the pipeline that draws the pages is created");
        Check(textures_.Open(set_).IsOk(), "the virtual texture shaders are in the engine set");
        render::VirtualTexturePoolLayout layout;
        layout.tileSize = TileSize;
        layout.border = TileBorder;
        layout.layerCount = LayerCount;
        layout.layers[0] = PixelFormat::RGBA8Unorm;
        layout.layers[1] = PixelFormat::R8Unorm;
        render::VirtualTextureDesc texture;
        texture.scene = TestScene;
        texture.columns = shape_.columns;
        texture.rows = shape_.rows;
        texture.maxLevel = shape_.maxLevel;
        texture.isAdaptive = shape_.isAdaptive;
        texture.producer = &producer_;
        auto added = textures_.Add(device_, layout, texture, frame_);
        Check(added.IsOk(), "the virtual texture is added");
        if (added) {
            texture_ = added.Value();
        }

        return failures_ == 0;
    }

    void Run() noexcept {
        Look(shape_.views[0]);
        Frame(false);
        Check(!shown_, "nothing is shown before the coarse pages are drawn");
        Frame(true);
        Check(shown_, "the coarse pages are shown in the next frame");
        Compare(shape_.maxLevel);
        for (const TestView& view : shape_.views) {
            Look(view);
            Settle();
            Compare(view.level);
            ComparePages(view.level);
        }

        const render::VirtualTextureCells* const cells = textures_.System().Cells(texture_);
        const bool usesCells =
            shape_.isAdaptive && render::UsesVirtualTextureCells(shape_.columns, shape_.rows);
        Check((cells != nullptr) == usesCells, "only a large adaptive page table has cells");

        // 페이지 하나의 안쪽만 바꾼다. 그 조상도 함께 다시 그린다.
        step_ = "after a change";
        producer_.epoch = 1;
        const VirtualTexturePage& edit = shape_.edit;
        const Vec2d pages(shape_.PagesWide(edit.level), shape_.PagesHigh(edit.level));
        render::VirtualTextureRegion region;
        region.min = Vec2d((edit.x + 0.4) / pages.x, (edit.y + 0.4) / pages.y);
        region.max = Vec2d((edit.x + 0.6) / pages.x, (edit.y + 0.6) / pages.y);
        textures_.Invalidate(texture_, region, render::VirtualTextureDirty::Normal, frame_ + 1);
        Settle();
        // 화면이 읽지 않는 조상은 다시 그리지 않고 풀에서 뺄 수 있다.
        const VirtualTexturePage parent{edit.level + 1, edit.x >> 1, edit.y >> 1};
        const bool isParentCurrent =
            producer_.EpochOf(parent) == 1 || textures_.System().Pages(texture_)->Find(parent) ==
                                                  render::VirtualTexturePageMap::NoTile;
        Check(producer_.EpochOf(edit) == 1 && isParentCurrent, "the changed pages are drawn again");
        Check(producer_.EpochOf({edit.level, edit.x - 1, edit.y}) == 0 &&
                  producer_.EpochOf({edit.level, edit.x + 1, edit.y}) == 0,
              "the pages around them are not");
        Compare(edit.level);

        step_ = "after a pool resize";
        producer_.epoch = 0;
        render::VirtualTextureSettings settings = textures_.Settings();
        settings.poolSizeMegabytes = 2;
        textures_.SetSettings(settings);
        earlier_.Clear();
        Frame(false);
        Check(!shown_, "nothing is shown while the pool is empty");
        Settle();
        Compare(edit.level);
        ComparePages(edit.level);
    }

    uint32 Close() noexcept {
        Check(device_.WaitIdle().IsOk(), "the device finishes the frames");
        textures_.Release(device_, retired_);
        ReleaseHandles();
        if (!pipeline_.IsNull()) {
            device_.Retire(pipeline_);
        }

        producer_.Close();
        Check(device_.WaitIdle().IsOk(), "the device finishes the cleanup");
        Check(handles_.Count() == 0, "every texture is handed back");
        printf("    %s %s virtual texture: %u frames, %u tiles drawn, feedback %s\n", backend_,
               shape_.name, static_cast<unsigned>(frame_), producer_.produced,
               hasFeedback_ ? "from the pixel shader" : "replaced by preloads");
        return failures_;
    }

private:
    const shader::ShaderTypeDesc& PixelShader() const noexcept {
        if (shape_.isAdaptive) {
            return hasFeedback_ ? ::sandbox::shaders::VirtualTextureAdaptiveFeedbackPS
                                : ::sandbox::shaders::VirtualTextureAdaptiveReadPS;
        }

        return hasFeedback_ ? ::sandbox::shaders::VirtualTextureFeedbackPS
                            : ::sandbox::shaders::VirtualTextureReadPS;
    }

    void Check(bool condition, const char* what) noexcept {
        if (!condition) {
            ++failures_;
            printf("  [FAIL] %s %s virtual texture, %s, frame %u: %s\n", backend_, shape_.name,
                   step_, static_cast<unsigned>(frame_), what);
        }
    }

    void Look(const TestView& view) noexcept {
        step_ = view.step;
        camera_ = shape_.CameraOf(view);
        earlier_.Clear();
        bool noted = true;
        const auto note = [&](const VirtualTexturePage& page, uint32) noexcept {
            noted = earlier_.Add(page.Key()).IsOk() && noted;
        };
        if (const auto* const pages = textures_.System().Pages(texture_); pages != nullptr) {
            pages->ForEach(note);
        }

        Check(noted, "the pages of the last view are noted");
    }

    // 프레임 하나를 그린다. capture면 화면을 읽는다.
    void Frame(bool capture) noexcept {
        ++frame_;
        shown_ = false;
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device_;
        graphDesc.handles = &handles_;
        graphDesc.pool = &pool_;
        graphDesc.arena = &arena_;
        graphDesc.frame = frame_;
        render::RenderHandle images[2];
        {
            render::RenderGraph graph(graphDesc);
            const render::SceneGpuFrame frame{device_, handles_, graph, cache_,
                                              set_,    retired_, frame_};
            textures_.BeginFrame(frame);
            textures_.Update(TestScene, frame_);
            const IntVec2 views[] = {IntVec2(ScreenWidth, ScreenHeight)};
            const bool recorded = textures_.AddPasses(frame, TestScene).IsOk() &&
                                  textures_.PrepareFeedback(frame, TestScene, views).IsOk() &&
                                  AddScreenPass(frame, capture, images);
            Check(recorded, "the passes are recorded");
            const bool executed = recorded && graph.Execute().IsOk();
            Check(executed, "the graph executes");
            if (!executed) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            textures_.Complete(executed);
        }

        // 피드백이 프레임 수로 정해진 때에 오게 한다.
        Check(device_.WaitIdle().IsOk(), "the device finishes the frame");
        if (capture && shown_) {
            Check(ReadImage(images[0], page_) && ReadImage(images[1], level_),
                  "the screen reads back");
        }

        for (const render::RenderHandle image : images) {
            if (!image.IsNull()) {
                (void)retired_.TryPushBack(image);
            }
        }

        ReleaseHandles();
    }

    // 가상 텍스처가 준비되었으면 화면을 그린다.
    bool AddScreenPass(const render::SceneGpuFrame& frame, bool capture,
                       render::RenderHandle (&images)[2]) noexcept {
        auto bound = textures_.Binding(frame, texture_);
        if (!bound) {
            return false;
        }

        const render::VirtualTextureBinding binding = bound.Value();
        if (!binding.ready) {
            return true;
        }

        const render::VirtualTextureFeedbackBinding feedback = textures_.Feedback(TestScene, 0);
        if (feedback.board.IsNull()) {
            return false;
        }

        render::RenderGraph& graph = frame.graph;
        ReadConstants constants;
        constants.lookup = binding.constants;
        constants.feedback = feedback.constants;
        constants.view[0] = static_cast<float>(camera_.originX);
        constants.view[1] = static_cast<float>(camera_.originY);
        constants.view[2] = camera_.stepX;
        constants.view[3] = camera_.stepY;
        constants.viewLow[0] = static_cast<float>(camera_.originX - constants.view[0]);
        constants.viewLow[1] = static_cast<float>(camera_.originY - constants.view[1]);
        constants.viewLow[2] = camera_.wraps ? 1.0f : 0.0f;
        render::GraphPassAccesses accesses(graph);
        for (render::RenderHandle& image : images) {
            graphics::TextureDesc desc;
            desc.width = ScreenWidth;
            desc.height = ScreenHeight;
            desc.format = PixelFormat::RGBA8Unorm;
            desc.usage = graphics::TextureUsage::RenderTarget;
            auto created = graph.CreateTexture(desc, "VirtualTextureScreen");
            if (!created) {
                return false;
            }

            accesses.RenderTarget(created.Value());
            if (capture) {
                auto exported = graph.ExportTexture(created.Value());
                if (!exported) {
                    return false;
                }

                image = exported.Value();
            }
        }

        accesses.Texture(binding.pageTable, graphics::ResourceAccess::SrvGraphics)
            .Texture(binding.layers[0], graphics::ResourceAccess::SrvGraphics)
            .Texture(binding.layers[1], graphics::ResourceAccess::SrvGraphics);
        render::GraphTextureView board;
        if (hasFeedback_) {
            graphics::TextureViewDesc viewDesc;
            viewDesc.mipCount = 1;
            viewDesc.access = graphics::ViewAccess::ReadWrite;
            auto view = graph.CreateTextureView(feedback.board, viewDesc);
            if (!view) {
                return false;
            }

            board = view.Value();
            accesses.TextureView(board, graphics::ResourceAccess::UavGraphics);
        }

        const graphics::PipelineHandle pipeline = pipeline_;
        const shader::ShaderTypeDesc& pixel = PixelShader();
        const uint32 slots[] = {::sandbox::shaders::TextureSlot(pixel, "PageTable"),
                                ::sandbox::shaders::TextureSlot(pixel, "Pages"),
                                ::sandbox::shaders::TextureSlot(pixel, "Levels")};
        const uint32 tableSlot = slots[0];
        const uint32 pageSlot = slots[1];
        const uint32 levelSlot = slots[2];
        // 판에 적는 것이 이 pass의 일이므로 화면을 쓰지 않아도 지우지 않는다.
        auto added = graph.AddPass(
            ScreenDrawName, render::GraphPassKind::Raster, render::GraphPassFlags::HasSideEffects,
            accesses,
            [pipeline, binding, board, constants, tableSlot, pageSlot,
             levelSlot](render::GraphPassContext& pass) noexcept {
                graphics::CommandContext& commands = pass.Commands();
                graphics::SamplerDesc sampler;
                sampler.filter = graphics::Filter::Bilinear;
                sampler.addressU = graphics::AddressMode::Clamp;
                sampler.addressV = graphics::AddressMode::Clamp;
                constexpr graphics::ShaderStage Pixel = graphics::ShaderStage::Pixel;
                commands.SetPipeline(pipeline);
                commands.SetTexture(Pixel, tableSlot, pass.Texture(binding.pageTable));
                commands.SetTexture(Pixel, pageSlot, pass.Texture(binding.layers[0]));
                commands.SetTexture(Pixel, levelSlot, pass.Texture(binding.layers[1]));
                const bool sampled = commands.SetSampler(Pixel, pageSlot, &sampler).IsOk() &&
                                     commands.SetSampler(Pixel, levelSlot, &sampler).IsOk();
                if (!board.IsNull()) {
                    commands.SetWritableTexture(0, pass.View(board));
                }

                if (sampled && commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                    render::DrawFullscreenTriangle(commands);
                }
            });
        shown_ = added.IsOk();
        return shown_;
    }

    bool ReadImage(render::RenderHandle handle, Array<uint8>& out) noexcept {
        auto texture = handles_.Texture(handle);
        return texture && out.TryResize(usize{ScreenWidth} * ScreenHeight * 4) &&
               device_.ReadTexture(texture.Value(), 0, 0, out.View()).IsOk();
    }

    void ReleaseHandles() noexcept {
        for (const render::RenderHandle handle : retired_) {
            auto begun = handles_.BeginRetire(handle);
            if (begun) {
                render::ReleaseRetiredResource(device_, handle, begun.Value());
            }
        }

        Check(device_.WaitIdle().IsOk(), "the device releases the old textures");
        for (const render::RenderHandle handle : retired_) {
            Check(handles_.Remove(handle).IsOk(), "the old handles are removed");
        }

        retired_.Clear();
    }

    // 픽셀이 읽는 UV다. 되풀이하지 않으면 가장자리에서 반 texel 안으로
    // 자른다(ClampVirtualTextureUv와 같다).
    void PixelUv(uint32 x, uint32 y, double& u, double& v) const noexcept {
        const double halfU = 0.5 / (double{TileSize} * shape_.columns);
        const double halfV = 0.5 / (double{TileSize} * shape_.rows);
        u = camera_.originX + (x + 0.5) * camera_.stepX;
        v = camera_.originY + (y + 0.5) * camera_.stepY;
        if (camera_.wraps) {
            u -= platform::PlatformMath::Floor(u);
            v -= platform::PlatformMath::Floor(v);
        } else {
            u = math::Clamp(u, halfU, 1.0 - halfU);
            v = math::Clamp(v, halfV, 1.0 - halfV);
        }
    }

    VirtualTexturePage PageAt(double u, double v, uint32 level) const noexcept {
        return VirtualTexturePage{level, static_cast<uint32>(u * shape_.PagesWide(level)),
                                  static_cast<uint32>(v * shape_.PagesHigh(level))};
    }

    // 자리 잡을 때까지 그리고 마지막 화면을 읽는다.
    void Settle() noexcept {
        if (!hasFeedback_) {
            PreloadCamera();
        }

        textures_.RestartCleanFeedback(TestScene, frame_ + 1);
        const uint32 failuresBefore = failures_;
        for (uint32 index = 0; index < MaxSettleFrames && failures_ == failuresBefore; ++index) {
            Frame(false);
            if (textures_.System().IsSettled(TestScene, FeedbackRound)) {
                Frame(true);
                return;
            }
        }

        Check(false, "the virtual texture settles");
        const render::VirtualTextureStatistics& statistics = textures_.System().Statistics();
        const render::VirtualTexturePoolStatistics pool = textures_.PoolStatistics(0);
        printf("    requested %u, missing %u, rejected %u, dirty %u, pool %u of %d tiles, clean "
               "boards %u\n",
               statistics.requested, statistics.missing, statistics.rejected, statistics.dirty,
               pool.used, pool.tiles.x * pool.tiles.y,
               textures_.System().CleanFeedbackCount(TestScene));
    }

    // 피드백이 없는 장치에서 화면이 원하는 페이지를 미리 부른다.
    void PreloadCamera() noexcept {
        double minU = 0.0;
        double minV = 0.0;
        double maxU = 0.0;
        double maxV = 0.0;
        PixelUv(0, 0, minU, minV);
        PixelUv(ScreenWidth - 1, ScreenHeight - 1, maxU, maxV);
        // 되풀이하는 화면이 끝을 지나면 축마다 두 조각이다.
        const uint32 piecesX = minU > maxU ? 2 : 1;
        const uint32 piecesY = minV > maxV ? 2 : 1;
        for (uint32 piece = 0; piece < piecesX * piecesY; ++piece) {
            const bool isRight = piece % piecesX != 0;
            const bool isBelow = piece / piecesX != 0;
            render::VirtualTextureRegion region;
            region.min = Vec2d(isRight ? 0.0 : minU, isBelow ? 0.0 : minV);
            region.max =
                Vec2d(piecesX == 2 && !isRight ? 1.0 : maxU, piecesY == 2 && !isBelow ? 1.0 : maxV);
            Check(textures_.Preload(texture_, region, WantedLevel()).IsOk(),
                  "the pages of the view are preloaded");
        }
    }

    // 셰이더의 VirtualTextureLevel·VirtualTextureLevelIndex와 같다(두 축의 배율이 같은 화면).
    uint32 WantedLevel() const noexcept {
        const double texels = double{camera_.stepX} * shape_.columns * TileSize;
        uint32 level = 0;
        while (level < shape_.maxLevel && texels >= static_cast<double>(2u << level)) {
            ++level;
        }

        return level;
    }

    // 화면의 모든 픽셀을 level의 무늬를 bilinear로 읽은 값과 견준다.
    void Compare(uint32 level) noexcept {
        if (!shown_ || page_.IsEmpty() || level_.IsEmpty()) {
            Check(false, "there is a screen to compare");
            return;
        }

        uint32 mismatches = 0;
        int32 largest = 0;
        for (uint32 y = 0; y < ScreenHeight; ++y) {
            for (uint32 x = 0; x < ScreenWidth; ++x) {
                double u = 0.0;
                double v = 0.0;
                PixelUv(x, y, u, v);
                const uint32 epoch = producer_.EpochOf(PageAt(u, v, level));
                const PatternColor expected = Sample(u, v, level, epoch);
                const usize offset = (usize{y} * ScreenWidth + x) * 4;
                bool same = level_[offset + 1] == 255;
                for (uint32 channel = 0; channel < 5; ++channel) {
                    const int32 actual = channel < 4 ? page_[offset + channel] : level_[offset];
                    const int32 wanted = static_cast<int32>(expected.channels[channel] + 0.5);
                    const int32 difference = math::Abs(actual - wanted);
                    largest = math::Max(largest, difference);
                    same = same && difference <= ColorTolerance;
                }

                if (!same && mismatches++ == 0) {
                    printf("    pixel (%u, %u) is %u %u %u %u | %u found %u, expected %.1f %.1f "
                           "%.1f %.1f | %.1f\n",
                           x, y, page_[offset], page_[offset + 1], page_[offset + 2],
                           page_[offset + 3], level_[offset], level_[offset + 1],
                           expected.channels[0], expected.channels[1], expected.channels[2],
                           expected.channels[3], expected.channels[4]);
                }
            }
        }

        Check(mismatches == 0, "every pixel shows the page and the level it wants");
        if (mismatches > 0) {
            printf("    %u of %u pixels differ, largest difference %d\n", mismatches,
                   ScreenWidth * ScreenHeight, largest);
        }
    }

    PatternColor Sample(double u, double v, uint32 level, uint32 epoch) const noexcept {
        const double x = u * shape_.PagesWide(level) * TileSize - 0.5;
        const double y = v * shape_.PagesHigh(level) * TileSize - 0.5;
        const double floorX = platform::PlatformMath::Floor(x);
        const double floorY = platform::PlatformMath::Floor(y);
        PatternColor result;
        for (int32 corner = 0; corner < 4; ++corner) {
            const int32 right = corner & 1;
            const int32 down = corner >> 1;
            const double weightX = right != 0 ? x - floorX : 1.0 - (x - floorX);
            const double weightY = down != 0 ? y - floorY : 1.0 - (y - floorY);
            const PatternColor texel =
                PatternTexel(shape_, static_cast<int32>(floorX) + right,
                             static_cast<int32>(floorY) + down, level, epoch);
            for (uint32 channel = 0; channel < 5; ++channel) {
                result.channels[channel] += texel.channels[channel] * weightX * weightY;
            }
        }

        return result;
    }

    // 화면이 원하는 페이지가 모두 있고, level보다 거칠지 않은 다른 페이지를 이 화면이 부르지
    // 않았는지 본다. 앞 화면의 페이지는 오래된 것부터 빠지므로 남아 있어도 된다.
    void ComparePages(uint32 level) noexcept {
        HashSet<uint64> wanted(allocator_);
        bool present = true;
        const render::VirtualTexturePageMap& pages = *textures_.System().Pages(texture_);
        for (uint32 y = 0; y < ScreenHeight; ++y) {
            for (uint32 x = 0; x < ScreenWidth; ++x) {
                double u = 0.0;
                double v = 0.0;
                PixelUv(x, y, u, v);
                const VirtualTexturePage page = PageAt(u, v, level);
                present = present && wanted.Add(page.Key()).IsOk() &&
                          pages.Find(page) != render::VirtualTexturePageMap::NoTile;
            }
        }

        uint32 extra = 0;
        pages.ForEach([&](const VirtualTexturePage& page, uint32) noexcept {
            const bool isNew = page.level == level && !earlier_.Contains(page.Key());
            extra += isNew && !wanted.Contains(page.Key()) ? 1 : 0;
        });
        Check(present, "every page the screen wants is in the pool");
        Check(extra == 0, "no other page of that level was asked for");
    }

    const char* backend_;
    const TestShape& shape_;
    const char* step_ = "setup";
    graphics::Device& device_;
    Allocator& allocator_;
    render::ShaderSet& set_;
    render::RenderHandleTable handles_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    Array<render::RenderHandle> retired_;
    render::VirtualTextureGpu textures_;
    PatternProducer producer_;
    graphics::PipelineHandle pipeline_;
    render::VirtualTextureId texture_;
    TestCamera camera_;
    // 이 화면으로 바꿀 때 풀에 있던 페이지다.
    HashSet<uint64> earlier_;
    // 마지막으로 읽은 화면이다.
    Array<uint8> page_;
    Array<uint8> level_;
    uint64 frame_ = 0;
    uint32 failures_ = 0;
    bool hasFeedback_ = false;
    // 이 프레임에 가상 텍스처를 읽는 화면을 그렸는지다.
    bool shown_ = false;
};

} // namespace

uint32 RunChecks(const char* name, graphics::Device& device, Allocator& allocator) noexcept {
    render::ShaderSet* set = ::sandbox::shaders::ActiveSet();
    if (set == nullptr) {
        printf("  [FAIL] %s virtual texture: the active engine shader set is ready\n", name);
        return 1;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    uint32 failures = 0;
    for (const TestShape* shape : {&PlainShape, &SmallAdaptiveShape, &AdaptiveShape}) {
        VirtualTextureBench bench(name, *shape, device, allocator, *set);
        if (bench.Open()) {
            bench.Run();
        }

        failures += bench.Close();
    }

    if (device.ValidationErrorCount() != validationBefore) {
        ++failures;
        printf("  [FAIL] %s virtual texture: no validation errors\n", name);
    }

    return failures;
}

} // namespace rocks::virtual_texture_self_test

namespace sandbox {

rocks::uint32 RunVirtualTextureChecks(const char* name, rocks::graphics::Device& device,
                                      rocks::Allocator& allocator) noexcept {
    return rocks::virtual_texture_self_test::RunChecks(name, device, allocator);
}

} // namespace sandbox
