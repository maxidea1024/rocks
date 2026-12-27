#include "PolyteShadingSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteTestMesh.h"
#include "PolyteTestRenderer.h"
#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteViewGpu.h>
#include <Renderer/RendererGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteShadingLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace {

namespace layout = polyte_layout;
using shader::ShaderFloat4;

// 장면 깊이와 그 안의 view 사각형이다. 끝의 타일은 일부만 찬다.
constexpr IntVec2 ShadingBufferSize{1400, 800};
constexpr IntVec2 ShadingOrigin{72, 40};
constexpr IntVec2 ShadingViewSize{1277, 715};
constexpr int32 ShadingTile = static_cast<int32>(layout::PolyteShadingTileSize);
constexpr int32 ShadingTilesX = (ShadingViewSize.x + ShadingTile - 1) / ShadingTile;
constexpr int32 ShadingTilesY = (ShadingViewSize.y + ShadingTile - 1) / ShadingTile;
// 두 번째 경우에 앞을 막는 깊이의 거리(cm)다.
constexpr double ShadingWallDistance = 700.0;
// 셰이더의 PolyteHiddenDepthRatio와 같다.
constexpr float ShadingHiddenRatio = 1.00001f;
// 마지막은 가장 큰 번호다.
constexpr uint32 ShadingLargestBin = layout::PolyteShadingBinLimit - 1u;

struct ShadingInstance {
    double ahead = 0.0;
    double side = 0.0;
    uint32 bin = 0;
};

// 앞의 둘은 화면에서 겹치고, 셋째와 넷째는 bin 하나를 나눠 쓴다. 다섯째는 셰이딩하지 않는다.
constexpr ShadingInstance ShadingInstances[] = {
    {500.0, -120.0, 1}, {760.0, 10.0, 2},   {560.0, 260.0, 5},
    {900.0, 520.0, 5},  {820.0, -420.0, 0}, {640.0, -300.0, ShadingLargestBin}};
constexpr usize ShadingInstanceCount = sizeof(ShadingInstances) / sizeof(ShadingInstances[0]);

struct ShadingBinCase {
    uint32 number = 0;
    bool receivesDecals = false;
};

// 7은 아무 섹션도 쓰지 않는다.
constexpr ShadingBinCase ShadingBins[] = {
    {1, true}, {2, false}, {5, true}, {7, true}, {ShadingLargestBin, false}};
constexpr usize ShadingBinCount = sizeof(ShadingBins) / sizeof(ShadingBins[0]);

struct ShadingImage {
    explicit ShadingImage(Allocator& allocator) noexcept
        : visible(allocator), pixels(allocator), materialDepth(allocator), stencil(allocator),
          state(allocator), arguments(allocator), tiles(allocator) {
    }

    Array<uint32> visible;
    Array<uint64> pixels;
    // 장면 버퍼 전체다.
    Array<float> materialDepth;
    Array<uint8> stencil;
    Array<uint32> state;
    Array<uint32> arguments;
    Array<uint32> tiles;
};

class PolyteShadingRun {
public:
    PolyteShadingRun(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
                     render::ShaderSet& shaders) noexcept
        : test_(test), renderer_(test, device, allocator, shaders), views_(allocator),
          scene_(allocator), candidates_(allocator), sections_(allocator), allocator_(allocator) {
    }

    bool Open(render::ShaderSet& shaders, PolyteTestMesh& mesh) noexcept;
    void Run(const char* name, bool wall) noexcept;
    void Close() noexcept;

private:
    struct Exported {
        render::RenderHandle visible;
        render::RenderHandle words;
        render::RenderHandle depth;
        render::RenderHandle materialDepth;
        render::RenderHandle state;
        render::RenderHandle arguments;
        render::RenderHandle tiles;
        uint32 capacity = 0;
    };

    bool AddScene() noexcept;
    bool AddWall(render::RenderGraph& graph, render::GraphTexture depth) noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame, bool wall, Exported& out) noexcept;
    bool Export(render::RenderGraph& graph, const render::PolyteViewOutput& drawn,
                const render::PolyteShadingOutput& tiles, render::GraphTexture depth,
                Exported& out) noexcept;
    bool Read(const Exported& from, ShadingImage& out) noexcept;
    // 장면 버퍼의 픽셀이 셰이딩할 bin이다.
    uint32 ExpectedBin(const ShadingImage& image, int32 x, int32 y, float wall) const noexcept;
    void ComparePixels(const char* name, const ShadingImage& image, float wall) noexcept;
    void CompareTiles(const char* name, const ShadingImage& image) noexcept;

    PolyteTestLog& test_;
    PolyteTestRenderer renderer_;
    render::PolyteViewGpu views_;
    render::ViewConstants constants_{};
    Array<ShaderFloat4> scene_;
    Array<render::PolyteCullCandidate> candidates_;
    Array<uint32> sections_;
    Allocator& allocator_;
};

