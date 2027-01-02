#include <RenderBase/EngineComputePrewarm.h>

#include <Core/Diagnostics/Log.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCore/ShaderLibrary.h>
#include <ShaderCore/ShaderTypeRegistry.h>

namespace rocks::render {

namespace engine_compute_prewarm_detail {

constexpr LogCategory LogPipelinePrewarm{"Pipeline"};

bool IsWanted(const ShaderSet& shaders, uint32 entry, uint64 onlyType) noexcept {
    const shader::ShaderLibraryEntry& record = *shaders.Entry(entry);
    if (record.stage != shader::ShaderStageCompute || record.developmentOnly ||
        (onlyType != 0 && record.key.nameHash != onlyType) ||
        !shaders.EntryFeaturesSupported(entry)) {
        return false;
    }

    const shader::ShaderTypeDesc* const type = shaders.Registry().Find(record.key.nameHash);
    return type != nullptr && (type->flags & shader::ShaderTypeCreatedOnUse) == 0;
}

// 이 집합의 나머지도 받지 않을 실패인가다.
bool RefusesAll(ErrorCode error) noexcept {
    return error == ErrorCode::Unsupported || error == ErrorCode::Destroyed;
}

} // namespace engine_compute_prewarm_detail

void EngineComputePrewarm::Follow(PipelineCache& cache, ShaderSet* shaders) noexcept {
    namespace detail = engine_compute_prewarm_detail;
    if (shaders == nullptr || shaders->State() != ShaderSetState::Ready ||
        shaders->Epoch() == epoch_) {
        return;
    }

    uint32 requested = 0;
    uint32 failed = 0;
    ErrorCode firstError = ErrorCode::None;
    for (uint32 entry = 0; entry < shaders->EntryCount(); ++entry) {
        // 항목은 묶음 id 차례다. 여기서부터는 머티리얼의 것이다.
        if (shaders->Entry(entry)->key.bundleId != 0) {
            break;
        }

        if (!detail::IsWanted(*shaders, entry, onlyType_)) {
            continue;
        }

        ComputePipelineRequest request;
        request.set = shaders;
        request.computeEntry = entry;
        const auto ticket = cache.Request(request, PipelinePriority::Normal);
        if (ticket) {
            ++requested;
            continue;
        }

        if (detail::RefusesAll(ticket.Error())) {
            return;
        }

        firstError = failed == 0 ? ticket.Error() : firstError;
        ++failed;
    }

    epoch_ = shaders->Epoch();
    requested_ = requested;
    if (failed != 0) {
        Log::Warning(detail::LogPipelinePrewarm,
                     "{Failed} engine compute pipelines could not be requested ahead of their "
                     "first use (first error {Error}); they are created when they are first used",
                     failed, ErrorCodeName(firstError));
    }

    if (requested != 0) {
        Log::Info(detail::LogPipelinePrewarm,
                  "{Count} engine compute pipelines were requested ahead of their first use",
                  requested);
    }
}

} // namespace rocks::render
