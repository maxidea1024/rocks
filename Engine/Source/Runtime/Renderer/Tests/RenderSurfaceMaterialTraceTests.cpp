#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <MaterialSchema/MaterialCustomOutputKind.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/RenderSurfaceMaterialTrace.h>
#include <RenderData/RenderTargetDraw.h>
#include <RenderData/RenderTerrainGrassMap.h>
#include <TestSupport/Test.h>

// 표면 물리 재질 trace의 tag와 결과 픽셀의 형식 시험이다(Docs/Design/MaterialSystem 21.6절).
namespace rocks::test {

namespace render_surface_material_trace_tests_file {

constexpr uint8 HitAlpha = 255;

Result<render::SurfaceMaterialTraceAnswer> Decode(uint8 r, uint8 g, uint8 b, uint8 a) noexcept {
    const uint8 pixel[] = {r, g, b, a};
    return render::DecodeSurfaceMaterialTrace(pixel);
}

} // namespace render_surface_material_trace_tests_file

using namespace render_surface_material_trace_tests_file;

TEST(Renderer_SurfaceMaterialTraceTagRoundTrip) {
    for (const uint32 request : {0u, 1u, 0x8765'4321u, 0xFFFF'FFFFu}) {
        for (const ErrorCode error : {ErrorCode::None, ErrorCode::NotReady, ErrorCode::NotFound,
                                      ErrorCode::Unsupported, ErrorCode::DependencyFailed}) {
            const uint64 value = render::EncodeSurfaceMaterialTraceTag({request, error});
            render::SurfaceMaterialTraceTag tag;
            REQUIRE(render::DecodeSurfaceMaterialTraceTag(value, tag));
            CHECK(tag.request == request && tag.error == error);
            // 같은 통지 줄의 다른 결과와 섞이지 않는다.
            render::TerrainGrassMapTag grass;
            CHECK(!render::DecodeTerrainGrassMapTag(value, grass));
            render::RenderTargetDrawTag draw;
            CHECK(!render::DecodeRenderTargetDrawTag(value, draw));
            CHECK(value != render::EditorPickReadbackTag);
        }
    }

    render::SurfaceMaterialTraceTag tag{7, ErrorCode::NotFound};
    CHECK(!render::DecodeSurfaceMaterialTraceTag(0, tag));
    CHECK(!render::DecodeSurfaceMaterialTraceTag(render::EditorPickReadbackTag, tag));
    CHECK(!render::DecodeSurfaceMaterialTraceTag(
        render::EncodeTerrainGrassMapTag({5, ErrorCode::None}), tag));
    CHECK(!render::DecodeSurfaceMaterialTraceTag(
        render::EncodeRenderTargetDrawTag({5, ErrorCode::None}), tag));
    CHECK(tag.request == 7 && tag.error == ErrorCode::NotFound);
}

TEST(Renderer_SurfaceMaterialTracePixel) {
    // 맞지 않았다.
    auto miss = Decode(0, 0, 0, 0);
    REQUIRE(miss.IsOk());
    CHECK(!miss.Value().hit && miss.Value().draw == 0 && miss.Value().output == 0);

    // 맞았지만 모든 출력이 0 이하다.
    auto none = Decode(0, 0, 0, HitAlpha);
    REQUIRE(none.IsOk());
    CHECK(none.Value().hit && none.Value().draw == 0 && none.Value().output == 0);

    // 그리기 번호의 끝과 마지막 출력이다.
    constexpr uint8 LastOutput = static_cast<uint8>(material::MaxPhysicalMaterialOutputs);
    auto last = Decode(0xFF, 0xFF, LastOutput, HitAlpha);
    REQUIRE(last.IsOk());
    CHECK(last.Value().hit && last.Value().output == LastOutput);
    CHECK(last.Value().draw == render::SurfaceMaterialTraceMaxDraws - 1);

    auto ordered = Decode(0x34, 0x12, 3, HitAlpha);
    REQUIRE(ordered.IsOk());
    CHECK(ordered.Value().draw == 0x1234 && ordered.Value().output == 3);

    // 깨진 픽셀이다.
    CHECK(Decode(0, 0, LastOutput + 1, HitAlpha).Error() == ErrorCode::CorruptData);
    CHECK(Decode(0, 0, 1, 128).Error() == ErrorCode::CorruptData);
    CHECK(Decode(1, 0, 0, 0).Error() == ErrorCode::CorruptData);
    CHECK(render::DecodeSurfaceMaterialTrace(Span<const uint8>()).Error() ==
          ErrorCode::CorruptData);
    const uint8 longer[] = {0, 0, 0, HitAlpha, 0, 0, 0, HitAlpha};
    CHECK(render::DecodeSurfaceMaterialTrace(longer).Error() == ErrorCode::CorruptData);
}

} // namespace rocks::test
