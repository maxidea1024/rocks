#include <Renderer/RenderMaterialTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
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
#include <Renderer/RenderSparseVolumeTextureTable.h>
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

bool SamePostProcess(const material::MaterialPostProcessTraits& left,
                     const material::MaterialPostProcessTraits& right) noexcept {
    return left.location == right.location && left.priority == right.priority &&
           left.blendable == right.blendable && left.outputAlpha == right.outputAlpha &&
           left.userSceneTexture == right.userSceneTexture &&
           left.userTextureDivisorX == right.userTextureDivisorX &&
           left.userTextureDivisorY == right.userTextureDivisorY &&
           left.resolutionRelativeToInput == right.resolutionRelativeToInput &&
           left.disablePreExposureScale == right.disablePreExposureScale &&
           left.stencilTest == right.stencilTest && left.stencilCompare == right.stencilCompare &&
           left.stencilRef == right.stencilRef;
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

// profiles·override가 모두 table에 살아 있는가다(빈 표와 null override는 참, table이 null이면 빈
// 것만 참이다). Table과 Id는 subsurface profile이나 toon profile의 짝이다.
template <typename Table, typename Id>
bool ProfilesLive(const Table* table, Span<const Id> profiles, Id override) noexcept {
    if (profiles.IsEmpty() && override.IsNull()) {
        return true;
    }

    if (table == nullptr || (!override.IsNull() && !table->Contains(override))) {
        return false;
    }

    for (const Id profile : profiles) {
        if (!table->Contains(profile)) {
            return false;
        }
    }

    return true;
}

// 머티리얼의 profile 표와 override를 바꾸고 사용자 수를 옮긴다(ProfilesLive와 current의 용량
// 전제).
template <typename Table, typename Id>
void ReplaceProfiles(Table* table, Span<const Id> profiles, Id override, Array<Id>& current,
                     Id& currentOverride) noexcept {
    // 새 것을 먼저 잡고 옛 것을 놓는다(같은 profile이 0이 되는 순간이 없다).
    for (const Id profile : profiles) {
        table->AddUser(profile);
    }

    if (!override.IsNull()) {
        table->AddUser(override);
    }

    for (const Id profile : current) {
        table->RemoveUser(profile);
    }

    if (!currentOverride.IsNull()) {
        table->RemoveUser(currentOverride);
    }

    current.Clear();
    (void)current.TryAppend(profiles);
    currentOverride = override;
}

// profile 칸마다의 표 행이다. override가 있으면 모든 칸이 그 행이다. ProfilesLive가 Add·Update에서
// 보았고 사용자 수가 제거를 막으므로 모두 살아 있다. 오류: 할당 실패.
template <typename Table, typename Id>
Result<void> FillRowsOf(const Table* table, Span<const Id> profiles, Id override,
                        Array<uint32>& out) noexcept {
    if (auto sized = out.TryResize(profiles.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < profiles.Size(); ++index) {
        out[index] = table->RowOf(override.IsNull() ? profiles[index] : override);
    }

    return Result<void>::Success();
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
    case RenderMaterialReason::Compiling:
        return "Compiling";
    case RenderMaterialReason::CompileFailed:
        return "CompileFailed";
    }

    return "Unknown";
}

SectionMaterialChoice ChooseSectionMaterial(const RenderMaterial* own,
                                            const RenderMaterial* engineDefault,
                                            bool hasContext) noexcept {
    // 메시는 Surface 영역 머티리얼만 그린다(30.5절 개정 133 — 아니면 Skip처럼 대체). Volume 영역은
    // 볼륨 안개 voxel화로 그린다(40.5i절 VF5 — 대체하지 않는다).
    if (own != nullptr && own->traits.domain != MaterialDomain::Surface &&
        own->traits.domain != MaterialDomain::Volume) {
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
    : allocator_(&allocator), profileRows_(allocator), toonProfileRows_(allocator),
      specularProfileRows_(allocator), generations_(allocator), alive_(allocator),
      users_(allocator), materials_(allocator), changed_(allocator), extents_(allocator),
      workspace_(allocator) {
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
    if (id.IsNull() || id.slot.index >= RenderIdIndexLimit) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckDesc(desc); !checked) {
        return checked;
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

    // 죽은 행은 잡은 profile이 없다(Remove가 놓았다).
    RenderMaterial& material = materials_[row];
    if (auto stored = StoreDesc(material, desc); !stored) {
        return stored;
    }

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

Result<void> RenderMaterialTable::Replace(RenderMaterialId id,
                                          const RenderMaterialDesc& desc) noexcept {
    if (!IsLive(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (auto checked = CheckDesc(desc); !checked) {
        return checked;
    }

    if (auto reserved = changed_.TryEnsureCapacity(changed_.Size() + 1); !reserved) {
        return reserved;
    }

    const uint32 row = id.slot.index;
    if (auto stored = StoreDesc(materials_[row], desc); !stored) {
        return stored;
    }

    Evaluate(row, true);
    return Result<void>::Success();
}

void RenderMaterialTable::DropContent(RenderMaterialId id) noexcept {
    if (!IsLive(id)) {
        return;
    }

    // 빈 데이터는 검증에 실패하므로 판정이 Failed가 된다(section은 엔진 기본 머티리얼로 그린다).
    RenderMaterial& material = materials_[id.slot.index];
    material.parameters = {};
    material.artifacts = {};
    material.formatArtifacts = {};
    material.textures.Clear();
    material.textureExtents.Clear();
    material.referencedTextureCount = 0;
    Evaluate(id.slot.index, true);
}

Result<void> RenderMaterialTable::Update(const RenderMaterialUpdate& update) noexcept {
    if (!IsLive(update.id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    RenderMaterial& material = materials_[update.id.slot.index];
    if (update.textures.Size() != material.referencedTextureCount ||
        update.textureExtents.Size() != update.textures.Size() ||
        update.subsurfaceProfiles.Size() != material.subsurfaceProfileCount ||
        update.toonProfiles.Size() != material.toonProfileCount ||
        update.specularProfiles.Size() != material.specularProfileCount ||
        update.sparseVolumeTextures.Size() != material.referencedSparseVolumeTextureCount ||
        !math::IsFinite(update.maxWorldPositionOffset) || update.maxWorldPositionOffset < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!ProfilesLive(profiles_, update.subsurfaceProfiles, update.subsurfaceProfileOverride) ||
        !ProfilesLive(toonProfiles_, update.toonProfiles, update.toonProfileOverride) ||
        !ProfilesLive(specularProfiles_, update.specularProfiles, update.specularProfileOverride) ||
        !SparseVolumeTexturesLive(update.sparseVolumeTextures)) {
        return Result<void>::Failure(ErrorCode::NotFound);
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

    // SVT 교체도 텍스처처럼 revision을 올린다(GPU 행의 SVT id가 바뀐다). 수가 같으므로 용량은
    // 있다(추가 때 잡았다).
    for (usize index = 0; index < update.sparseVolumeTextures.Size(); ++index) {
        texturesChanged = texturesChanged || !(material.sparseVolumeTextures[index] ==
                                               update.sparseVolumeTextures[index]);
    }

    // 후처리 속성도 revision을 올린다(그리는 자리와 상태가 바뀐다).
    if (auto replaced = ReplacePostProcess(material, update.postProcess,
                                           update.userSceneTextureOverrides, texturesChanged);
        !replaced) {
        return replaced;
    }

    texturesChanged =
        texturesChanged || !(material.sceneColorTextureName == update.sceneColorTextureName);
    material.sceneColorTextureName = update.sceneColorTextureName;
    // 변위 한도는 행의 bounds와 GPU Scene 항목을 바꾸므로 바뀐 머티리얼로 센다.
    texturesChanged =
        texturesChanged || material.maxWorldPositionOffset != update.maxWorldPositionOffset;
    material.maxWorldPositionOffset = update.maxWorldPositionOffset;

    if (auto copied = CopyTextures(material, update.textures, update.textureExtents); !copied) {
        return copied;
    }

    // profile 수는 추가 때와 같아서 용량이 있다.
    ReplaceProfiles(profiles_, update.subsurfaceProfiles, update.subsurfaceProfileOverride,
                    material.subsurfaceProfiles, material.subsurfaceProfileOverride);
    ReplaceProfiles(toonProfiles_, update.toonProfiles, update.toonProfileOverride,
                    material.toonProfiles, material.toonProfileOverride);
    ReplaceProfiles(specularProfiles_, update.specularProfiles, update.specularProfileOverride,
                    material.specularProfiles, material.specularProfileOverride);
    for (usize index = 0; index < update.sparseVolumeTextures.Size(); ++index) {
        material.sparseVolumeTextures[index] = update.sparseVolumeTextures[index];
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

    RenderMaterial& material = materials_[row];
    // 잡은 profile 사용자를 놓는다.
    ReplaceProfiles(profiles_, Span<const RenderSubsurfaceProfileId>(), RenderSubsurfaceProfileId{},
                    material.subsurfaceProfiles, material.subsurfaceProfileOverride);
    ReplaceProfiles(toonProfiles_, Span<const RenderToonProfileId>(), RenderToonProfileId{},
                    material.toonProfiles, material.toonProfileOverride);
    ReplaceProfiles(specularProfiles_, Span<const RenderSpecularProfileId>(),
                    RenderSpecularProfileId{}, material.specularProfiles,
                    material.specularProfileOverride);
    material.subsurfaceProfileCount = 0;
    material.toonProfileCount = 0;
    material.specularProfileCount = 0;
    alive_[row] = false;
    material.parameters = {};
    material.artifacts = {};
    material.formatArtifacts = {};
    material.artifact = nullptr;
    material.textures.Clear();
    material.textureExtents.Clear();
    material.sparseVolumeTextures.Clear();
    material.referencedSparseVolumeTextureCount = 0;
    material.hasPostProcess = false;
    material.postProcess = material::MaterialPostProcessTraits{};
    material.userSceneTextureOverrides.Clear();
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

void RenderMaterialTable::ReleaseEngineDefault() noexcept {
    if (engineDefault_.IsNull()) {
        return;
    }

    RemoveUser(engineDefault_);
    engineDefault_ = RenderMaterialId{};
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

Result<void> RenderMaterialTable::CheckDesc(const RenderMaterialDesc& desc) const noexcept {
    if (desc.textures.Size() != desc.referencedTextureCount ||
        desc.textureExtents.Size() != desc.textures.Size() ||
        desc.subsurfaceProfiles.Size() != desc.subsurfaceProfileCount ||
        desc.toonProfiles.Size() != desc.toonProfileCount ||
        desc.specularProfiles.Size() != desc.specularProfileCount ||
        desc.sparseVolumeTextures.Size() != desc.referencedSparseVolumeTextureCount ||
        !math::IsFinite(desc.maxWorldPositionOffset) || desc.maxWorldPositionOffset < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!ProfilesLive(profiles_, desc.subsurfaceProfiles, desc.subsurfaceProfileOverride) ||
        !ProfilesLive(toonProfiles_, desc.toonProfiles, desc.toonProfileOverride) ||
        !ProfilesLive(specularProfiles_, desc.specularProfiles, desc.specularProfileOverride) ||
        !SparseVolumeTexturesLive(desc.sparseVolumeTextures)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return Result<void>::Success();
}

Result<void> RenderMaterialTable::StoreDesc(RenderMaterial& material,
                                            const RenderMaterialDesc& desc) noexcept {
    // 용량을 모두 잡은 뒤에 바꾼다(실패하면 머티리얼은 그대로 — 아래는 할당하지 않는다).
    if (auto reserved =
            material.subsurfaceProfiles.TryEnsureCapacity(desc.subsurfaceProfiles.Size());
        !reserved) {
        return reserved;
    }

    if (auto reserved = material.toonProfiles.TryEnsureCapacity(desc.toonProfiles.Size());
        !reserved) {
        return reserved;
    }

    if (auto reserved = material.specularProfiles.TryEnsureCapacity(desc.specularProfiles.Size());
        !reserved) {
        return reserved;
    }

    if (auto reserved =
            material.sparseVolumeTextures.TryEnsureCapacity(desc.sparseVolumeTextures.Size());
        !reserved) {
        return reserved;
    }

    if (auto reserved = material.userSceneTextureOverrides.TryEnsureCapacity(
            desc.userSceneTextureOverrides.Size());
        !reserved) {
        return reserved;
    }

    if (auto copied = CopyTextures(material, desc.textures, desc.textureExtents); !copied) {
        return copied;
    }

    // 부르는 쪽이 늘 revision을 올리므로 바뀌었는지는 쓰지 않는다.
    bool postProcessChanged = false;
    (void)ReplacePostProcess(material, desc.postProcess, desc.userSceneTextureOverrides,
                             postProcessChanged);
    material.sceneColorTextureName = desc.sceneColorTextureName;
    material.maxWorldPositionOffset = desc.maxWorldPositionOffset;
    material.sparseVolumeTextures.Clear();
    (void)material.sparseVolumeTextures.TryAppend(desc.sparseVolumeTextures);
    material.referencedSparseVolumeTextureCount = desc.referencedSparseVolumeTextureCount;
    ReplaceProfiles(profiles_, desc.subsurfaceProfiles, desc.subsurfaceProfileOverride,
                    material.subsurfaceProfiles, material.subsurfaceProfileOverride);
    ReplaceProfiles(toonProfiles_, desc.toonProfiles, desc.toonProfileOverride,
                    material.toonProfiles, material.toonProfileOverride);
    ReplaceProfiles(specularProfiles_, desc.specularProfiles, desc.specularProfileOverride,
                    material.specularProfiles, material.specularProfileOverride);
    material.subsurfaceProfileCount = desc.subsurfaceProfileCount;
    material.toonProfileCount = desc.toonProfileCount;
    material.specularProfileCount = desc.specularProfileCount;
    material.parameters = desc.parameters;
    material.artifacts = desc.artifacts;
    material.formatArtifacts = desc.formatArtifacts;
    material.referencedTextureCount = desc.referencedTextureCount;
    material.parameterCollectionCount = desc.parameterCollectionCount;
    return Result<void>::Success();
}

Result<void> RenderMaterialTable::CopyTextures(RenderMaterial& material,
                                               Span<const RenderTextureRef> textures,
                                               Span<const RenderTextureExtent> extents) noexcept {
    if (auto reserved = material.textures.TryEnsureCapacity(textures.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = material.textureExtents.TryEnsureCapacity(extents.Size()); !reserved) {
        return reserved;
    }

    material.textures.Clear();
    (void)material.textures.TryAppend(textures);
    material.textureExtents.Clear();
    (void)material.textureExtents.TryAppend(extents);
    return Result<void>::Success();
}

Result<void> RenderMaterialTable::ReplacePostProcess(
    RenderMaterial& material, const material::MaterialPostProcessTraits* postProcess,
    Span<const RenderUserSceneTextureOverride> overrides, bool& changed) noexcept {
    if (auto reserved = material.userSceneTextureOverrides.TryEnsureCapacity(overrides.Size());
        !reserved) {
        return reserved;
    }

    const material::MaterialPostProcessTraits value =
        postProcess != nullptr ? *postProcess : material::MaterialPostProcessTraits{};
    changed = changed || material.hasPostProcess != (postProcess != nullptr) ||
              !SamePostProcess(material.postProcess, value) ||
              material.userSceneTextureOverrides.Size() != overrides.Size();
    for (usize index = 0; !changed && index < overrides.Size(); ++index) {
        changed = !(material.userSceneTextureOverrides[index] == overrides[index]);
    }

    material.hasPostProcess = postProcess != nullptr;
    material.postProcess = value;
    material.userSceneTextureOverrides.Clear();
    (void)material.userSceneTextureOverrides.TryAppend(overrides);
    return Result<void>::Success();
}

bool RenderMaterialTable::SparseVolumeTexturesLive(
    Span<const RenderSparseVolumeTextureId> ids) const noexcept {
    for (const RenderSparseVolumeTextureId id : ids) {
        if (!id.IsNull() &&
            (sparseVolumeTextureTable_ == nullptr || !sparseVolumeTextureTable_->IsKnown(id))) {
            return false;
        }
    }

    return true;
}

void RenderMaterialTable::SetVerdict(uint32 row, RenderMaterialVerdict verdict,
                                     RenderMaterialReason reason) noexcept {
    RenderMaterial& material = materials_[row];
    material.verdict = verdict;
    material.reason = reason;
}

material::MaterialTextureExtent
RenderMaterialTable::TextureExtentOf(const RenderMaterial& material,
                                     const material::MaterialArtifact& artifact,
                                     usize slot) const noexcept {
    const uint32 reference =
        material::MaterialTextureReference(artifact, material.parameters, slot);
    // SVT slot의 크기는 SVT 가상 해상도다.
    if (artifact.textures[slot].kind == material::MaterialTextureKind::SparseVolumeTexture) {
        const RenderSparseVolumeTexture* svt =
            sparseVolumeTextureTable_ != nullptr &&
                    reference < material.sparseVolumeTextures.Size() &&
                    !material.sparseVolumeTextures[reference].IsNull()
                ? sparseVolumeTextureTable_->Find(material.sparseVolumeTextures[reference])
                : nullptr;
        return svt != nullptr
                   ? material::MaterialTextureExtent{static_cast<uint32>(svt->volumeResolution.x),
                                                     static_cast<uint32>(svt->volumeResolution.y),
                                                     static_cast<uint32>(svt->volumeResolution.z)}
                   : material::MaterialTextureExtent{};
    }

    if (reference == material::NoMaterialReference || reference >= material.textures.Size() ||
        material.textures[reference].IsNull()) {
        return material::MaterialTextureExtent{};
    }

    const RenderTextureExtent& extent = material.textureExtents[reference];
    return material::MaterialTextureExtent{extent.x, extent.y, extent.z};
}

Result<uint32> RenderMaterialTable::FillProfileRows(const RenderMaterial& material) noexcept {
    // profile 행이다(32.6.5절 — UE Material.cpp:473–505, MaterialInstance.cpp:301–337): override가
    // 있으면 모든 칸과 subsurface 기본이 override 행, 아니면 칸마다 그 profile 행이고 기본은 기본
    // 행(쿠킹이 null 기본을 첫 profile 칸으로 이미 바꿨다 — 기본 표지는 profile이 없는
    // 머티리얼뿐이다). toon·specular profile의 기본 표지는 override가 있어도 기본 행이다(UE와
    // 같다).
    if (auto filled = FillRowsOf(profiles_, material.subsurfaceProfiles.View(),
                                 material.subsurfaceProfileOverride, profileRows_);
        !filled) {
        return Result<uint32>::Failure(filled.Error());
    }

    if (auto filled = FillRowsOf(toonProfiles_, material.toonProfiles.View(),
                                 material.toonProfileOverride, toonProfileRows_);
        !filled) {
        return Result<uint32>::Failure(filled.Error());
    }

    if (auto filled = FillRowsOf(specularProfiles_, material.specularProfiles.View(),
                                 material.specularProfileOverride, specularProfileRows_);
        !filled) {
        return Result<uint32>::Failure(filled.Error());
    }

    return Result<uint32>::Success(material.subsurfaceProfileOverride.IsNull()
                                       ? DefaultSubsurfaceProfileRow
                                       : profiles_->RowOf(material.subsurfaceProfileOverride));
}

Result<void> RenderMaterialTable::EvaluateConstants(
    RenderMaterialId id, Span<const Vec4d> values, Array<float>& out,
    Span<const RenderMaterialTextureOverride> textures) noexcept {
    const RenderMaterial* material = Find(id);
    if (material == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (material->artifact == nullptr || material->verdict != RenderMaterialVerdict::Draw ||
        values.Size() != material->parameters.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const material::MaterialArtifact& artifact = *material->artifact;
    if (auto sized = extents_.TryResize(artifact.textures.Size()); !sized) {
        return sized;
    }

    for (usize slot = 0; slot < artifact.textures.Size(); ++slot) {
        extents_[slot] = TextureExtentOf(*material, artifact, slot);
        const material::MaterialTextureSlot& texture = artifact.textures[slot];
        if (texture.kind == material::MaterialTextureKind::SparseVolumeTexture ||
            texture.parameter == material::NoMaterialReference) {
            continue;
        }

        for (const RenderMaterialTextureOverride& entry : textures) {
            if (entry.parameter == texture.parameter) {
                extents_[slot] =
                    material::MaterialTextureExtent{entry.extent.x, entry.extent.y, entry.extent.z};
            }
        }
    }

    const Result<uint32> defaultRow = FillProfileRows(*material);
    if (!defaultRow) {
        return Result<void>::Failure(defaultRow.Error());
    }

    if (auto prepared = workspace_.Prepare(artifact.program.Size()); !prepared) {
        return prepared;
    }

    const usize offset = out.Size();
    const usize count = static_cast<usize>(artifact.floatVectors) * 4;
    if (auto sized = out.TryResize(offset + count); !sized) {
        return sized;
    }

    if (auto evaluated = material::EvaluateMaterialConstants(
            artifact,
            {material->parameters, extents_.View(), profileRows_.View(), defaultRow.Value(), values,
             toonProfileRows_.View(), specularProfileRows_.View()},
            workspace_, Span<float>(out.Data() + offset, count));
        !evaluated) {
        (void)out.TryResize(offset);
        return evaluated;
    }

    return Result<void>::Success();
}

void RenderMaterialTable::Evaluate(uint32 row, bool resourcesChanged) noexcept {
    RenderMaterial& material = materials_[row];
    const RenderMaterialVerdict oldVerdict = material.verdict;
    const RenderMaterialReason oldReason = material.reason;
    const material::MaterialRenderState oldState = material.state;
    const bool oldPolyteShaders = material.polyteShaders;
    const RenderMaterialId id{SlotHandle{row, generations_[row]}};
    // 상수가 바뀌었는지 보려고 옛 값을 잠시 둔다(작은 블록 — float4 몇 개).
    Array<float> oldConstants(*allocator_);
    const bool keptOld = static_cast<bool>(oldConstants.TryAppend(material.constants.View()));

    const auto finish = [&]() noexcept {
        const bool changed = resourcesChanged || material.verdict != oldVerdict ||
                             material.reason != oldReason || !SameState(material.state, oldState) ||
                             material.polyteShaders != oldPolyteShaders || !keptOld ||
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
    material.polyteShaders = false;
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
    if (!material::ValidateCookedMaterial(
            material.parameters, material.artifacts, material.formatArtifacts,
            material.referencedTextureCount, material.parameterCollectionCount,
            material.subsurfaceProfileCount, material.referencedSparseVolumeTextureCount,
            material.toonProfileCount, material.specularProfileCount)) {
        fail("cooked material data is corrupt (ValidateCookedMaterial)");
        return;
    }

    // (형식, 품질)이 같은 항목, 없으면 품질 None 항목이다(UI 렌더러와 같은 공유 규칙).
    const material::MaterialFormatArtifact* chosen = material::SelectMaterialArtifact(
        material.formatArtifacts, context_.format.FormatId(), context_.quality);

    if (chosen == nullptr) {
        // 영역은 형식과 상관없다. 다른 형식의 것에서 읽어 두면 볼륨·decal 머티리얼을 표면으로 잘못
        // 보고 엔진 기본 머티리얼로 바꾸지 않는다(53.13d절).
        material::MaterialShaderTraitsFixed traits;
        usize consumed = 0;
        if (!material.artifacts.IsEmpty() &&
            material::ReadMaterialShaderTraitsFixed(material.artifacts[0].traits.View(), traits,
                                                    consumed)) {
            material.traits.domain = traits.domain;
        }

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
        extents_[slot] = TextureExtentOf(material, artifact, slot);
        // SVT slot은 상태에 들지 않는다(아직 GPU 자원이 없으면 0 표본 — UE와 같다, 48.10절 4).
        if (artifact.textures[slot].kind == material::MaterialTextureKind::SparseVolumeTexture) {
            continue;
        }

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
    }

    if (failed) {
        fail("a material texture failed to load");
        return;
    }

    const Result<uint32> defaultRow = FillProfileRows(material);
    if (!defaultRow) {
        fail("profile row table could not grow");
        return;
    }

    // 상수는 렌더 lane에서 평가한다(결정적 — 결정 RB1).
    if (!material.constants.TryResize(static_cast<usize>(artifact.floatVectors) * 4) ||
        !workspace_.Prepare(artifact.program.Size()) ||
        !material::EvaluateMaterialConstants(
            artifact,
            {material.parameters, extents_.View(), profileRows_.View(), defaultRow.Value(),
             Span<const Vec4d>(), toonProfileRows_.View(), specularProfileRows_.View()},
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
        // 공급자 상태(MaterialSystem 11.6절 MDS7): 컴파일 중이면 조용히 기본 머티리얼, 빠졌으면
        // Error 한 번, 모르면 지금 규칙(Incomplete)이다.
        const MaterialBundleProvision provision =
            context_.bundleProvision != nullptr
                ? context_.bundleProvision(context_.user, material.bundleId)
                : MaterialBundleProvision::Unknown;
        if (provision == MaterialBundleProvision::Pending ||
            provision == MaterialBundleProvision::Ready) {
            SetVerdict(row, RenderMaterialVerdict::Skip, RenderMaterialReason::Compiling);
        } else if (provision == MaterialBundleProvision::Failed) {
            if (oldReason != RenderMaterialReason::CompileFailed) {
                Log::Error(LogRenderer,
                           "Render material {Index}:{Generation} shaders were left out by the "
                           "shader provider; it draws with the engine default material",
                           row, generations_[row]);
            }

            SetVerdict(row, RenderMaterialVerdict::Skip, RenderMaterialReason::CompileFailed);
        } else {
            SetVerdict(row, RenderMaterialVerdict::Skip, RenderMaterialReason::Incomplete);
        }
    } else if (pending) {
        SetVerdict(row, RenderMaterialVerdict::Wait, RenderMaterialReason::PendingTexture);
    } else {
        SetVerdict(row, RenderMaterialVerdict::Draw, RenderMaterialReason::None);
        material.polyteShaders =
            context_.polyteShaders == nullptr ||
            context_.polyteShaders(context_.user, material.bundleId, material.traits);
    }

    finish();
}

} // namespace rocks::render
