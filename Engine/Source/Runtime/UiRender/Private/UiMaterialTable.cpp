#include <UiRender/UiMaterialTable.h>

#include <Core/Diagnostics/Log.h>
#include <MaterialRuntime/MaterialArtifactSelection.h>
#include <MaterialRuntime/MaterialConstantInputs.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialArtifact.generated.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialConstantInstruction.generated.h>
#include <MaterialSchema/MaterialConstantSlot.generated.h>
#include <MaterialSchema/MaterialFormatArtifact.generated.h>
#include <MaterialSchema/MaterialParameterCopy.h>
#include <MaterialSchema/MaterialParameterInfo.generated.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialTextureSlot.generated.h>
#include <MaterialSchema/ParameterKey.generated.h>
#include <Object/ValueCopy.h>
#include <Platform/Memory.h>
#include <MaterialSchema/MaterialCollectionValues.h>
#include <ShaderCore/ShaderLibrary.h>
#include <ShaderCore/ShaderType.h>
#include <UiRender/UiShaderTypes.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiMaterial{"UiRender"};

bool SameState(const material::MaterialRenderState& left,
               const material::MaterialRenderState& right) noexcept {
    return left.domain == right.domain && left.blendMode == right.blendMode &&
           left.twoSided == right.twoSided && left.shadingModels == right.shadingModels &&
           left.usesOpacityMask == right.usesOpacityMask && left.usesWpo == right.usesWpo &&
           left.usesPdo == right.usesPdo && left.castsShadow == right.castsShadow &&
           left.castsRayTracedShadow == right.castsRayTracedShadow &&
           left.engineDefaultMaterial == right.engineDefaultMaterial &&
           left.floatVectors == right.floatVectors && left.textureSlots == right.textureSlots;
}

bool SameFloats(Span<const float> left, Span<const float> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        // 비트 비교다(결정적 평가 — NaN도 같은 비트면 같다).
        if (platform::BitCast<uint32>(left[index]) != platform::BitCast<uint32>(right[index])) {
            return false;
        }
    }

    return true;
}

uint32 ReasonBit(UiMaterialReason reason) noexcept {
    return 1u << static_cast<uint32>(reason);
}

} // namespace

const char* UiMaterialReasonName(UiMaterialReason reason) noexcept {
    switch (reason) {
    case UiMaterialReason::None:
        return "None";
    case UiMaterialReason::Unsupported:
        return "Unsupported";
    case UiMaterialReason::Collections:
        return "Collections";
    case UiMaterialReason::Incomplete:
        return "Incomplete";
    case UiMaterialReason::Failed:
        return "Failed";
    case UiMaterialReason::PendingTexture:
        return "PendingTexture";
    case UiMaterialReason::NoContext:
        return "NoContext";
    case UiMaterialReason::NoProjectSet:
        return "NoProjectSet";
    }

    return "Unknown";
}

UiMaterialChoice ChooseUiMaterial(const UiMaterialRow* own, const UiMaterialRow* fallback,
                                  bool hasContext) noexcept {
    if (own != nullptr && own->verdict == UiMaterialVerdict::Draw) {
        return UiMaterialChoice::Own;
    }

    if (own != nullptr && own->verdict == UiMaterialVerdict::Wait) {
        return UiMaterialChoice::Wait;
    }

    if (fallback != nullptr && fallback->verdict == UiMaterialVerdict::Draw) {
        return UiMaterialChoice::Default;
    }

    if (fallback != nullptr && fallback->verdict == UiMaterialVerdict::Wait) {
        return UiMaterialChoice::Wait;
    }

    return hasContext ? UiMaterialChoice::Tint : UiMaterialChoice::Wait;
}

const UiMaterialCollectionValues* UiMaterialCollectionAt(const UiMaterialRow& row,
                                                         uint32 slot) noexcept {
    const material::MaterialArtifact* const artifact = row.artifact;
    const Array<UiMaterialCollectionValues>& collections = row.source.collections;
    if (artifact == nullptr || slot >= artifact->collections.Size() ||
        artifact->collections[slot] >= collections.Size()) {
        return nullptr;
    }

    const UiMaterialCollectionValues& values = collections[artifact->collections[slot]];
    return !values.collection.IsNull() && values.layout == artifact->collectionLayouts[slot]
               ? &values
               : nullptr;
}

const char* UiMaterialChoiceName(UiMaterialChoice choice) noexcept {
    switch (choice) {
    case UiMaterialChoice::Own:
        return "Own";
    case UiMaterialChoice::Default:
        return "Default";
    case UiMaterialChoice::Wait:
        return "Wait";
    case UiMaterialChoice::Tint:
        return "Tint";
    }

    return "Unknown";
}

