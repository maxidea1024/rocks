#include "../../RenderGraph/Tests/GraphTestSupport.h"
#include "../Private/RendererMaterialDraw.h"

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/TextureDimension.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <RenderGraph/RenderGraph.h>
#include <TestSupport/Test.h>

// 머티리얼 텍스처 자리에 묶을 텍스처의 검사 시험이다(Docs/Design/Renderer 21.13.1절). 거절한
// 텍스처를 기본 텍스처로 바꾸는 것은 RendererGpu이고 Sandbox self-test가 그 handle을 본다.
using namespace rocks;
namespace material_texture_import_tests_file {

namespace {

using graphics::TextureDimension;
using material::MaterialTextureKind;
using render::testing::GraphBench;

constexpr usize MaxTestSlices = 6;
constexpr usize Rgba8Bytes = 4;

graphics::TextureDesc SmallTexture(TextureDimension dimension) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = dimension;
    desc.width = 1;
    desc.height = 1;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    return desc;
}

// desc의 장치 텍스처를 만들어 렌더 handle에 잇는다(초기 픽셀은 sampled 텍스처만 받는다).
render::RenderHandle Bound(GraphBench& bench, const graphics::TextureDesc& desc) noexcept {
    const uint8 pixels[MaxTestSlices * Rgba8Bytes] = {};
    const usize bytes = desc.usage == graphics::TextureUsage::Sampled
                            ? graphics::TextureSliceCount(desc) * Rgba8Bytes
                            : 0;
    auto created = bench.device.CreateTexture(desc, Span<const uint8>(pixels, bytes));
    auto reserved = bench.handles.Reserve(render::RenderResourceKind::Texture);
    if (!created || !reserved || !bench.handles.BindTexture(reserved.Value(), created.Value())) {
        return render::RenderHandle{};
    }

    return reserved.Value();
}

} // namespace

// 차원이 같은 텍스처만 받고, 같은 텍스처를 여러 자리가 물어도 import는 한 번이다.
TEST(MaterialTextureImport_DimensionMustMatchTheShaderKind) {
    GraphBench bench;
    render::RenderGraph graph(bench.Next());
    Array<render::ImportedTexture> imported(bench.allocator);
    const render::RenderHandle flat = Bound(bench, SmallTexture(TextureDimension::Texture2D));
    const render::RenderHandle cube = Bound(bench, SmallTexture(TextureDimension::TextureCube));
    REQUIRE(!flat.IsNull() && !cube.IsNull());
    const auto import = [&](render::RenderHandle handle, MaterialTextureKind kind) noexcept {
        return render::ImportTextureForMaterial(bench.device, bench.handles, graph, imported,
                                                handle, kind);
    };

    auto flatAs2D = import(flat, MaterialTextureKind::Texture2D);
    auto flatAsCube = import(flat, MaterialTextureKind::TextureCube);
    auto cubeAsCube = import(cube, MaterialTextureKind::TextureCube);
    auto cubeAs2D = import(cube, MaterialTextureKind::Texture2D);
    REQUIRE(flatAs2D && flatAsCube && cubeAsCube && cubeAs2D);
    CHECK(flatAs2D.Value().rejected == nullptr && cubeAsCube.Value().rejected == nullptr);
    REQUIRE(flatAsCube.Value().rejected != nullptr && cubeAs2D.Value().rejected != nullptr);
    CHECK(StringView(flatAsCube.Value().rejected)
              .Contains("dimension", StringComparison::CaseSensitive));
    CHECK(imported.Size() == 2);
    // 거절은 그 자리의 일이다. 같은 텍스처가 맞는 자리에서는 그대로 쓰인다.
    auto again = import(flat, MaterialTextureKind::Texture2D);
    REQUIRE(again);
    CHECK(again.Value().rejected == nullptr && again.Value().texture == flatAs2D.Value().texture &&
          imported.Size() == 2);
}

// 차원이 맞아도 표본이 여럿이거나, 정수 형식이거나, 비교 샘플러를 가진 텍스처는 묶지 않는다.
TEST(MaterialTextureImport_RejectsTexturesTheSamplerCannotRead) {
    GraphBench bench;
    render::RenderGraph graph(bench.Next());
    Array<render::ImportedTexture> imported(bench.allocator);
    graphics::TextureDesc multisampled = SmallTexture(TextureDimension::Texture2D);
    multisampled.usage = graphics::TextureUsage::RenderTarget;
    multisampled.sampleCount = 4;
    graphics::TextureDesc integer = SmallTexture(TextureDimension::Texture2D);
    integer.format = graphics::PixelFormat::R32Uint;
    graphics::TextureDesc compared = SmallTexture(TextureDimension::Texture2D);
    compared.format = graphics::PixelFormat::D32Float;
    compared.usage = graphics::TextureUsage::DepthStencil;
    compared.sampler.comparison = true;

    const graphics::TextureDesc descs[] = {multisampled, integer, compared};
    const char* reasons[] = {"multisampled", "float", "comparison"};
    static_assert(sizeof(descs) / sizeof(descs[0]) == sizeof(reasons) / sizeof(reasons[0]));
    for (usize index = 0; index < sizeof(descs) / sizeof(descs[0]); ++index) {
        const render::RenderHandle handle = Bound(bench, descs[index]);
        REQUIRE(!handle.IsNull());
        auto found = render::ImportTextureForMaterial(bench.device, bench.handles, graph, imported,
                                                      handle, MaterialTextureKind::Texture2D);
        REQUIRE(found);
        REQUIRE(found.Value().rejected != nullptr);
        CHECK(StringView(found.Value().rejected)
                  .Contains(reasons[index], StringComparison::CaseSensitive));
    }
}

// 준비되지 않은 handle은 거절이 아니라 오류다(기본 텍스처로 바꾸지 않는다).
TEST(MaterialTextureImport_PendingHandleIsAnError) {
    GraphBench bench;
    render::RenderGraph graph(bench.Next());
    Array<render::ImportedTexture> imported(bench.allocator);
    auto reserved = bench.handles.Reserve(render::RenderResourceKind::Texture);
    REQUIRE(reserved);
    auto found = render::ImportTextureForMaterial(bench.device, bench.handles, graph, imported,
                                                  reserved.Value(), MaterialTextureKind::Texture2D);
    CHECK(!found && found.Error() == ErrorCode::NotFound);
    CHECK(imported.IsEmpty());
}

} // namespace material_texture_import_tests_file