bool PolyteShadingRun::Open(render::ShaderSet& shaders, PolyteTestMesh& mesh) noexcept {
    return test_.Check(views_.Open(shaders).IsOk(), "the Polyte shaders open") &&
           renderer_.Track(0, mesh) && renderer_.LoadEveryPage() &&
           test_.Check(AddScene(), "the instances are written");
}

bool PolyteShadingRun::AddScene() noexcept {
    const uint32 mesh = renderer_.MeshRow(0);
    for (const ShadingInstance& instance : ShadingInstances) {
        const uint32 row = static_cast<uint32>(candidates_.Size());
        if (!AppendPolyteInstance(scene_, Mat4d::Identity(),
                                  PolytePlace(instance.ahead, instance.side), mesh) ||
            !candidates_.TryPushBack(render::PolyteCullCandidate{row, 0}) ||
            !sections_.TryPushBack(instance.bin << layout::PolyteSectionBinShift |
                                   layout::PolyteSectionPixelAnimation)) {
            return false;
        }

        // 행마다 줄 하나다. 값은 줄의 자리 + 1이다.
        scene_[usize{row} * render::GpuSceneInstanceFloat4Count + render::GpuSceneWorldOffsetFloat4]
            .w = static_cast<float>(row + 1);
    }

    const render::PolyteCullCamera camera = MakePolyteTestView(false).current;
    constants_.translatedWorldToClip = camera.translatedToClip;
    constants_.translatedWorldToClipNoJitter = camera.translatedToClip;
    constants_.prevTranslatedWorldToClip = camera.translatedToClip;
    constants_.prevTranslatedWorldToClipNoJitter = camera.translatedToClip;
    constants_.viewToClip = camera.viewToClip;
    constants_.prevViewToClip = camera.viewToClip;
    constants_.cameraPositionHigh = camera.positionHigh;
    constants_.cameraPositionLow = camera.positionLow;
    constants_.prevCameraPositionHigh = camera.positionHigh;
    constants_.prevCameraPositionLow = camera.positionLow;
    constants_.nearPlane = PolyteTestNear;
    return true;
}

// 장면 깊이를 벽의 깊이로 지운다. 벽 뒤의 픽셀은 보통 메시에 가린 것과 같다.
bool PolyteShadingRun::AddWall(render::RenderGraph& graph, render::GraphTexture depth) noexcept {
    static TraceScopeName passName("Sandbox.PolyteShadingWall");
    render::GraphPassAccesses accesses(graph);
    render::GraphDepthTarget target;
    target.texture = depth;
    target.clearDepth = static_cast<float>(PolyteTestNear / ShadingWallDistance);
    accesses.DepthTarget(target);
    return graph
        .AddPass(passName, render::GraphPassKind::Raster, render::GraphPassFlags::None, accesses,
                 [](render::GraphPassContext&) noexcept {})
        .IsOk();
}

bool PolyteShadingRun::Export(render::RenderGraph& graph, const render::PolyteViewOutput& drawn,
                              const render::PolyteShadingOutput& tiles, render::GraphTexture depth,
                              Exported& out) noexcept {
    const auto handleOf = [](const Result<render::RenderHandle>& exported) noexcept {
        return exported ? exported.Value() : render::RenderHandle{};
    };
    constexpr graphics::ResourceAccess ReadBack = graphics::ResourceAccess::CopySource;
    out.visible = handleOf(graph.ExportBuffer(drawn.culled.visible, ReadBack));
    out.depth = handleOf(graph.ExportTexture(depth, ReadBack));
    out.materialDepth = handleOf(graph.ExportTexture(tiles.materialDepth, ReadBack));
    out.state = handleOf(graph.ExportBuffer(tiles.state, ReadBack));
    out.arguments = handleOf(graph.ExportBuffer(tiles.arguments, ReadBack));
    out.tiles = handleOf(graph.ExportBuffer(tiles.tiles, ReadBack));
    out.capacity = drawn.culled.capacity.visible;
    return test_.Check(!out.visible.IsNull() && !out.depth.IsNull() &&
                           !out.materialDepth.IsNull() && !out.state.IsNull() &&
                           !out.arguments.IsNull() && !out.tiles.IsNull(),
                       "the results are exported");
}