Result<UiMaterialSource> UiMaterialSource::TryCopy(const UiMaterialDesc& desc,
                                                   Allocator& allocator) noexcept {
    UiMaterialSource source(allocator);
    if (auto copied = material::TryCopyMaterialParameters(desc.parameters, allocator); !copied) {
        return Result<UiMaterialSource>::Failure(copied.Error());
    } else {
        source.parameters = Move(copied.Value());
    }

    Array<material::MaterialArtifact> artifacts(allocator);
    if (auto reserved = artifacts.TryEnsureCapacity(desc.artifacts.Size()); !reserved) {
        return Result<UiMaterialSource>::Failure(reserved.Error());
    }

    for (const material::MaterialArtifact& artifact : desc.artifacts) {
        (void)artifacts.TryEmplaceBack(allocator);
        if (auto copied = detail::TryCopyValue(artifacts.Last(), artifact, allocator); !copied) {
            return Result<UiMaterialSource>::Failure(copied.Error());
        }
    }

    Array<material::MaterialFormatArtifact> formats(allocator);
    if (auto reserved = formats.TryEnsureCapacity(desc.formatArtifacts.Size()); !reserved) {
        return Result<UiMaterialSource>::Failure(reserved.Error());
    }

    for (const material::MaterialFormatArtifact& format : desc.formatArtifacts) {
        (void)formats.TryEmplaceBack(allocator);
        if (auto copied = detail::TryCopyValue(formats.Last(), format, allocator); !copied) {
            return Result<UiMaterialSource>::Failure(copied.Error());
        }
    }

    if (!desc.parameterCollections.IsEmpty() &&
        desc.parameterCollections.Size() != desc.parameterCollectionCount) {
        return Result<UiMaterialSource>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = source.collections.TryEnsureCapacity(desc.parameterCollections.Size());
        !reserved) {
        return Result<UiMaterialSource>::Failure(reserved.Error());
    }

    for (const material::MaterialCollectionValues& collection : desc.parameterCollections) {
        (void)source.collections.TryEmplaceBack(allocator);
        UiMaterialCollectionValues& copy = source.collections.Last();
        copy.collection = collection.collection;
        copy.layout = collection.layout;
        if (auto copied = copy.values.TryAppend(collection.values); !copied) {
            return Result<UiMaterialSource>::Failure(copied.Error());
        }
    }

    source.artifacts = Move(artifacts);
    source.formatArtifacts = Move(formats);
    source.referencedTextureCount = desc.referencedTextureCount;
    source.parameterCollectionCount = desc.parameterCollectionCount;
    source.referencedSparseVolumeTextureCount = desc.referencedSparseVolumeTextureCount;
    source.virtualTextureCount = desc.virtualTextureCount;
    source.freezeTime = desc.freezeTime;
    return Result<UiMaterialSource>::Success(Move(source));
}

UiMaterialTable::UiMaterialTable(Allocator& allocator) noexcept
    : allocator_(&allocator), generations_(allocator), alive_(allocator), rows_(allocator),
      extents_(allocator), workspace_(allocator) {
}

void UiMaterialTable::SetContext(const UiMaterialContext* context) noexcept {
    hasContext_ = context != nullptr;
    context_ = context != nullptr ? *context : UiMaterialContext{};
    for (uint32 index = 0; index < alive_.Size(); ++index) {
        if (alive_[index]) {
            Evaluate(index);
        }
    }
}

