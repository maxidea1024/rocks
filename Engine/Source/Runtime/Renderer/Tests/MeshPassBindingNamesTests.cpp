#include "../Private/RendererMaterialDraw.h"

#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 메시 pass의 버퍼 이름 표 시험이다(Docs/Design/RenderBase 9.13절 5항). 표에 없는 버퍼를 셰이더가
// 읽으면 자원 지도가 거부하고, 그 머티리얼은 모든 보기 모드에서 그려지지 않는다.
using namespace rocks;

namespace mesh_pass_binding_names_tests_file {

namespace {

// 자기 이름 표를 가진 CS만 읽는 버퍼다. 그 표가 skin·morph 자리(RendererVolumetricCloud·
// RendererHeterogeneousVolume)나 Forward+ 광원·간접광 볼륨 자리(광선 추적, 경로 추적의 구름 —
// RendererGpuPathTracingClouds)를 이 이름으로 바꾼다.
constexpr StringView ComputeOnlyBuffers[] = {"cloudLocalFogVolumeData",
                                             "cloudLocalFogVolumeTiles",
                                             "heterogeneousVolumeLights",
                                             "rayDeformVertices",
                                             "rayDeformRecords",
                                             "rayDeformIndices",
                                             "rayHits",
                                             "rayHitLists",
                                             "pathTracingVolumes",
                                             "pathTracingGridTop",
                                             "pathTracingGridIndirection",
                                             "pathTracingGridDensest",
                                             "pathTracingGridExtinction",
                                             "pathTracingGridScattering",
                                             "pathTracingGridEmission",
                                             "pathTracingCloudMap"};

bool IsNamed(const graphics::PipelineBindingNames& names, StringView name) noexcept {
    for (const StringView& slot : names.bufferViews) {
        if (slot == name) {
            return true;
        }
    }

    for (const StringView& other : ComputeOnlyBuffers) {
        if (other == name) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(MeshPassBindingNames_CoverEveryBufferOfTheParameters) {
    const graphics::PipelineBindingNames names = render::MeshPassBindingNames();
    const shader::ShaderParameterLayout& layout =
        shader::ShaderParameterLayoutOf<render::MeshPassParameters>();
    uint32 buffers = 0;
    for (const shader::ShaderParameterResource& resource : layout.resources) {
        if (resource.kind != shader::ShaderParameterResourceKind::DeviceBuffer &&
            resource.kind != shader::ShaderParameterResourceKind::GraphBufferSrv) {
            continue;
        }

        ++buffers;
        const bool isNamed = IsNamed(names, resource.name);
        CHECK(isNamed);
        if (!isNamed) {
            fprintf(stderr, "  no slot: %.*s\n", static_cast<int>(resource.name.ByteCount()),
                    resource.name.Data());
        }
    }

    CHECK(buffers > 0u);
}

} // namespace mesh_pass_binding_names_tests_file
