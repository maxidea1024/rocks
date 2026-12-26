#include <ShaderCompiler/DevelopmentMaterialResults.h>

#include <Core/Move.h>

namespace rocks::shader {

Result<void>
DevelopmentMaterialResults::AddFailure(StringView formatId, uint64 bundleId,
                                       ShaderBundleDropReason reason,
                                       Array<ShaderDiagnostic>&& diagnostics) noexcept {
    DevelopmentMaterialFailure failure(failures_.GetAllocator());
    if (auto named = failure.formatId.TryAssign(formatId); !named) {
        return named;
    }

    failure.bundleId = bundleId;
    failure.reason = reason;
    failure.diagnostics = Move(diagnostics);
    return failures_.TryPushBack(Move(failure));
}

Result<void>
DevelopmentMaterialResults::AddCompiled(StringView formatId,
                                        Array<ShaderBundleShaderCount>&& counts) noexcept {
    CompiledFormat format(compiled_.GetAllocator());
    if (auto named = format.formatId.TryAssign(formatId); !named) {
        return named;
    }

    format.counts = Move(counts);
    return compiled_.TryPushBack(Move(format));
}

const DevelopmentMaterialFailure*
DevelopmentMaterialResults::FindFailure(StringView formatId, uint64 bundleId) const noexcept {
    for (const DevelopmentMaterialFailure& failure : failures_) {
        if (failure.bundleId == bundleId && failure.formatId.View() == formatId) {
            return &failure;
        }
    }

    return nullptr;
}

uint32 DevelopmentMaterialResults::ShaderCount(StringView formatId,
                                               uint64 bundleId) const noexcept {
    for (const CompiledFormat& format : compiled_) {
        if (format.formatId.View() != formatId) {
            continue;
        }

        for (const ShaderBundleShaderCount& count : format.counts) {
            if (count.bundleId == bundleId) {
                return count.shaders;
            }
        }
    }

    return 0;
}

} // namespace rocks::shader
