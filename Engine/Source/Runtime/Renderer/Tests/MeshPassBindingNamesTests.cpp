#include "../Private/RendererMaterialDraw.h"

#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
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

// 그림자 머티리얼 셰이더는 메시 pass의 자원에 가상 그림자의 풀을 더 읽고 쓴다. 풀의 자리는 메시
// pass의 자리를 덮지 않는다(Docs/Design/VirtualShadows 5.6절).
TEST(MeshPassBindingNames_ShadowMaterialsAddThePool) {
    const graphics::PipelineBindingNames mesh = render::MeshPassBindingNames();
    const graphics::PipelineBindingNames shadow = render::ShadowMaterialBindingNames();
    uint32 added = 0;
    for (usize slot = 0; slot < graphics::MaxPipelineNamedSlots; ++slot) {
        CHECK(mesh.bufferViews[slot].IsEmpty() ||
              mesh.bufferViews[slot] == shadow.bufferViews[slot]);
        CHECK(mesh.writableTextures[slot].IsEmpty() ||
              mesh.writableTextures[slot] == shadow.writableTextures[slot]);
        // 쓰는 자리의 번호는 버퍼와 텍스처가 나눠 쓴다.
        CHECK(shadow.writableTextures[slot].IsEmpty() || shadow.writableBuffers[slot].IsEmpty());
        added += mesh.bufferViews[slot] == shadow.bufferViews[slot] ? 0u : 1u;
        added += mesh.writableTextures[slot] == shadow.writableTextures[slot] ? 0u : 1u;
    }

    const shader::ShaderParameterLayout& layout =
        shader::ShaderParameterLayoutOf<render::VirtualShadowDrawParameters>();
    CHECK(added == layout.resources.Size());
    for (const shader::ShaderParameterResource& resource : layout.resources) {
        const bool isWritten =
            resource.kind == shader::ShaderParameterResourceKind::GraphTextureUav;
        bool isNamed = false;
        for (usize slot = 0; slot < graphics::MaxPipelineNamedSlots; ++slot) {
            isNamed = isNamed || (isWritten ? shadow.writableTextures[slot] == resource.name
                                            : shadow.bufferViews[slot] == resource.name);
        }

        CHECK(isNamed);
    }
}

} // namespace mesh_pass_binding_names_tests_file