bool PolyteShadingRun::AddPasses(const render::SceneGpuFrame& frame, bool wall,
                                 Exported& out) noexcept {
    render::RenderGraph& graph = frame.graph;
    auto scene = render::UploadFloat4Buffer(graph, scene_.View(), "PolyteTestScene");
    auto noValues = UploadNoInstanceValues(graph);
    auto sections = render::UploadUintBuffer(graph, sections_.View(), "PolyteTestSections");
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(ShadingBufferSize.x);
    desc.height = static_cast<uint32>(ShadingBufferSize.y);
    desc.format = render::RendererSceneDepthFormats[0];
    desc.usage = graphics::TextureUsage::DepthStencil;
    auto depth = graph.CreateTexture(desc, "PolyteTestDepth");
    if (!test_.Check(scene && noValues && sections && depth, "the test inputs are made")) {
        return false;
    }

    const Vec3 forward(PolyteTestForward);
    render::PolyteViewInputs inputs;
    inputs.meshes = renderer_.Binding();
    inputs.view = &constants_;
    inputs.forward = shader::ShaderFloat3{forward.x, forward.y, forward.z};
    inputs.renderSize = ShadingViewSize;
    inputs.candidates = candidates_.View();
    inputs.scene = scene.Value();
    inputs.instanceGroups = noValues.Value();
    inputs.instanceCustomData = noValues.Value();
    inputs.sections = sections.Value();
    inputs.depth = render::PolyteExportDepth{depth.Value(), desc.format, ShadingOrigin};
    views_.BeginFrame(frame, renderer_.Polyte().Settings());
    auto drawn = views_.AddMain(frame, renderer_.Polyte().Settings(), inputs);
    if (!test_.Check(drawn.IsOk() && !drawn.Value().IsEmpty(), "the spheres are drawn") ||
        (wall && !test_.Check(AddWall(graph, depth.Value()), "the wall is drawn"))) {
        return false;
    }

    render::PolyteShadingBin bins[ShadingBinCount];
    for (usize index = 0; index < ShadingBinCount; ++index) {
        bins[index].number = ShadingBins[index].number;
        bins[index].key.state.receivesDecals = ShadingBins[index].receivesDecals;
    }

    auto tiles =
        views_.AddShadingTiles(frame, inputs, drawn.Value(),
                               Span<const render::PolyteShadingBin>(bins), ShadingBufferSize);
    return test_.Check(tiles.IsOk() && !tiles.Value().IsEmpty(), "the tiles are recorded") &&
           renderer_.AddVisibilityRead(graph, drawn.Value().visibility, out.words) &&
           Export(graph, drawn.Value(), tiles.Value(), depth.Value(), out);
}

bool PolyteShadingRun::Read(const Exported& from, ShadingImage& out) noexcept {
    const usize count =
        static_cast<usize>(ShadingBufferSize.x) * static_cast<usize>(ShadingBufferSize.y);
    const usize tileWords =
        static_cast<usize>(ShadingTilesX) * static_cast<usize>(ShadingTilesY) * ShadingBinCount;
    return test_.Check(
        out.visible.TryResize(usize{from.capacity} * layout::PolyteItemWords) &&
            renderer_.ReadWords(from.visible, 0, out.visible.View()) &&
            renderer_.ReadVisibility(from.words, ShadingViewSize, out.pixels) &&
            out.materialDepth.TryResize(count) && out.stencil.TryResize(count) &&
            renderer_.ReadTexture(from.materialDepth,
                                  Span<uint8>(reinterpret_cast<uint8*>(out.materialDepth.Data()),
                                              count * sizeof(float))) &&
            renderer_.ReadTexture(from.depth, out.stencil.View(), 1) &&
            out.state.TryResize(usize{layout::PolyteShadingBinLimit} *
                                layout::PolyteBinStateWords) &&
            renderer_.ReadWords(from.state, 0, out.state.View()) &&
            out.arguments.TryResize(usize{layout::PolyteShadingBinLimit} *
                                    layout::PolyteBinArgumentWords) &&
            renderer_.ReadWords(from.arguments, 0, out.arguments.View()) &&
            out.tiles.TryResize(tileWords) && renderer_.ReadWords(from.tiles, 0, out.tiles.View()),
        "the images read back");
}

