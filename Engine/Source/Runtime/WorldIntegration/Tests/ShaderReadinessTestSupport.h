#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCore/ShaderLibrary.h>
#include <WorldIntegration/Rendering/RenderSceneShaderReadiness.h>

// 머티리얼의 셰이더 묶음을 기다리는 시험이 함께 쓰는 가짜 공급자와 호스트다.
namespace rocks::test::shader_readiness_test_support {

inline constexpr const char* ReadinessFormat = "D3D12_SM6";
inline constexpr uint8 DefaultShaderSetByte = 0x5A;
inline constexpr uint8 ShaderWaitSetByte = 0x6B;
inline constexpr AssetId ShaderWaitMaterial{Guid{0x5253534800000000ull, 1}};

// 묶음마다 정한 상태를 돌려주는 가짜 공급자다(묶음을 열지 않는다).
class ReadinessProvider final : public render::ShaderProvider {
public:
    Result<void> RequestLibrary(const render::ShaderProvisionRequest& request,
                                render::ShaderSet& set) noexcept override {
        (void)request;
        (void)set;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    render::MaterialBundleProvision BundleProvision(StringView formatId,
                                                    uint64 bundleId) const noexcept override {
        ++queries;
        lastBundle = bundleId;
        lastFormatMatches = formatId == StringView(ReadinessFormat);
        return provision;
    }

    render::MaterialBundleProvision provision = render::MaterialBundleProvision::Pending;
    mutable uint32 queries = 0;
    mutable uint64 lastBundle = 0;
    mutable bool lastFormatMatches = false;
};

// 쿠킹 원천 자리만 채우는 가짜다(읽으면 실패).
class EmptyCookedSource final : public render::CookedShaderLibrarySource {
public:
    Span<const graphics::Backend> Backends() const noexcept override {
        return {};
    }

    Span<const graphics::Backend> PreviewBackends() const noexcept override {
        return {};
    }

    Span<const StringView> Formats(graphics::Backend backend) const noexcept override {
        (void)backend;
        return {};
    }

    Result<void> ReadLibrary(StringView formatId, shader::ShaderLibraryKind library,
                             Array<uint8>& out) noexcept override {
        (void)formatId;
        (void)library;
        (void)out;
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    StringView Problem() const noexcept override {
        return StringView();
    }
};

// 기본 머티리얼 desc 하나(형식 artifact 하나)를 갖는 판 위의 호스트다.
struct ReadinessRig {
    ReadinessRig() noexcept : host(allocator), artifact(allocator), formatArtifact(allocator) {
        for (uint8& value : artifact.shaderSetId.bytes) {
            value = DefaultShaderSetByte;
        }

        ok = formatArtifact.formatId.TryAssign(StringView(ReadinessFormat)).IsOk();
        formatArtifact.artifact = 0;
        desc.artifacts = Span<const material::MaterialArtifact>(&artifact, 1);
        desc.formatArtifacts = Span<const material::MaterialFormatArtifact>(&formatArtifact, 1);
        bundle = shader::MaterialShaderBundleId(artifact.shaderSetId);
    }

    ~ReadinessRig() noexcept {
        host.DetachProvider(provider);
        host.DetachCookedLibraries(cooked);
    }

    Result<void> Publish(render::ProjectBundleSource source, bool withDefault) noexcept {
        const uint64 ids[1] = {bundle};
        return host.ProjectBundles().Publish(source, StringView(ReadinessFormat),
                                             Span<const uint64>(ids, withDefault ? 1u : 0u));
    }

    RenderSceneShaderReadiness Judge(bool defaultReady = true) const noexcept {
        return JudgeMaterialShaderReadiness(&host, defaultReady ? &desc : nullptr);
    }

    SystemAllocator allocator;
    render::EngineShaderHost host;
    ReadinessProvider provider;
    EmptyCookedSource cooked;
    material::MaterialArtifact artifact;
    material::MaterialFormatArtifact formatArtifact;
    render::RenderMaterialDesc desc;
    uint64 bundle = 0;
    bool ok = false;
};

} // namespace rocks::test::shader_readiness_test_support
