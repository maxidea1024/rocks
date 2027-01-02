// 열린 패키지 위에서 메시 임포트 서비스를 부르는 문맥이다(Docs/Design/Foliage 19.4절).
#include "PlantExportContext.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Move.h>

namespace rocks::plant {

PlantExportContext::PlantExportContext(EditorPackageSet& packages, Allocator& allocator) noexcept
    : packages_(packages), access_(packages.Access()), outputs_(allocator), warnings_(allocator) {
}

Result<ObjectHandle> PlantExportContext::AddOutput(AssetId id, TypeId type, bool isNew) noexcept {
    const EditorPackageInfo* const info = packages_.Find(id);
    if (info == nullptr) {
        return Refuse(AssetDiagnosticCode::None, ErrorCode::NotFound, id);
    }

    auto asset = packages_.Registry().FindChild(access_, info->package, "");
    if (!asset) {
        return Refuse(AssetDiagnosticCode::None, asset.Error(), id);
    }

    auto actual = packages_.Registry().AcquireType(access_, asset.Value());
    if (!actual) {
        return Refuse(AssetDiagnosticCode::None, actual.Error(), id);
    }

    if (actual.Value().Id() != type) {
        return Refuse(AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch, id);
    }

    auto added =
        outputs_.TryPushBack({.id = id, .type = type, .asset = asset.Value(), .isNew = isNew});
    return added ? Move(asset) : Refuse(AssetDiagnosticCode::None, added.Error(), id);
}

Span<const AssetImportSource> PlantExportContext::Sources() const noexcept {
    return {};
}

const void* PlantExportContext::Options() const noexcept {
    return nullptr;
}

bool PlantExportContext::IsReimport() const noexcept {
    return !outputs_.IsEmpty() && !outputs_[0].isNew;
}

ObjectRegistry& PlantExportContext::Registry() noexcept {
    return packages_.Registry();
}

const ObjectAccessContext& PlantExportContext::Access() const noexcept {
    return access_;
}

Result<ObjectHandle> PlantExportContext::Output(StringView key, TypeId type) noexcept {
    // 스켈레톤과 물리 에셋은 내보내기가 직접 쓴다. 서비스가 보조 출력을 만들 일이 없다.
    if (!key.IsEmpty() || outputs_.IsEmpty() || outputs_[0].type != type) {
        return Refuse(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, MainId());
    }

    return Result<ObjectHandle>::Success(outputs_[0].asset);
}

Result<BulkDataRef> PlantExportContext::AddBulk(ObjectHandle output, Array<uint8>&& raw) noexcept {
    const OutputAsset* const made = FindOutput(output);
    return made != nullptr ? packages_.StageBulk(made->id, Move(raw))
                           : Result<BulkDataRef>::Failure(ErrorCode::InvalidArgument);
}

bool PlantExportContext::IsExistingOutput(ObjectHandle output) const noexcept {
    const OutputAsset* const made = FindOutput(output);
    return made != nullptr && !made->isNew;
}

Result<PackageBulkSource*> PlantExportContext::OutputBulk(ObjectHandle output) noexcept {
    const OutputAsset* const made = FindOutput(output);
    const EditorPackageInfo* const info = made != nullptr ? packages_.Find(made->id) : nullptr;
    return info != nullptr ? Result<PackageBulkSource*>::Success(info->store)
                           : Result<PackageBulkSource*>::Failure(ErrorCode::InvalidArgument);
}

Result<void> PlantExportContext::Warn(AssetDiagnosticCode code, uint64 detail) noexcept {
    if (!AssetDiagnosticIsWarning(code)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EditorWarning warning;
    warning.kind = EditorWarningKind::ImportWarning;
    warning.diagnostic.code = code;
    warning.diagnostic.asset = MainId();
    warning.diagnostic.detail = detail;
    return warnings_.TryPushBack(warning);
}

Result<void> PlantExportContext::Fail(AssetDiagnosticCode code, ErrorCode error,
                                      uint64 detail) noexcept {
    failure_ = AssetDiagnostic{};
    failure_.code = code;
    failure_.error = error;
    failure_.asset = MainId();
    failure_.detail = detail;
    return Result<void>::Failure(error);
}

Result<void> PlantExportContext::AddTag(StringView, StringView) noexcept {
    // 임포트 기록이 없어 적을 곳이 없다.
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Span<const ImportTag> PlantExportContext::PreviousTags() const noexcept {
    return {};
}

Result<ObjectHandle> PlantExportContext::OpenAsset(AssetId asset) noexcept {
    if (asset.IsNull()) {
        return Refuse(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, asset);
    }

    // 먼저 쓴 스켈레톤과 물리 에셋은 아직 파일이 없을 수 있지만 열려 있다.
    if (const OutputAsset* const made = FindOutput(asset); made != nullptr) {
        return made != outputs_.Data()
                   ? Result<ObjectHandle>::Success(made->asset)
                   : Refuse(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, asset);
    }

    AssetDiagnostic diagnostic;
    auto opened = packages_.Open(asset, &warnings_, &diagnostic);
    if (!opened) {
        failure_ = diagnostic;
        failure_.error = opened.Error();
        failure_.asset = MainId();
        failure_.related = asset;
        return Result<ObjectHandle>::Failure(opened.Error());
    }

    auto representative = packages_.Registry().FindChild(access_, opened.Value(), "");
    return representative ? Move(representative)
                          : Refuse(AssetDiagnosticCode::None, representative.Error(), asset);
}

Result<ObjectHandle> PlantExportContext::EditAsset(AssetId asset) noexcept {
    // 고치는 것은 내보내기가 미리 확인한 출력뿐이다. 잎이나 머티리얼은 고치지 않는다.
    const OutputAsset* const made = FindOutput(asset);
    return made != nullptr && made != outputs_.Data()
               ? Result<ObjectHandle>::Success(made->asset)
               : Refuse(AssetDiagnosticCode::None, ErrorCode::PermissionDenied, asset);
}

usize PlantExportContext::GroupSize() const noexcept {
    return 1;
}

usize PlantExportContext::GroupIndex() const noexcept {
    return 0;
}

AssetId PlantExportContext::MemberAsset(usize index) const noexcept {
    return index == 0 ? MainId() : AssetId{};
}

const PlantExportContext::OutputAsset*
PlantExportContext::FindOutput(ObjectHandle asset) const noexcept {
    for (const OutputAsset& output : outputs_) {
        if (output.asset == asset) {
            return &output;
        }
    }

    return nullptr;
}

const PlantExportContext::OutputAsset* PlantExportContext::FindOutput(AssetId id) const noexcept {
    for (const OutputAsset& output : outputs_) {
        if (output.id == id) {
            return &output;
        }
    }

    return nullptr;
}

AssetId PlantExportContext::MainId() const noexcept {
    return outputs_.IsEmpty() ? AssetId{} : outputs_[0].id;
}

Result<ObjectHandle> PlantExportContext::Refuse(AssetDiagnosticCode code, ErrorCode error,
                                                AssetId related) noexcept {
    failure_ = AssetDiagnostic{};
    failure_.code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
    failure_.error = error;
    failure_.asset = MainId();
    failure_.related = related;
    return Result<ObjectHandle>::Failure(error);
}

} // namespace rocks::plant