uint32 PolyteShadingRun::ExpectedBin(const ShadingImage& image, int32 x, int32 y,
                                     float wall) const noexcept {
    const IntVec2 inside(x - ShadingOrigin.x, y - ShadingOrigin.y);
    if (inside.x < 0 || inside.y < 0 || inside.x >= ShadingViewSize.x ||
        inside.y >= ShadingViewSize.y) {
        return 0;
    }

    const uint64 value =
        image.pixels[static_cast<usize>(inside.y) * static_cast<usize>(ShadingViewSize.x) +
                     static_cast<usize>(inside.x)];
    const uint32 code = static_cast<uint32>(value);
    const float depth = platform::BitCast<float>(static_cast<uint32>(value >> 32));
    if (code == 0 || wall > depth * ShadingHiddenRatio) {
        return 0;
    }

    const uint32 cluster = (code >> layout::PolyteVisibilityTriangleBits) - 1;
    const uint32 row =
        image.visible[usize{cluster} * layout::PolyteItemWords] & layout::PolyteRowMask;
    return row < ShadingInstanceCount ? ShadingInstances[row].bin : 0u;
}

void PolyteShadingRun::ComparePixels(const char* name, const ShadingImage& image,
                                     float wall) noexcept {
    const auto receivesDecals = [](uint32 bin) noexcept {
        for (const ShadingBinCase& entry : ShadingBins) {
            if (entry.number == bin) {
                return entry.receivesDecals;
            }
        }

        return false;
    };
    uint32 shaded = 0;
    uint32 marked = 0;
    uint32 wrongBin = 0;
    uint32 wrongStencil = 0;
    for (int32 y = 0; y < ShadingBufferSize.y; ++y) {
        for (int32 x = 0; x < ShadingBufferSize.x; ++x) {
            const usize place = static_cast<usize>(y) * static_cast<usize>(ShadingBufferSize.x) +
                                static_cast<usize>(x);
            const uint32 bin = ExpectedBin(image, x, y, wall);
            const float expected =
                static_cast<float>(bin) / static_cast<float>(layout::PolyteShadingBinLimit);
            const uint8 stencil = receivesDecals(bin) ? render::RendererStencilReceiveDecal : 0u;
            shaded += bin != 0 ? 1u : 0u;
            marked += stencil != 0 ? 1u : 0u;
            wrongBin += image.materialDepth[place] != expected ? 1u : 0u;
            wrongStencil += image.stencil[place] != stencil ? 1u : 0u;
        }
    }

    printf("    %s Polyte shading %s: %u pixels shaded, %u receive decals, wrong bin %u, wrong "
           "stencil %u\n",
           test_.backend, name, shaded, marked, wrongBin, wrongStencil);
    (void)test_.Check(shaded > 0 && marked > 0 && marked < shaded,
                      "some shaded pixels receive decals and some do not");
    (void)test_.Check(wrongBin == 0, "the material depth is the bin of the visible section");
    (void)test_.Check(wrongStencil == 0, "the stencil marks the bins that receive decals");
}

