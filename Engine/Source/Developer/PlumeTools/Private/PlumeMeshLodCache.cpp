#include <Base/Compiler.h>

#include <PlumeTools/PlumeMeshLodCache.h>

#include <Core/Move.h>
#include <Plume/PlumeParameterBindings.h>
#include <Plume/PlumeResolvedParameterBinding.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
namespace {

// binding 하나의 값이다: 기본값, 그다음 static int 기록(10.17.2절 차례 1·2). 찾지 못하고 used면
// unresolved에 더한다.
Result<int32> LodCacheValue(const PlumeParameterBindingWithValue& binding, StringView emitterName,
                            const PlumeCompiledSystemData* compiled, bool used, int32 meshIndex,
                            PlumeMeshLodField field,
                            Array<PlumeMeshLodUnresolved>& unresolved) noexcept {
    auto value = PlumeReadBindingInt(binding);
    if (!value) {
        return value;
    }

    if (compiled == nullptr || binding.binding.name.IsEmpty()) {
        return value;
    }

    PlumeResolvedParameterBinding resolved(unresolved.GetAllocator());
    if (auto made = PlumeResolveParameterBinding(binding.binding, emitterName, resolved); !made) {
        return Result<int32>::Failure(made.Error());
    }

    const PlumeCompiledStaticVariable* found =
        PlumeFindCompiledStaticVariable(*compiled, resolved.name.View());
    if (found != nullptr && found->type == PlumeTypes::Int) {
        return Result<int32>::Success(found->value);
    }

    if (!used) {
        return value;
    }

    PlumeMeshLodUnresolved entry(unresolved.GetAllocator());
    entry.meshIndex = meshIndex;
    entry.field = field;
    entry.defaultValue = value.Value();
    entry.resolvedName = Move(resolved.name);
    if (!unresolved.TryPushBack(Move(entry))) {
        return Result<int32>::Failure(ErrorCode::OutOfMemory);
    }

    return value;
}

} // namespace
#endif

Result<void> PlumeCacheMeshLodValues(PlumeMeshRendererProperties& renderer, StringView emitterName,
                                     const PlumeCompiledSystemData* compiled,
                                     Array<PlumeMeshLodUnresolved>& unresolved) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    for (usize index = 0; index < renderer.meshes.Size(); ++index) {
        PlumeMeshRendererMesh& entry = renderer.meshes[index];
        const int32 meshIndex = static_cast<int32>(index);
        auto level = LodCacheValue(entry.lodLevelBinding, emitterName, compiled,
                                   entry.lodMode == PlumeMeshLodMode::LodLevel, meshIndex,
                                   PlumeMeshLodField::Level, unresolved);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        auto bias = LodCacheValue(entry.lodBiasBinding, emitterName, compiled,
                                  entry.lodMode == PlumeMeshLodMode::LodBias, meshIndex,
                                  PlumeMeshLodField::Bias, unresolved);
        if (!bias) {
            return Result<void>::Failure(bias.Error());
        }

        entry.lodLevel = level.Value();
        entry.lodBias = bias.Value();
    }

    return Result<void>::Success();
#else
    // binding은 편집 데이터라 편집 데이터 없는 빌드는 채울 수 없다.
    (void)renderer;
    (void)emitterName;
    (void)compiled;
    (void)unresolved;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks
