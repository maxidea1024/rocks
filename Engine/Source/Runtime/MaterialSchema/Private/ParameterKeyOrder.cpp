#include <Base/Guid.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/ParameterKey.h>

// 파라미터 키 순서와 파라미터 표 검증이다(Docs/Design/MaterialSystem 12.8절 MS3d3).
namespace rocks::material {

namespace {

int32 CompareGuids(const Guid& left, const Guid& right) noexcept {
    return GuidLess(left, right) ? -1 : (GuidLess(right, left) ? 1 : 0);
}

} // namespace

int32 CompareParameterKeyParts(const ParameterKey& key, AssetId owner, Guid parameterId,
                               ParameterScopeKind kind, Guid layer,
                               Span<const Guid> callPath) noexcept {
    if (int32 order = CompareGuids(key.ownerAssetId.value, owner.value); order != 0) {
        return order;
    }

    if (int32 order = CompareGuids(key.parameterId, parameterId); order != 0) {
        return order;
    }

    if (key.scope.kind != kind) {
        return static_cast<uint8>(key.scope.kind) < static_cast<uint8>(kind) ? -1 : 1;
    }

    if (int32 order = CompareGuids(key.scope.layer, layer); order != 0) {
        return order;
    }

    const usize count = key.scope.callPath.Size();
    const usize shared = count < callPath.Size() ? count : callPath.Size();
    for (usize index = 0; index < shared; ++index) {
        if (int32 order = CompareGuids(key.scope.callPath[index], callPath[index]); order != 0) {
            return order;
        }
    }

    if (count != callPath.Size()) {
        return count < callPath.Size() ? -1 : 1;
    }

    return 0;
}

Result<void> CopyParameterKey(const ParameterKey& from, ParameterKey& to) noexcept {
    to.ownerAssetId = from.ownerAssetId;
    to.parameterId = from.parameterId;
    to.scope.kind = from.scope.kind;
    to.scope.layer = from.scope.layer;
    to.scope.callPath.Clear();
    return to.scope.callPath.TryAppend(from.scope.callPath.View());
}

int32 CompareParameterKeys(const ParameterKey& left, const ParameterKey& right) noexcept {
    return CompareParameterKeyParts(left, right.ownerAssetId, right.parameterId, right.scope.kind,
                                    right.scope.layer, right.scope.callPath.View());
}

Result<void> ValidateMaterialParameterTable(Span<const MaterialParameterInfo> parameters) noexcept {
    for (const MaterialParameterInfo& parameter : parameters) {
        if (parameter.type == MaterialParameterType::Font ||
            (parameter.isFont && parameter.type != MaterialParameterType::Texture)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    for (usize index = 1; index < parameters.Size(); ++index) {
        if (CompareParameterKeys(parameters[index - 1].key, parameters[index].key) >= 0) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateCookedMaterial(Span<const MaterialParameterInfo> parameters,
                                    Span<const MaterialArtifact> artifacts,
                                    Span<const MaterialFormatArtifact> formatArtifacts,
                                    usize textures, usize collections, usize subsurfaceProfiles,
                                    usize sparseVolumeTextures, usize toonProfiles,
                                    usize specularProfiles, usize virtualTextures) noexcept {
    if (auto table = ValidateMaterialParameterTable(parameters); !table) {
        return table;
    }

    const MaterialArtifactTables tables{
        parameters.Size(),    textures,     collections,      subsurfaceProfiles,
        sparseVolumeTextures, toonProfiles, specularProfiles, virtualTextures};
    for (const MaterialArtifact& artifact : artifacts) {
        if (auto valid = ValidateMaterialArtifact(artifact, tables); !valid) {
            return valid;
        }
    }

    for (const MaterialFormatArtifact& entry : formatArtifacts) {
        if (entry.artifact >= artifacts.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::material
