#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderMaterialDesc.h>
#include <ShaderCore/ShaderLibrary.h>

// 머티리얼의 셰이더 묶음을 기다리는 장면의 시험 도구다. 시험이 EngineShaderHost에 묶음을 게시하면
// 그 묶음을 가리키는 머티리얼이 준비된다.
namespace rocks::test::shader_bundle_test_support {

inline constexpr const char* BundleTestFormat = "D3D12_SM6";

// 묶음 상태 하나만 답하는 공급자다.
class BundleStateProvider final : public render::ShaderProvider {
public:
    Result<void> RequestLibrary(const render::ShaderProvisionRequest& request,
                                render::ShaderSet& set) noexcept override {
        (void)request;
        (void)set;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    render::MaterialBundleProvision BundleProvision(StringView formatId,
                                                    uint64 bundleId) const noexcept override {
        (void)formatId;
        (void)bundleId;
        return provision;
    }

    render::MaterialBundleProvision provision = render::MaterialBundleProvision::Pending;
};

// 셰이더 묶음 하나를 가리키는 머티리얼 기술이다.
struct BundleDesc {
    BundleDesc(Allocator& allocator, uint8 key) noexcept
        : artifact(allocator), formatArtifact(allocator) {
        for (uint8& value : artifact.shaderSetId.bytes) {
            value = key;
        }

        ok = formatArtifact.formatId.TryAssign(StringView(BundleTestFormat)).IsOk();
        formatArtifact.artifact = 0;
        desc.artifacts = Span<const material::MaterialArtifact>(&artifact, 1);
        desc.formatArtifacts = Span<const material::MaterialFormatArtifact>(&formatArtifact, 1);
        bundle = shader::MaterialShaderBundleId(artifact.shaderSetId);
    }

    material::MaterialArtifact artifact;
    material::MaterialFormatArtifact formatArtifact;
    render::RenderMaterialDesc desc;
    uint64 bundle = 0;
    bool ok = false;
};

} // namespace rocks::test::shader_bundle_test_support
