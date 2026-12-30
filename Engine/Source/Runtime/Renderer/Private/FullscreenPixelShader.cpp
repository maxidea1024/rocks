#include <Renderer/FullscreenPixelShader.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <ShaderCore/ShaderLibraryContents.h>

// 전체 화면 pass PS 여는 도우미다(Docs/Design/Renderer 31.9절 RS8b1).
namespace rocks::render {

const FullscreenPixelShader* SampledFullscreenPixelShaders::For(uint32 sampleCount) const noexcept {
    if (sampleCount == 1) {
        return single.IsOpen() ? &single : nullptr;
    }

    for (const int32 samples : MsaaShaderSampleCounts) {
        if (static_cast<uint32>(samples) == sampleCount) {
            const FullscreenPixelShader& shader = msaa[MsaaSampleCountPermutation(sampleCount)];
            return shader.IsOpen() ? &shader : nullptr;
        }
    }

    return nullptr;
}

Result<void> OpenFullscreenPixelShader(Allocator& allocator, ShaderSet& shaders,
                                       const SharedConstantSlotTable& slots, uint32 vertexEntry,
                                       uint32 pixelEntry,
                                       const shader::ShaderParameterLayout& layout,
                                       const graphics::PipelineBindingNames& bindings,
                                       const char* what, FullscreenPixelShader& out) noexcept {
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertexEntry),
                                                   shaders.BindingLayout(pixelEntry)};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer {Pass} shared constant map failed: {Reason}",
                   StringView(what), StringView(reason != nullptr ? reason : "no reason"));
        return Result<void>::Failure(slotMap.Error());
    }

    auto resourceMap = ShaderResourceMap::Build(allocator, layout, stages, bindings, &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer {Pass} resource map failed: {Reason}", StringView(what),
                   StringView(reason != nullptr ? reason : "no reason"));
        return Result<void>::Failure(resourceMap.Error());
    }

    auto map = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    out.entry = pixelEntry;
    out.slotMap = slotMap.Value();
    out.resourceMap = Move(map.Value());
    return Result<void>::Success();
}

Result<void> OpenSampledFullscreenPixelShaders(Allocator& allocator, ShaderSet& shaders,
                                               const SharedConstantSlotTable& slots,
                                               uint32 vertexEntry,
                                               const FullscreenPixelType& single,
                                               const FullscreenPixelType& msaa, const char* what,
                                               SampledFullscreenPixelShaders& out) noexcept {
    auto singleEntry = shaders.FindEntry(single.type.hash, shader::NoVertexInputType);
    if (!singleEntry) {
        Log::Error(LogRenderer,
                   "Renderer {Pass} needs {Type} in the engine shader set (recook the engine "
                   "shaders): {Error}",
                   StringView(what), single.type.name, ErrorCodeName(singleEntry.Error()));
        return Result<void>::Failure(singleEntry.Error());
    }

    if (auto opened =
            OpenFullscreenPixelShader(allocator, shaders, slots, vertexEntry, singleEntry.Value(),
                                      single.layout, single.bindings, what, out.single);
        !opened) {
        return opened;
    }

    // 표본별 타입의 desc다(형식이 그 타입을 쓰는지 — 렌더 경로·요구 기능 — 를 본다).
    const shader::ShaderTypeDesc* msaaDesc = nullptr;
    for (const shader::ShaderTypeDesc* type : RendererShaderTypes()) {
        if (type->nameHash == msaa.type.hash) {
            msaaDesc = type;
            break;
        }
    }

    if (msaaDesc == nullptr) {
        Log::Error(LogRenderer,
                   "Renderer {Pass} sample rate type {Type} is not a renderer shader type",
                   StringView(what), msaa.type.name);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 집합 형식이 쓰지 않는 타입은 쿠킹되지 않았다(Deferred만 쿠킹 — MSAA는 Forward+ 경로).
    if (!shader::ShaderTypeAvailableInFormat(*msaaDesc, shaders.Library().Facts())) {
        return Result<void>::Success();
    }

    for (const int32 samples : MsaaShaderSampleCounts) {
        const uint32 permutation = MsaaSampleCountPermutation(static_cast<uint32>(samples));
        auto entry = shaders.FindEntry(msaa.type.hash, shader::NoVertexInputType, permutation);
        if (!entry) {
            Log::Error(LogRenderer,
                       "Renderer {Pass} needs {Type} ({Samples} samples) in the engine shader set "
                       "(recook the engine shaders): {Error}",
                       StringView(what), msaa.type.name, samples, ErrorCodeName(entry.Error()));
            return Result<void>::Failure(entry.Error());
        }

        // 표본 빈도 shading이 없는 장치는 표본별 판을 만들 수 없다(렌더러 판정이 1표본이다).
        if (!shaders.EntryFeaturesSupported(entry.Value())) {
            continue;
        }

        if (auto opened =
                OpenFullscreenPixelShader(allocator, shaders, slots, vertexEntry, entry.Value(),
                                          msaa.layout, msaa.bindings, what, out.msaa[permutation]);
            !opened) {
            return opened;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
