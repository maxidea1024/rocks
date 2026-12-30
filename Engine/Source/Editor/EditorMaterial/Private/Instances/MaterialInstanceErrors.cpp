#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceErrors.h"

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionInstanceStandIn.h"
#include "MaterialInstanceAssets.h"
#include "MaterialInstancePreview.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialStaticVariantRule.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

constexpr usize ErrorInlineBytes = 256;

} // namespace

MaterialInstanceErrors::MaterialInstanceErrors(Allocator& allocator,
                                               const MaterialDiagnosis::Sources& sources,
                                               MaterialFunctionInstanceStandIn* standIn) noexcept
    : allocator_(allocator), sources_(sources), standIn_(standIn), diagnosis_(allocator, sources),
      first_(allocator) {
}

MaterialInstanceErrors::~MaterialInstanceErrors() noexcept = default;

bool MaterialInstanceErrors::HasWork(uint64 revision) const noexcept {
    return revision != seenRevision_ || diagnosis_.HasShaderChanges();
}

bool MaterialInstanceErrors::Update(uint64 revision) noexcept {
    const bool isStale = revision != seenRevision_;
    // 실패해도 같은 값을 프레임마다 다시 하지 않는다.
    seenRevision_ = revision;
    const Result<MaterialDiagnosisChange> diagnosed =
        isStale ? diagnosis_.Update() : diagnosis_.UpdateShaderErrors();
    if (diagnosed.Error() == ErrorCode::Busy) {
        seenRevision_ = 0;
        return false;
    }

    const usize oldCount = count_;
    const uint32 oldShaders = shaderCount_;
    const bool wasOwnerKnown = isOwnerKnown_;
    const AssetId oldOwner = owner_;
    String oldFirst = Move(first_);
    first_ = String(allocator_);
    count_ = 0;
    shaderCount_ = 0;
    isOwnerKnown_ = false;
    owner_ = {};
    ownerType_ = {};
    if (diagnosed) {
        if (auto read = Read(); !read) {
            Log::Warning(LogEditorMaterial,
                         "The shader errors of the material instance could not be read ({Error})",
                         ErrorCodeName(read.Error()));
        }
    } else if (HasReadableParent()) {
        Log::Warning(LogEditorMaterial,
                     "The material instance could not be checked for shader errors ({Error})",
                     ErrorCodeName(diagnosed.Error()));
    }

    return count_ != oldCount || shaderCount_ != oldShaders || isOwnerKnown_ != wasOwnerKnown ||
           !(owner_ == oldOwner) || !(first_.View() == oldFirst.View());
}

Result<void> MaterialInstanceErrors::Read() noexcept {
    count_ = diagnosis_.ErrorCount();
    if (count_ == 0 && diagnosis_.ShaderCount() == 0) {
        return Result<void>::Success();
    }

    if (auto found = FindOwner(); !found) {
        return found;
    }

    isOwnerKnown_ = true;
    shaderCount_ = owner_.IsNull() ? diagnosis_.ShaderCount() : 0;
    if (count_ == 0) {
        owner_ = {};
        ownerType_ = {};
        return Result<void>::Success();
    }

    StringBuilder<ErrorInlineBytes> text(allocator_);
    const StringView title = diagnosis_.NodeTitle(0);
    if (!title.IsEmpty()) {
        text << title << ": ";
    }

    text << diagnosis_.Diagnostics().items[0].message.View();
    if (auto written = text.Status(); !written) {
        return written;
    }

    return first_.TryAssign(text.View());
}

bool MaterialInstanceErrors::HasReadableParent() const noexcept {
    if (standIn_ != nullptr) {
        // 함수를 읽지 못했으면 부모 탓이다.
        return !standIn_->Function().IsNull();
    }

    return ReadMaterialInstancePreview(sources_.packages, sources_.material).problem ==
           MaterialPreviewProblem::None;
}

Result<void> MaterialInstanceErrors::FindFunctionOwner() noexcept {
    ObjectRegistry& registry = sources_.packages.Registry();
    const ObjectAccessContext access = sources_.packages.Access();
    const Span<const AssetId> assets = standIn_->Assets();
    if (assets.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto lease = registry.Resolve<MaterialInstance>(access, standIn_->Instance());
    auto own = lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
    if (!own) {
        return Result<void>::Failure(own.Error());
    }

    if (HasMaterialStaticVariantOverrides(*own.Value())) {
        return Result<void>::Success();
    }

    // 부모 함수 인스턴스들은 하나로 합쳐 두었으므로 그 가운데 누구의 값인지는 가리지 않고 가장
    // 가까운 부모를 연다.
    const bool hasParents = assets.Size() > 1;
    bool isParents = false;
    if (hasParents) {
        auto parentLease = registry.Resolve<MaterialInstance>(access, own.Value()->parent.Handle());
        auto parents = parentLease ? parentLease.Value().Get()
                                   : Result<MaterialInstance*>::Failure(parentLease.Error());
        if (!parents) {
            return Result<void>::Failure(parents.Error());
        }

        isParents = HasMaterialStaticVariantOverrides(*parents.Value());
    }

    owner_ = isParents ? assets[0] : assets[assets.Size() - 1];
    ownerType_ =
        isParents ? ObjectTypeIdOf<MaterialFunctionInstance>() : ObjectTypeIdOf<MaterialFunction>();
    return Result<void>::Success();
}

Result<void> MaterialInstanceErrors::FindOwner() noexcept {
    if (standIn_ != nullptr) {
        return FindFunctionOwner();
    }

    ObjectRegistry& registry = sources_.packages.Registry();
    const ObjectAccessContext access = sources_.packages.Access();
    ObjectHandle at = sources_.material;
    for (usize depth = 0; depth < MaxMaterialInstanceChain; ++depth) {
        auto lease = registry.Resolve<MaterialInstance>(access, at);
        if (!lease) {
            break;
        }

        auto instance = lease.Value().Get();
        if (!instance) {
            return Result<void>::Failure(instance.Error());
        }

        if (HasMaterialStaticVariantOverrides(*instance.Value())) {
            break;
        }

        at = instance.Value()->parent.Handle();
    }

    if (at == sources_.material) {
        return Result<void>::Success();
    }

    const Result<AssetId> owner = MaterialAssetIdOf(sources_.packages, at);
    const auto type = registry.AcquireType(access, at);
    if (!owner || !type) {
        return Result<void>::Failure(!owner ? owner.Error() : type.Error());
    }

    owner_ = owner.Value();
    ownerType_ = type.Value().IsA(ObjectTypeIdOf<MaterialInstance>())
                     ? ObjectTypeIdOf<MaterialInstance>()
                     : ObjectTypeIdOf<Material>();
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
