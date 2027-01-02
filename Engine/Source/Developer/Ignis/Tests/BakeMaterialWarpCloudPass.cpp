#include "BakeMaterialWarpCloudPass.h"
#include "../Private/Material/BakeCloudSupply.h"
#include "../Private/Material/BakeContextTable.h"
#include "../Private/Material/BakeMaterialEvaluator.h"
#include "BakeMaterialTestInputs.h"

#include <MaterialCompiler/MaterialIrModule.h>
#include <Renderer/RenderView.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <stdio.h>

namespace rocks::bake_material_warp {

namespace warp_cloud_pass_file {

// pass가 include하는 생성 파라미터 원문이다(GpuSceneRead.rsh).
constexpr shader::ShaderParameterLayout CloudPassLayouts[] = {
    shader::ShaderParameterLayoutOf<render::ViewConstants>(),
    shader::ShaderParameterLayoutOf<render::MeshPassParameters>(),
    shader::ShaderParameterLayoutOf<render::MeshDrawConstants>()};

// 구름 경우의 View 상수다: 관측 위치의 90° 정사각 view(cube 면)다.
Result<void> MakeView(Array<uint8>& out) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.cameraLocation = WarpCloudCamera;
    desc.horizontalFov = math::HalfPi<double>;
    desc.renderSize = IntVec2(WarpSide, WarpSide);
    desc.bufferSize = desc.renderSize;
    desc.outputSize = desc.renderSize;
    auto view = render::MakeRenderView(desc);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    render::ViewConstants constants;
    render::FillViewConstants(view.Value(), view.Value(), 0, constants);
    out.Clear();
    return out.TryAppend(
        Span<const uint8>(reinterpret_cast<const uint8*>(&constants), sizeof(constants)));
}

bool Evaluate(Allocator& allocator, const WarpPassCase& item,
              float (&out)[WarpPixelCount][WarpPreviewComponents]) noexcept {
    const auto fail = [&item](const char* what, ErrorCode error) noexcept {
        fprintf(stderr, "%.*s: cloud CPU %s failed (%s)\n", static_cast<int>(item.name.ByteCount()),
                item.name.Data(), what, ErrorCodeName(error));
        return false;
    };
    bake_material::BakeContextTable table(allocator);
    if (auto built = table.Build(bake_material::BakeMaterialUse::Cloud); !built) {
        return fail("table", built.Error());
    }

    bake_material::BakeMaterialEvaluator evaluator(allocator);
    bake_material::BakeMaterialEvaluatorOptions options;
    options.pixelTexCoordSource = bake_material::BakeMaterialTexCoordSource::Supply;
    const material::IrValueId roots[] = {item.preview};
    if (auto prepared = evaluator.Prepare(item.module, roots, table, options); !prepared) {
        return fail("Prepare", prepared.Error());
    }

    render::VolumetricCloudMediumPoint points[WarpPixelCount];
    Vec4 densities[WarpPixelCount];
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        const float* values = item.inputs.pixels[pixel];
        const float* place = values + WarpCloudPlaceFloat;
        const float* altitude = values + WarpCloudAltitudeFloat;
        const float* density = values + WarpCloudDensityFloat;
        render::VolumetricCloudMediumPoint& point = points[pixel];
        point.worldCm = WarpCloudCamera + Vec3d(place[0], place[1], place[2]);
        point.shadowDistanceCm = values[WarpCloudShadowFloat];
        point.altitudeCm = altitude[0];
        point.altitudeInLayerCm = altitude[1];
        point.normAltitude = altitude[2];
        point.skippingRadiusCm = values[WarpCloudSkippingFloat];
        densities[pixel] = Vec4(density[0], density[1], density[2], density[3]);
    }

    bake_material::BakeMaterialValues values(allocator);
    if (auto filled = values.constants.TryAppend(item.constants); !filled) {
        return fail("constants", filled.Error());
    }

    const bake_material::BakeSupplyView view;
    bake_material::BakeCloudSupply supply(table, values, view, WarpCloudCamera);
    supply.SetPoints(points, densities);
    bake_material::BakeMaterialBatch batch;
    batch.kind = bake_material::BakeMaterialBatchKind::Vertex;
    batch.laneCount = WarpPixelCount;
    if (auto done = evaluator.Evaluate(batch, supply); !done) {
        return fail("Evaluate", done.Error());
    }

    const bake_material::BakeMaterialSlot slot = evaluator.Slot(item.preview);
    if (slot.words == nullptr || slot.width != WarpPreviewComponents) {
        return fail("Preview", ErrorCode::NotFound);
    }

    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        for (uint32 component = 0; component < WarpPreviewComponents; ++component) {
            out[pixel][component] = bake_material_test::FloatOf(slot.Lane(pixel)[component]);
        }
    }

    return true;
}

} // namespace warp_cloud_pass_file

const WarpPass WarpCloudPass{.folder = "Engine/Source/Developer/Ignis/Tests/Shaders",
                             .root = "/Plugin/IgnisTests",
                             .entry = "/Plugin/IgnisTests/IgnisCloudEvalPass.rsf",
                             .layouts = warp_cloud_pass_file::CloudPassLayouts,
                             .evaluate = warp_cloud_pass_file::Evaluate,
                             .makeView = warp_cloud_pass_file::MakeView};

} // namespace rocks::bake_material_warp
