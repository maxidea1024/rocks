#include <Renderer/RenderMaterialTable.h>

#include <Core/Diagnostics/Log.h>
#include <MaterialRuntime/MaterialArtifactSelection.h>
#include <MaterialRuntime/MaterialConstantInputs.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Renderer/RendererLog.h>
#include <ShaderCore/ShaderLibrary.h>

namespace rocks::render {

namespace {

bool SameState(const material::MaterialRenderState& left,
               const material::MaterialRenderState& right) noexcept {
    return left.domain == right.domain && left.blendMode == right.blendMode &&
           left.twoSided == right.twoSided && left.shadingModels == right.shadingModels &&
           left.usesOpacityMask == right.usesOpacityMask && left.usesWpo == right.usesWpo &&
           left.usesPdo == right.usesPdo && left.castsShadow == right.castsShadow &&
           left.engineDefaultMaterial == right.engineDefaultMaterial &&
           left.floatVectors == right.floatVectors && left.textureSlots == right.textureSlots;
}

bool SameFloats(Span<const float> left, Span<const float> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        // 비트 비교다(NaN도 같은 비트면 같다 — 결정적 평가).
        if (platform::BitCast<uint32>(left[index]) != platform::BitCast<uint32>(right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

const char* RenderMaterialReasonName(RenderMaterialReason reason) noexcept {
    switch (reason) {
    case RenderMaterialReason::None:
        return "None";
    case RenderMaterialReason::Unsupported:
        return "Unsupported";
    case RenderMaterialReason::Collections:
        return "Collections";
    case RenderMaterialReason::Incomplete:
        return "Incomplete";
    case RenderMaterialReason::Failed:
        return "Failed";
    case RenderMaterialReason::PendingTexture:
        return "PendingTexture";
    case RenderMaterialReason::NoContext:
        return "NoContext";
    case RenderMaterialReason::NoMaterial:
        return "NoMaterial";
    case RenderMaterialReason::NotSurfaceDomain:
        return "NotSurfaceDomain";
    }

    return "Unknown";
}

SectionMaterialChoice ChooseSectionMaterial(const RenderMaterial* own,
                                            const RenderMaterial* engineDefault,
                                            bool hasContext) noexcept {
    // 메시는 Surface 영역 머티리얼만 그린다(30.5절 개정 133 — 아니면 Skip처럼 대체).
    if (own != nullptr && own->traits.domain != MaterialDomain::Surface) {
        own = nullptr;
    }

    if (own != nullptr && own->verdict == RenderMaterialVerdict::Draw) {
        return SectionMaterialChoice::Own;
    }

    if (own != nullptr && own->verdict == RenderMaterialVerdict::Wait) {
        return SectionMaterialChoice::Wait;
    }

    if (engineDefault != nullptr && engineDefault->verdict == RenderMaterialVerdict::Draw) {
        return SectionMaterialChoice::EngineDefault;
    }

    if (engineDefault != nullptr && engineDefault->verdict == RenderMaterialVerdict::Wait) {
        return SectionMaterialChoice::Wait;
    }

    return hasContext ? SectionMaterialChoice::MissingDefault : SectionMaterialChoice::Wait;
}

const char* SectionMaterialChoiceName(SectionMaterialChoice choice) noexcept {
    switch (choice) {
    case SectionMaterialChoice::Own:
        return "Own";
    case SectionMaterialChoice::EngineDefault:
        return "EngineDefault";
    case SectionMaterialChoice::Wait:
        return "Wait";
    case SectionMaterialChoice::MissingDefault:
        return "MissingDefault";
    }

    return "Unknown";
}

RenderMaterialTable::RenderMaterialTable(Allocator& allocator) noexcept
    : allocator_(&allocator), generations_(allocator), alive_(allocator), users_(allocator),
      materials_(allocator), changed_(allocator), extents_(allocator), workspace_(allocator) {
}

void RenderMaterialTable::SetContext(const RendererMaterialContext* context) noexcept {
    hasContext_ = context != nullptr;
    context_ = context != nullptr ? *context : RendererMaterialContext{};
    // 문맥 유무는 머티리얼 없는 section의 판정(Wait·MissingDefault)도 바꾼다 — 장면이 모든 행을
    // 다시 만든다(23.6절).
    contextChanged_ = true;
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        if (alive_[row]) {
            Evaluate(row);
        }
    }
}

Result<void> RenderMaterialTable::Reserve(Span<const RenderMaterialAdd> adds) noexcept {
    usize rows = alive_.Size();
    for (const RenderMaterialAdd& add : adds) {
        if (!add.id.IsNull() && add.id.slot.index < RenderIdIndexLimit &&
            add.id.slot.index >= rows) {
            rows = static_cast<usize>(add.id.slot.index) + 1;
        }
    }

    if (auto reserved = generations_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = alive_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = users_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = materials_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    // 추가마다 바뀐 목록에 한 번 들어간다(판정은 추가 안에서 한 번만 넣는다).
    if (auto reserved = changed_.TryEnsureCapacity(changed_.Size() + adds.Size()); !reserved) {
        return reserved;
    }

    while (alive_.Size() < rows) {
        (void)generations_.TryPushBack(0);
        (void)alive_.TryPushBack(false);
        (void)users_.TryPushBack(0);
        (void)materials_.TryEmplaceBack(*allocator_);
    }

    return Result<void>::Success();
}

Result<void> RenderMaterialTable::Add(RenderMaterialId id,
                                      const RenderMaterialDesc& desc) noexcept {
    if (id.IsNull() || id.slot.index >= RenderIdIndexLimit ||
        desc.textures.Size() != desc.referencedTextureCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 렌더러는 packet 전체를 먼저 Reserve한다. 따로 부른 Add는 여기서 행을 늘린다.
    if (id.slot.index >= alive_.Size()) {
        const RenderMaterialAdd one{id, desc};
        if (auto reserved = Reserve(Span<const RenderMaterialAdd>(&one, 1)); !reserved) {
            return reserved;
        }
    }

    const uint32 row = id.slot.index;
    if (alive_[row]) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (id.slot.generation <= generations_[row]) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (auto reserved = changed_.TryEnsureCapacity(changed_.Size() + 1); !reserved) {
        return reserved;
    }

    RenderMaterial& material = materials_[row];
    if (auto copied = CopyTextures(material, desc.textures); !copied) {
        return copied;
    }

    material.parameters = desc.parameters;
    material.artifacts = desc.artifacts;
    material.formatArtifacts = desc.formatArtifacts;
    material.referencedTextureCount = desc.referencedTextureCount;
    material.parameterCollectionCount = desc.parameterCollectionCount;
    material.artifact = nullptr;
    material.state = material::MaterialRenderState{};
    material.traits = material::MaterialShaderTraitsFixed{};
    material.bundleId = 0;
    material.constants.Clear();
    material.verdict = RenderMaterialVerdict::Wait;
    material.reason = RenderMaterialReason::NoContext;
    material.revision = 0;
    generations_[row] = id.slot.generation;
    alive_[row] = true;
    users_[row] = 0;
    ++liveCount_;
    Evaluate(row);
    // 추가는 판정이 처음 상태(Wait·NoContext)와 같아도 바뀐 목록에 넣는다(장면이 처음 판정을
    // 받는다).
    bool listed = false;
    for (const RenderMaterialId changed : changed_) {
        listed = listed || changed == id;
    }

    if (!listed) {
        (void)changed_.TryPushBack(id);
    }

    return Result<void>::Success();
}

Result<void> RenderMaterialTable::Update(const RenderMaterialUpdate& update) noexcept {
    if (!IsLive(update.id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    RenderMaterial& material = materials_[update.id.slot.index];
    if (update.textures.Size() != material.referencedTextureCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = changed_.TryEnsureCapacity(changed_.Size() + 1); !reserved) {
        return reserved;
    }

    // 텍스처를 바꾸면 판정·상수가 같아도 revision을 올린다(렌더러 GPU 자원이 revision으로 다시
    // 만든다 — 올리지 않으면 옛 텍스처를 계속 묶는다).
    bool texturesChanged = false;
    for (usize index = 0; index < update.textures.Size(); ++index) {
        texturesChanged = texturesChanged || !(material.textures[index] == update.textures[index]);
    }

    if (auto copied = CopyTextures(material, update.textures); !copied) {
        return copied;
    }

    material.parameters = update.parameters;
    Evaluate(update.id.slot.index, texturesChanged);
    return Result<void>::Success();
}

Result<void> RenderMaterialTable::Remove(RenderMaterialId id) noexcept {
    if (!IsLive(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const uint32 row = id.slot.index;
    if (users_[row] != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    alive_[row] = false;
    RenderMaterial& material = materials_[row];
    material.parameters = {};
    material.artifacts = {};
    material.formatArtifacts = {};
    material.artifact = nullptr;
    material.textures.Clear();
    material.constants.Clear();
    --liveCount_;
    return Result<void>::Success();
}

void RenderMaterialTable::RefreshWaiting() noexcept {
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        if (alive_[row] && materials_[row].verdict == RenderMaterialVerdict::Wait) {
            Evaluate(row);
        }
    }
}

const RenderMaterial* RenderMaterialTable::Find(RenderMaterialId id) const noexcept {
    return IsLive(id) ? &materials_[id.slot.index] : nullptr;
}

Result<void> RenderMaterialTable::SetEngineDefault(RenderMaterialId id) noexcept {
    if (!IsLive(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (id == engineDefault_) {
        return Result<void>::Success();
    }

    if (auto reserved = changed_.TryEnsureCapacity(changed_.Size() + 1); !reserved) {
        return reserved;
    }

    AddUser(id);
    if (!engineDefault_.IsNull()) {
        RemoveUser(engineDefault_);
    }

    engineDefault_ = id;
    bool listed = false;
    for (const RenderMaterialId changed : changed_) {
        listed = listed || changed == id;
    }

    if (!listed) {
        (void)changed_.TryPushBack(id);
    }

    return Result<void>::Success();
}

void RenderMaterialTable::AddUser(RenderMaterialId id) noexcept {
    if (!IsLive(id)) {
        platform::Fatal("RenderMaterialTable::AddUser on a material that is not live");
    }

    ++users_[id.slot.index];
}

void RenderMaterialTable::RemoveUser(RenderMaterialId id) noexcept {
    if (!IsLive(id) || users_[id.slot.index] == 0) {
        platform::Fatal("RenderMaterialTable::RemoveUser without a matching AddUser");
    }

    --users_[id.slot.index];
}

uint32 RenderMaterialTable::UserCount(RenderMaterialId id) const noexcept {
    return IsLive(id) ? users_[id.slot.index] : 0;
}

bool RenderMaterialTable::IsLive(RenderMaterialId id) const noexcept {
    return !id.IsNull() && id.slot.index < alive_.Size() && alive_[id.slot.index] &&
           generations_[id.slot.index] == id.slot.generation;
}

Result<void> RenderMaterialTable::CopyTextures(RenderMaterial& material,
                                               Span<const RenderTextureRef> textures) noexcept {
    if (auto reserved = material.textures.TryEnsureCapacity(textures.Size()); !reserved) {
        return reserved;
    }

    material.textures.Clear();
    (void)material.textures.TryAppend(textures);
    return Result<void>::Success();
}

void RenderMaterialTable::SetVerdict(uint32 row, RenderMaterialVerdict verdict,
                                     RenderMaterialReason reason) noexcept {
    RenderMaterial& material = materials_[row];
    material.verdict = verdict;
    material.reason = reason;
}

void RenderMaterialTable::Evaluate(uint32 row, bool texturesChanged) noexcept {
    RenderMaterial& material = materials_[row];
    const RenderMaterialVerdict oldVerdict = material.verdict;
    const RenderMaterialReason oldReason = material.reason;
    const material::MaterialRenderState oldState = material.state;
    const RenderMaterialId id{SlotHandle{row, generations_[row]}};
    // 상수가 바뀌었는지 보려고 옛 값을 잠시 둔다(작은 블록 — float4 몇 개).
    Array<float> oldConstants(*allocator_);
    const bool keptOld = static_cast<bool>(oldConstants.TryAppend(material.constants.View()));

    const auto finish = [&]() noexcept {
        const bool changed = texturesChanged || material.verdict != oldVerdict ||
                             material.reason != oldReason || !SameState(material.state, oldState) ||
                             !keptOld ||
                             !SameFloats(material.constants.View(), oldConstants.View());
        if (!changed) {
            return;
        }

        ++material.revision;
        bool listed = false;
        for (const RenderMaterialId entry : changed_) {
            listed = listed || entry == id;
        }

        // 바뀐 목록 용량이 없으면(할당 실패) 놓치지 않도록 크게 알린다 — 장면 항목이 옛 판정을
        // 쓴다.
        if (!listed && !changed_.TryPushBack(id)) {
            Log::Error(LogRenderer,
                       "Render material {Index}:{Generation} changed but the change list could not "
                       "grow; scene draw items keep the old verdict until the next change",
                       row, generations_[row]);
        }
    };

    material.artifact = nullptr;
    material.constants.Clear();
    if (!hasContext_) {
        SetVerdict(row, RenderMaterialVerdict::Wait, RenderMaterialReason::NoContext);
        finish();
        return;
    }

    const auto fail = [&](const char* reason) noexcept {
        if (oldReason != RenderMaterialReason::Failed) {
            Log::Error(LogRenderer, "Render material {Index}:{Generation} failed: {Reason}", row,
                       generations_[row], reason);
        }

        SetVerdict(row, RenderMaterialVerdict::Skip, RenderMaterialReason::Failed);
        finish();
    };

    // 쿠킹 데이터 전체를 한 번 검증한다(머티리얼 EC4c — 번호 필드를 믿기 전에).
    // TODO(RS9b1b): profile 표 크기는 머티리얼 렌더 desc가 준다(그 전에는 profile 번호를 가리키는
    // artifact가 손상으로 실패한다 — 기본 profile만 통과).
    if (!material::ValidateCookedMaterial(material.parameters, material.artifacts,
                                          material.formatArtifacts, material.referencedTextureCount,
                                          material.parameterCollectionCount, 0)) {
        fail("cooked material data is corrupt (ValidateCookedMaterial)");
        return;
    }

    // (형식, 품질)이 같은 항목, 없으면 품질 None 항목이다(UI 렌더러와 같은 공유 규칙).
    const material::MaterialFormatArtifact* chosen = material::SelectMaterialArtifact(
        material.formatArtifacts, context_.format.FormatId(), context_.quality);

    if (chosen == nullptr) {
        fail("the material has no artifact for the device shader format");
        return;
    }

    const material::MaterialArtifact& artifact = material.artifacts[chosen->artifact];
    usize consumed = 0;
    if (!material::ReadMaterialShaderTraitsFixed(artifact.traits.View(), material.traits,
                                                 consumed) ||
        !material::MakeMaterialRenderState(artifact, material.state)) {
        fail("material traits are corrupt");
        return;
    }

    material.artifact = &artifact;
    material.bundleId = shader::MaterialShaderBundleId(artifact.shaderSetId);

    // 텍스처 slot마다 상태·크기다. 대상이 없는 slot(NoMaterialReference·null ref)은 렌더러가 기본
    // 텍스처를 묶는다(MaterialTextureReference 계약) — 상태에 들지 않는다.
    bool pending = false;
    bool failed = false;
    extents_.Clear();
    if (!extents_.TryResize(artifact.textures.Size())) {
        fail("texture extent table could not grow");
        return;
    }

    for (usize slot = 0; slot < artifact.textures.Size(); ++slot) {
        extents_[slot] = material::MaterialTextureExtent{};
        const uint32 reference =
            material::MaterialTextureReference(artifact, material.parameters, slot);
        if (reference == material::NoMaterialReference || reference >= material.textures.Size() ||
            material.textures[reference].IsNull()) {
            continue;
        }

        const RenderTextureRef texture = material.textures[reference];
        const RenderResourceState state = context_.textureState != nullptr
                                              ? context_.textureState(context_.user, texture)
                                              : RenderResourceState::Ready;
        failed =
            failed || state == RenderResourceState::Failed || state == RenderResourceState::Retired;
        pending = pending || state == RenderResourceState::Pending;
        if (context_.textureExtent != nullptr) {
            extents_[slot] = context_.textureExtent(context_.user, texture);
        }
    }

    if (failed) {
        fail("a material texture failed to load");
        return;
    }

    // 상수는 렌더 lane에서 평가한다(결정적 — 결정 RB1).
    if (!material.constants.TryResize(static_cast<usize>(artifact.floatVectors) * 4) ||
        !workspace_.Prepare(artifact.program.Size()) ||
        !material::EvaluateMaterialConstants(artifact,
                                             {material.parameters, extents_.View(), {}, 0},
                                             workspace_, material.constants.View())) {
        material.constants.Clear();
        fail("material constants could not be evaluated");
        return;
    }

    if (artifact.collections.Size() != 0) {
        SetVerdict(row, RenderMaterialVerdict::Skip, RenderMaterialReason::Collections);
    } else if (!RendererSupportsMaterial(material.traits, context_.format)) {
        SetVerdict(row, RenderMaterialVerdict::Skip, RenderMaterialReason::Unsupported);
    } else if (context_.bundleState == nullptr ||
               context_.bundleState(context_.user, material.bundleId, material.traits) !=
                   MaterialBundleState::Complete) {
        SetVerdict(row, RenderMaterialVerdict::Skip, RenderMaterialReason::Incomplete);
    } else if (pending) {
        SetVerdict(row, RenderMaterialVerdict::Wait, RenderMaterialReason::PendingTexture);
    } else {
        SetVerdict(row, RenderMaterialVerdict::Draw, RenderMaterialReason::None);
    }

    finish();
}

} // namespace rocks::render