void PolyteShadingRun::CompareTiles(const char* name, const ShadingImage& image) noexcept {
    const usize tileCount = static_cast<usize>(ShadingTilesX) * static_cast<usize>(ShadingTilesY);
    // 목록의 자리마다 쓴 bin이 하나뿐인지 본다.
    Array<uint8> taken(allocator_);
    Array<uint8> wanted(allocator_);
    if (!test_.Check(taken.TryResize(image.tiles.Size()) && wanted.TryResize(tileCount),
                     "the tile table is made")) {
        return;
    }

    uint32 total = 0;
    uint32 wrongTiles = 0;
    uint32 wrongArguments = 0;
    for (const ShadingBinCase& entry : ShadingBins) {
        const float depth =
            static_cast<float>(entry.number) / static_cast<float>(layout::PolyteShadingBinLimit);
        for (uint8& tile : wanted) {
            tile = 0;
        }

        uint32 expected = 0;
        for (int32 y = 0; y < ShadingViewSize.y; ++y) {
            for (int32 x = 0; x < ShadingViewSize.x; ++x) {
                const usize place = static_cast<usize>(y + ShadingOrigin.y) *
                                        static_cast<usize>(ShadingBufferSize.x) +
                                    static_cast<usize>(x + ShadingOrigin.x);
                uint8& tile =
                    wanted[static_cast<usize>(y / ShadingTile) * static_cast<usize>(ShadingTilesX) +
                           static_cast<usize>(x / ShadingTile)];
                if (image.materialDepth[place] == depth && tile == 0) {
                    tile = 1;
                    ++expected;
                }
            }
        }

        const uint32* const state = &image.state[usize{entry.number} * layout::PolyteBinStateWords];
        const uint32* const arguments =
            &image.arguments[usize{entry.number} * layout::PolyteBinArgumentWords];
        const uint32 start = state[layout::PolyteBinStateStart];
        wrongArguments += arguments[0] != layout::PolyteShadingTileVertices ||
                                  arguments[1] != expected || arguments[2] != 0 ||
                                  arguments[3] != 0 ||
                                  state[layout::PolyteBinStateCount] != expected ||
                                  state[layout::PolyteBinStateWritten] != expected
                              ? 1u
                              : 0u;
        total += expected;
        for (uint32 index = 0; index < expected; ++index) {
            const usize place = usize{start} + index;
            if (place >= image.tiles.Size() || taken[place] != 0) {
                ++wrongTiles;
                continue;
            }

            taken[place] = 1;
            const uint32 word = image.tiles[place];
            const uint32 x = word & ((1u << layout::PolyteShadingTileShift) - 1u);
            const uint32 y = word >> layout::PolyteShadingTileShift;
            if (x >= static_cast<uint32>(ShadingTilesX) ||
                y >= static_cast<uint32>(ShadingTilesY) ||
                wanted[usize{y} * static_cast<usize>(ShadingTilesX) + x] != 1) {
                ++wrongTiles;
                continue;
            }

            // 같은 타일이 두 번 있으면 다음에 틀린다.
            wanted[usize{y} * static_cast<usize>(ShadingTilesX) + x] = 2;
        }
    }

    printf("    %s Polyte shading %s: %u tiles for %zu bins, wrong tiles %u, wrong arguments %u\n",
           test_.backend, name, total, ShadingBinCount, wrongTiles, wrongArguments);
    (void)test_.Check(total > tileCount / 50, "the spheres cover many tiles");
    (void)test_.Check(wrongArguments == 0, "every bin draws the tiles that contain it");
    (void)test_.Check(wrongTiles == 0, "every tile is listed once in its bin");
    (void)test_.Check(image.state[layout::PolyteBinStateStart] == total,
                      "the list holds only the tiles of the bins");
}

void PolyteShadingRun::Run(const char* name, bool wall) noexcept {
    Exported exported;
    bool ok = renderer_.RunFrame([&](const render::SceneGpuFrame& frame) noexcept {
        return AddPasses(frame, wall, exported);
    });
    ShadingImage image(allocator_);
    ok = ok && Read(exported, image);
    const render::RenderHandle handles[] = {
        exported.visible, exported.words,     exported.depth, exported.materialDepth,
        exported.state,   exported.arguments, exported.tiles};
    for (const render::RenderHandle handle : handles) {
        renderer_.Retire(handle);
    }

    if (renderer_.EndFrame() && ok) {
        ComparePixels(name, image,
                      wall ? static_cast<float>(PolyteTestNear / ShadingWallDistance) : 0.0f);
        CompareTiles(name, image);
    }
}

void PolyteShadingRun::Close() noexcept {
    views_.Release(renderer_.Device(), renderer_.Retired());
    renderer_.Close();
}

} // namespace

uint32 RunPolyteShadingChecks(const char* name, graphics::Device& device,
                              Allocator& allocator) noexcept {
    PolyteTestLog test;
    test.backend = name;
    test.area = "Polyte shading";
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s Polyte shading: the device has no 64 bit image atomics for "
               "Polyte\n",
               name);
        return 0;
    }

    render::ShaderSet* set = shaders::ActiveSet();
    if (!test.Check(set != nullptr, "the active engine shader set is ready")) {
        return test.failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    PolyteTestMesh mesh(allocator);
    if (!test.Check(mesh.Build(64, 128), "the test mesh is built")) {
        return test.failures;
    }

    {
        PolyteShadingRun run(test, device, allocator, *set);
        if (run.Open(*set, mesh)) {
            run.Run("open view", false);
            run.Run("behind a wall", true);
        }

        run.Close();
    }

    (void)test.Check(mesh.IsReleased(), "the renderer released the source");
    (void)test.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return test.failures;
}
#else
uint32 RunPolyteShadingChecks(const char* name, graphics::Device&, Allocator&) noexcept {
    printf("  [NOT RUN] %s Polyte shading: this build has no Polyte builder\n", name);
    return 0;
}
#endif

} // namespace sandbox