Result<void> UiMaterialTable::Create(UiMaterialId id, UiMaterialSource&& source,
                                     Span<const UiMaterialTextureInput> textures) noexcept {
    if (id.IsNull() || textures.Size() < source.referencedTextureCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize rows = static_cast<usize>(id.index) + 1;
    if (rows > alive_.Size()) {
        if (auto reserved = generations_.TryEnsureCapacity(rows); !reserved) {
            return reserved;
        }

        if (auto reserved = alive_.TryEnsureCapacity(rows); !reserved) {
            return reserved;
        }

        if (auto reserved = rows_.TryEnsureCapacity(rows); !reserved) {
            return reserved;
        }

        while (alive_.Size() < rows) {
            (void)generations_.TryPushBack(0);
            (void)alive_.TryPushBack(false);
            (void)rows_.TryEmplaceBack(*allocator_);
        }
    }

    if (alive_[id.index] && id.generation == generations_[id.index]) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (id.generation <= generations_[id.index]) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 발급자(게임 lane SlotArray)가 하나이고 generation이 단조 증가하므로, 살아 있는 행보다 새
    // generation이면 그 행의 해제 작업을 놓친 것이다(게시 실패) — 옛 행을 놓고 대체한다.
    if (alive_[id.index]) {
        Log::Warning(LogUiMaterial,
                     "UI material {Index}:{Generation} replaces generation {Old} whose release "
                     "never reached the render lane",
                     id.index, id.generation, generations_[id.index]);
        Release(UiMaterialId{id.index, generations_[id.index]});
    }

    UiMaterialRow& row = rows_[id.index];
    row.source = Move(source);
    row.artifact = nullptr;
    row.traits = material::MaterialShaderTraitsFixed{};
    row.state = material::MaterialRenderState{};
    row.bundleId = 0;
    row.constants.Clear();
    row.verdict = UiMaterialVerdict::Wait;
    row.reason = UiMaterialReason::NoContext;
    row.revision = 0;
    row.warnedReasons = 0;
    generations_[id.index] = id.generation;
    alive_[id.index] = true;
    ++liveCount_;
    // 텍스처 칸을 복사하지 못하면 행을 Skip(Failed)으로 남긴다(게임 lane은 id를 살아 있다고 안다
    // — 조용히 대체하지 않고 원인을 남긴다).
    if (auto copied = CopyTextures(row, textures); !copied) {
        row.textures.Clear();
        row.verdict = UiMaterialVerdict::Skip;
        row.reason = UiMaterialReason::Failed;
        ++row.revision;
        WarnOnce(id.index, UiMaterialReason::Failed, "texture slots could not be copied");
        return copied;
    }

    Evaluate(id.index);
    return Result<void>::Success();
}

Result<void> UiMaterialTable::Update(UiMaterialId id,
                                     Span<const material::MaterialParameterValue> values,
                                     Span<const UiMaterialTextureInput> textures) noexcept {
    if (!IsLive(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    UiMaterialRow& row = rows_[id.index];
    if (values.Size() != row.source.parameters.Size() ||
        textures.Size() < row.source.referencedTextureCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool texturesChanged = textures.Size() != row.textures.Size();
    for (usize index = 0; !texturesChanged && index < textures.Size(); ++index) {
        texturesChanged = !(textures[index] == row.textures[index]);
    }

    if (auto copied = CopyTextures(row, textures); !copied) {
        return copied;
    }

    (void)material::ApplyMaterialParameterValues(values, row.source.parameters.View());
    Evaluate(id.index, texturesChanged);
    return Result<void>::Success();
}

Result<void> UiMaterialTable::UpdateTextures(UiMaterialId id,
                                             Span<const UiMaterialTextureInput> textures) noexcept {
    if (!IsLive(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    UiMaterialRow& row = rows_[id.index];
    if (textures.Size() < row.source.referencedTextureCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool texturesChanged = textures.Size() != row.textures.Size();
    for (usize index = 0; !texturesChanged && index < textures.Size(); ++index) {
        texturesChanged = !(textures[index] == row.textures[index]);
    }

    if (auto copied = CopyTextures(row, textures); !copied) {
        return copied;
    }

    Evaluate(id.index, texturesChanged);
    return Result<void>::Success();
}

void UiMaterialTable::Clear() noexcept {
    for (uint32 index = 0; index < alive_.Size(); ++index) {
        if (alive_[index]) {
            Release(UiMaterialId{index, generations_[index]});
        }
    }

    // 새 발급자(새 LaneUiRenderer)가 generation 1부터 다시 쓴다.
    generations_.Clear();
    alive_.Clear();
    rows_.Clear();
    default_ = NoUiMaterial;
}

void UiMaterialTable::Release(UiMaterialId id) noexcept {
    if (!IsLive(id)) {
        return;
    }

    if (id == default_) {
        default_ = NoUiMaterial;
    }

    alive_[id.index] = false;
    UiMaterialRow& row = rows_[id.index];
    row.source = UiMaterialSource(*allocator_);
    row.artifact = nullptr;
    row.textures.Clear();
    row.constants.Clear();
    --liveCount_;
}

Result<void> UiMaterialTable::SetDefault(UiMaterialId id) noexcept {
    if (!id.IsNull() && !IsLive(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    default_ = id;
    return Result<void>::Success();
}

void UiMaterialTable::RefreshWaiting() noexcept {
    for (uint32 index = 0; index < alive_.Size(); ++index) {
        if (alive_[index] && rows_[index].verdict == UiMaterialVerdict::Wait) {
            Evaluate(index);
        }
    }
}

const UiMaterialRow* UiMaterialTable::Find(UiMaterialId id) const noexcept {
    return IsLive(id) ? &rows_[id.index] : nullptr;
}

bool UiMaterialTable::UsesBundle(uint64 bundleId) const noexcept {
    for (uint32 index = 0; index < alive_.Size(); ++index) {
        if (alive_[index] && rows_[index].artifact != nullptr &&
            rows_[index].bundleId == bundleId) {
            return true;
        }
    }

    return false;
}

bool UiMaterialTable::IsLive(UiMaterialId id) const noexcept {
    return !id.IsNull() && id.index < alive_.Size() && alive_[id.index] &&
           generations_[id.index] == id.generation;
}

Result<void> UiMaterialTable::CopyTextures(UiMaterialRow& row,
                                           Span<const UiMaterialTextureInput> textures) noexcept {
    if (auto reserved = row.textures.TryEnsureCapacity(textures.Size()); !reserved) {
        return reserved;
    }

    row.textures.Clear();
    (void)row.textures.TryAppend(textures);
    return Result<void>::Success();
}

void UiMaterialTable::WarnOnce(uint32 index, UiMaterialReason reason, const char* detail) noexcept {
    UiMaterialRow& row = rows_[index];
    if ((row.warnedReasons & ReasonBit(reason)) != 0) {
        return;
    }

    row.warnedReasons |= ReasonBit(reason);
    Log::Warning(LogUiMaterial,
                 "UI material {Index}:{Generation} cannot draw ({Reason}: {Detail}); it falls "
                 "back",
                 index, generations_[index], UiMaterialReasonName(reason), detail);
}

void UiMaterialTable::Evaluate(uint32 index, bool texturesChanged) noexcept {
    UiMaterialRow& row = rows_[index];
    const UiMaterialVerdict oldVerdict = row.verdict;
    const UiMaterialReason oldReason = row.reason;
    const material::MaterialRenderState oldState = row.state;
    // 상수가 바뀌었는지 보려고 옛 값을 잠시 둔다(작은 블록 — float4 몇 개).
    Array<float> oldConstants(*allocator_);
    const bool keptOld = static_cast<bool>(oldConstants.TryAppend(row.constants.View()));

    const auto set = [&](UiMaterialVerdict verdict, UiMaterialReason reason,
                         const char* detail) noexcept {
        row.verdict = verdict;
        row.reason = reason;
        if (verdict == UiMaterialVerdict::Skip && reason != UiMaterialReason::NoProjectSet) {
            WarnOnce(index, reason, detail);
        }

        const bool changed = texturesChanged || row.verdict != oldVerdict ||
                             row.reason != oldReason || !SameState(row.state, oldState) ||
                             !keptOld || !SameFloats(row.constants.View(), oldConstants.View());
        if (changed) {
            ++row.revision;
        }
    };

    row.artifact = nullptr;
    row.constants.Clear();
    if (!hasContext_) {
        set(UiMaterialVerdict::Wait, UiMaterialReason::NoContext, "");
        return;
    }

    const UiMaterialSource& source = row.source;
    // UI 머티리얼에는 subsurface·toon profile 표가 없다. UI 영역은 profile 모델에 닿지 않아 번역이
    // profile 칸을 내지 않으므로, profile 번호를 가리키는 artifact는 UI 머티리얼이 아니라 손상으로
    // 거부한다.
    if (!material::ValidateCookedMaterial(
            source.parameters.View(), source.artifacts.View(), source.formatArtifacts.View(),
            source.referencedTextureCount, source.parameterCollectionCount, 0,
            source.referencedSparseVolumeTextureCount, 0, 0, source.virtualTextureCount)) {
        set(UiMaterialVerdict::Skip, UiMaterialReason::Failed, "cooked material data is corrupt");
        return;
    }

    // (형식, 품질)이 같은 항목, 없으면 품질 None 항목이다(Renderer와 같은 공유 규칙).
    const material::MaterialFormatArtifact* chosen = material::SelectMaterialArtifact(
        source.formatArtifacts.View(), context_.format.FormatId(), context_.quality);
    if (chosen == nullptr) {
        set(UiMaterialVerdict::Skip, UiMaterialReason::Failed,
            "no artifact for the device shader format");
        return;
    }

    const material::MaterialArtifact& artifact = source.artifacts[chosen->artifact];
    usize consumed = 0;
    if (!material::ReadMaterialShaderTraitsFixed(artifact.traits.View(), row.traits, consumed) ||
        !material::MakeMaterialRenderState(artifact, row.state)) {
        set(UiMaterialVerdict::Skip, UiMaterialReason::Failed, "material traits are corrupt");
        return;
    }

    row.artifact = &artifact;
    row.bundleId = shader::MaterialShaderBundleId(artifact.shaderSetId);

    // 텍스처 slot마다 상태·크기다. 칸이 없거나(None) 대상 없는 slot은 기본 흰 텍스처라 상태에
    // 들지 않는다(Renderer null 참조와 같다 — 41.11절 4항).
    bool pending = false;
    const char* textureFailure = nullptr;
    extents_.Clear();
    if (!extents_.TryResize(artifact.textures.Size())) {
        set(UiMaterialVerdict::Skip, UiMaterialReason::Failed,
            "texture extent table could not grow");
        return;
    }

    for (usize slot = 0; slot < artifact.textures.Size(); ++slot) {
        extents_[slot] = material::MaterialTextureExtent{};
        // SVT slot의 번호는 텍스처 칸이 아니다(번호 공간이 따로 — MaterialSystem 6.14절 8항).
        if (artifact.textures[slot].kind == material::MaterialTextureKind::SparseVolumeTexture) {
            set(UiMaterialVerdict::Skip, UiMaterialReason::Failed,
                "a UI material cannot sample a sparse volume texture");
            return;
        }

        const uint32 reference =
            material::MaterialTextureReference(artifact, source.parameters.View(), slot);
        if (reference == material::NoMaterialReference) {
            continue;
        }

        // 쿠킹 참조 번호는 칸 수 검사(referencedTextureCount 이상)로 늘 있다. 그 밖은 런타임
        // 칸(b4)인데 넘기지 않은 칸이면 흰색으로 그리지 않고 실패다.
        if (reference >= row.textures.Size()) {
            textureFailure = "a runtime texture slot is missing";
            continue;
        }

        const UiMaterialTextureInput& input = row.textures[reference];
        if (input.kind == UiMaterialTextureKind::None) {
            continue;
        }

        if (input.kind == UiMaterialTextureKind::Missing) {
            textureFailure = "a texture was released or is unknown";
            continue;
        }

        // UI 텍스처는 2D뿐이다(41.11절 5항 8).
        if (artifact.textures[slot].kind != material::MaterialTextureKind::Texture2D) {
            textureFailure = "texture kind: a UI texture is 2D but the slot is not";
            continue;
        }

        const render::RenderResourceState state =
            context_.textureState != nullptr ? context_.textureState(context_.user, input.handle)
                                             : render::RenderResourceState::Ready;
        if (state == render::RenderResourceState::Failed ||
            state == render::RenderResourceState::Retired) {
            textureFailure = "a texture failed to load or was retired";
        }

        pending = pending || state == render::RenderResourceState::Pending;
        extents_[slot] = input.extent;
    }

    if (textureFailure != nullptr) {
        set(UiMaterialVerdict::Skip, UiMaterialReason::Failed, textureFailure);
        return;
    }

    // 상수는 렌더 lane에서 평가한다(결정적).
    if (!row.constants.TryResize(static_cast<usize>(artifact.floatVectors) * 4) ||
        !workspace_.Prepare(artifact.program.Size()) ||
        !material::EvaluateMaterialConstants(artifact,
                                             {source.parameters.View(), extents_.View(), {}, 0},
                                             workspace_, row.constants.View())) {
        row.constants.Clear();
        set(UiMaterialVerdict::Skip, UiMaterialReason::Failed,
            "material constants could not be evaluated");
        return;
    }

    bool hasCollections = true;
    for (uint32 slot = 0; slot < artifact.collections.Size(); ++slot) {
        hasCollections = hasCollections && UiMaterialCollectionAt(row, slot) != nullptr;
    }

    if (!hasCollections) {
        set(UiMaterialVerdict::Skip, UiMaterialReason::Collections,
            "a parameter collection is missing or its layout changed after the material was "
            "cooked");
    } else if (!UiMaterialPassShouldCompile(artifact.traits.View(), shader::NoVertexInputType, 0,
                                            context_.format)) {
        set(UiMaterialVerdict::Skip, UiMaterialReason::Unsupported,
            "not a user interface material for this shader format");
    } else if (!context_.hasProjectSet) {
        set(UiMaterialVerdict::Skip, UiMaterialReason::NoProjectSet, "");
    } else if (context_.bundleComplete == nullptr ||
               !context_.bundleComplete(context_.user, row.bundleId)) {
        set(UiMaterialVerdict::Skip, UiMaterialReason::Incomplete,
            "the project shader set has no UI material pass for it");
    } else if (pending) {
        set(UiMaterialVerdict::Wait, UiMaterialReason::PendingTexture, "");
    } else {
        set(UiMaterialVerdict::Draw, UiMaterialReason::None, "");
    }
}

} // namespace rocks::ui
