#include <MaterialSchema/MaterialCollectionValues.h>
#include <Renderer/RenderMaterialTable.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Math/MathUtility.h>
#include <MaterialRuntime/MaterialArtifactSelection.h>
#include <MaterialRuntime/MaterialConstantInputs.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <MaterialSchema/MaterialParameterCopy.h>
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

// 두 파라미터 테이블이 값만 다른가다(같은 순서의 같은 파라미터).
bool SameParameterLayout(Span<const material::MaterialParameterInfo> left,
                         Span<const material::MaterialParameterInfo> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].type != right[index].type || !(left[index].name == right[index].name) ||
            left[index].primitiveDataIndex != right[index].primitiveDataIndex ||
            material::CompareParameterKeys(left[index].key, right[index].key) != 0) {
            return false;
        }
    }

    return true;
}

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

bool IsValidDisplacement(const RenderMaterialDisplacement& displacement) noexcept {
    return math::IsFinite(displacement.magnitude) && math::IsFinite(displacement.center) &&
           math::IsFinite(displacement.fadeStartSizePixels) &&
           math::IsFinite(displacement.fadeEndSizePixels) &&
           displacement.fadeStartSizePixels >= 0.0f && displacement.fadeEndSizePixels >= 0.0f;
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

// 머티리얼의 profile 테이블과 override를 바꾸고 사용자 수를 옮긴다(ProfilesLive와 current의 용량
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

// profile 칸마다의 테이블 행이다. override가 있으면 모든 칸이 그 행이다. ProfilesLive가
// Add·Update에서 보았고 사용자 수가 제거를 막으므로 모두 살아 있다. 오류: 할당 실패.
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
    case RenderMaterialReason::NoTerrainShaders:
        return "NoTerrainShaders";
    case RenderMaterialReason::NoMeshShaders:
        return "NoMeshShaders";
    case RenderMaterialReason::NoPolyteShaders:
        return "NoPolyteShaders";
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
      users_(allocator), materials_(allocator), changed_(allocator), changes_(allocator),
      extents_(allocator), workspace_(allocator) {
}

void RenderMaterialTable::SetContext(const RendererMaterialContext* context) noexcept {
    hasContext_ = context != nullptr;
    context_ = context != nullptr ? *context : RendererMaterialContext{};
    // 문맥 유무는 머티리얼 없는 section의 판정(Wait·MissingDefault)도 바꾼다 — 장면이 모든 행을
    // 다시 만든다(23.6절).
    contextChanged_ = true;
    ++revision_;
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        if (alive_[row]) {
            Evaluate(row, EvaluateCause::Context);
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

    if (auto reserved = changes_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    // 바뀐 목록에는 행마다 한 번 들어간다(MarkChanged). 지운 뒤 같은 행을 다시 쓰면 옛 id를 새 id로
    // 바꾼다. 그래서 행 수만큼이면 늘 충분하다.
    if (auto reserved = changed_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    while (alive_.Size() < rows) {
        (void)generations_.TryPushBack(0);
        (void)alive_.TryPushBack(false);
        (void)users_.TryPushBack(0);
        (void)materials_.TryEmplaceBack(*allocator_);
        (void)changes_.TryPushBack(RenderMaterialChange::None);
    }

    return Result<void>::Success();
}

bool MaterialValuesShapeDepth(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return ShadowDepthMaterialNeeded(traits) || traits.usesDisplacement;
}

const RenderMaterialCollectionValues* MaterialCollectionAt(const RenderMaterial& material,
                                                           uint32 slot) noexcept {
    const material::MaterialArtifact* const artifact = material.artifact;
    if (artifact == nullptr || slot >= artifact->collections.Size() ||
        artifact->collections[slot] >= material.collections.Size()) {
        return nullptr;
    }

    const RenderMaterialCollectionValues& values =
        material.collections[artifact->collections[slot]];
    return !values.collection.IsNull() && values.layout == artifact->collectionLayouts[slot]
               ? &values
               : nullptr;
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

    // 죽은 행은 잡은 profile이 없다(Remove가 놓았다).
    RenderMaterial& material = materials_[row];
    if (auto stored = StoreDesc(material, desc); !stored) {
        return stored;
    }

    material.artifact = nullptr;
    material.state = material::MaterialRenderState{};
    material.traits = material::MaterialShaderTraitsFixed{};
    material.bundleId = 0;
    material.meshReady = false;
    material.terrainReady = false;
    material.quadReady = false;
    material.textureReferences.Clear();
    material.constants.Clear();
    material.verdict = RenderMaterialVerdict::Wait;
    material.reason = RenderMaterialReason::NoContext;
    material.revision = 0;
    material.structureRevision = 0;
    material.shadowRevision = 0;
    material.cookedDataValid = false;
    generations_[row] = id.slot.generation;
    alive_[row] = true;
    users_[row] = 0;
    ++liveCount_;
    Evaluate(row);
    // 추가는 판정이 처음 상태(Wait·NoContext)와 같아도 바뀐 것으로 적는다(장면이 처음 판정을
    // 받는다).
    MarkChanged(row, RenderMaterialChange::Structure);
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

    const uint32 row = id.slot.index;
    if (auto stored = StoreDesc(materials_[row], desc); !stored) {
        return stored;
    }

    Evaluate(row, EvaluateCause::Context);
    return Result<void>::Success();
}

void RenderMaterialTable::DropContent(RenderMaterialId id) noexcept {
    if (!IsLive(id)) {
        return;
    }

    // 빈 데이터는 검증에 실패하므로 판정이 Failed가 된다(section은 엔진 기본 머티리얼로 그린다).
    RenderMaterial& material = materials_[id.slot.index];
    material.parameters.Clear();
    material.artifacts = {};
    material.formatArtifacts = {};
    material.textures.Clear();
    material.textureExtents.Clear();
    material.textureReferences.Clear();
    material.referencedTextureCount = 0;
    material.collections.Clear();
    material.cookedDataValid = false;
    material.contentDropped = true;
    Evaluate(id.slot.index, EvaluateCause::Context);
}

Result<void> RenderMaterialTable::Update(const RenderMaterialUpdate& update) noexcept {
    if (!IsLive(update.id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    RenderMaterial& material = materials_[update.id.slot.index];
    // 다음 Replace가 새 값을 함께 준다. 보낸 쪽은 교체가 실패한 것을 모르므로 오류로 세지 않는다.
    if (material.contentDropped) {
        return Result<void>::Success();
    }

    if (update.parameters.Size() != material.parameters.Size() ||
        update.textures.Size() != material.referencedTextureCount ||
        update.textureExtents.Size() != update.textures.Size() ||
        update.subsurfaceProfiles.Size() != material.subsurfaceProfileCount ||
        update.toonProfiles.Size() != material.toonProfileCount ||
        update.specularProfiles.Size() != material.specularProfileCount ||
        update.sparseVolumeTextures.Size() != material.referencedSparseVolumeTextureCount ||
        update.virtualTextures.Size() != material.virtualTextures.Size() ||
        !math::IsFinite(update.maxWorldPositionOffset) || update.maxWorldPositionOffset < 0.0f ||
        !IsValidDisplacement(update.displacement)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!ProfilesLive(profiles_, update.subsurfaceProfiles, update.subsurfaceProfileOverride) ||
        !ProfilesLive(toonProfiles_, update.toonProfiles, update.toonProfileOverride) ||
        !ProfilesLive(specularProfiles_, update.specularProfiles, update.specularProfileOverride) ||
        !SparseVolumeTexturesLive(update.sparseVolumeTextures)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 파라미터 구성이 바뀌었으면 새 사본을 먼저 만든다. 값만 바뀌었으면 아래에서 값만 옮긴다(할당
    // 없음).
    const bool sameLayout = SameParameterLayout(material.parameters.View(), update.parameters);
    Array<material::MaterialParameterInfo> parameters(material.parameters.GetAllocator());
    if (!sameLayout) {
        auto copied = material::TryCopyMaterialParameters(update.parameters,
                                                          material.parameters.GetAllocator());
        if (!copied) {
            return Result<void>::Failure(copied.Error());
        }

        parameters = Move(copied.Value());
    }

    // 텍스처를 바꾸면 판정·상수가 같아도 revision을 올린다(렌더러가 revision으로 텍스처를 다시
    // 묶는다 — 올리지 않으면 옛 텍스처를 계속 묶는다).
    // 내용만 바뀐 삽입 텍스처도 같다: 텍스처 id가 같아서 이 번호로만 안다.
    bool texturesChanged = update.textureContentRevision != material.textureContentRevision;
    for (usize index = 0; index < update.textures.Size(); ++index) {
        texturesChanged = texturesChanged || !(material.textures[index] == update.textures[index]);
    }

    // SVT 교체도 텍스처처럼 revision을 올린다(GPU 행의 SVT id가 바뀐다). 수가 같으므로 용량은
    // 있다(추가 때 잡았다).
    for (usize index = 0; index < update.sparseVolumeTextures.Size(); ++index) {
        texturesChanged = texturesChanged || !(material.sparseVolumeTextures[index] ==
                                               update.sparseVolumeTextures[index]);
    }

    for (usize index = 0; index < update.virtualTextures.Size(); ++index) {
        texturesChanged =
            texturesChanged || !(material.virtualTextures[index] == update.virtualTextures[index]);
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
    const bool displacementChanged =
        material.traits.usesDisplacement && !(material.displacement == update.displacement);
    const bool extentChanged =
        material.maxWorldPositionOffset != update.maxWorldPositionOffset || displacementChanged;
    material.maxWorldPositionOffset = update.maxWorldPositionOffset;
    material.displacement = update.displacement;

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

    for (usize index = 0; index < update.virtualTextures.Size(); ++index) {
        material.virtualTextures[index] = update.virtualTextures[index];
    }

    if (sameLayout) {
        for (usize index = 0; index < update.parameters.Size(); ++index) {
            const material::MaterialParameterInfo& from = update.parameters[index];
            platform::MemoryCopy(material.parameters[index].defaults, from.defaults,
                                 sizeof(from.defaults));
            material.parameters[index].texture = from.texture;
        }
    } else {
        material.parameters = Move(parameters);
    }

    material.textureContentRevision = update.textureContentRevision;
    Evaluate(update.id.slot.index,
             texturesChanged ? EvaluateCause::Textures : EvaluateCause::Values);
    // 최대 변위는 셰이더가 읽지 않지만 쓰는 행의 bounds와 GPU Scene 항목을 바꾼다. 행을 다시
    // 만들게 적는다(structureRevision은 그대로라 셰이더는 다시 열지 않는다).
    if (displacementChanged) {
        // 민 표면의 그림자가 달라진다.
        material.shadowRevision = ++shadowRevisionCounter_;
    }

    // 가상 텍스처에 그리는 행이 자기 그림을 다시 견준다.
    const bool redrawsPages = material.lateTextureRevision != update.lateTextureRevision &&
                              material.traits.virtualTextureOutputs != 0;
    material.lateTextureRevision = update.lateTextureRevision;
    if (extentChanged || redrawsPages) {
        MarkChanged(update.id.slot.index, RenderMaterialChange::Structure);
    }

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
    material.parameters.Clear();
    material.collections.Clear();
    material.artifacts = {};
    material.formatArtifacts = {};
    material.artifact = nullptr;
    material.textures.Clear();
    material.textureExtents.Clear();
    material.sparseVolumeTextures.Clear();
    material.referencedSparseVolumeTextureCount = 0;
    material.virtualTextures.Clear();
    material.textureReferences.Clear();
    material.hasPostProcess = false;
    material.postProcess = material::MaterialPostProcessTraits{};
    material.userSceneTextureOverrides.Clear();
    material.constants.Clear();
    material.cookedDataValid = false;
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

    AddUser(id);
    if (!engineDefault_.IsNull()) {
        RemoveUser(engineDefault_);
    }

    engineDefault_ = id;
    // 대체로 이 머티리얼을 그리는 그림자 caster가 바뀐 것을 알아보게 새 번호를 준다.
    materials_[id.slot.index].shadowRevision = ++shadowRevisionCounter_;
    ++revision_;
    MarkChanged(id.slot.index, RenderMaterialChange::Structure);
    return Result<void>::Success();
}

void RenderMaterialTable::ClearChanged() noexcept {
    for (const RenderMaterialId id : changed_) {
        changes_[id.slot.index] = RenderMaterialChange::None;
    }

    changed_.Clear();
    contextChanged_ = false;
}

void RenderMaterialTable::MarkChanged(uint32 row, RenderMaterialChange change) noexcept {
    if (change == RenderMaterialChange::None) {
        return;
    }

    const RenderMaterialId id{SlotHandle{row, generations_[row]}};
    if (changes_[row] == RenderMaterialChange::None) {
        (void)changed_.TryPushBack(id);
        changes_[row] = change;
        return;
    }

    // 지운 뒤 같은 행을 다시 쓴 경우 목록의 옛 id를 새 id로 바꾼다.
    for (RenderMaterialId& entry : changed_) {
        if (entry.slot.index == row) {
            entry = id;
            break;
        }
    }

    if (static_cast<uint8>(change) > static_cast<uint8>(changes_[row])) {
        changes_[row] = change;
    }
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
        (!desc.parameterCollections.IsEmpty() &&
         desc.parameterCollections.Size() != desc.parameterCollectionCount) ||
        desc.textureExtents.Size() != desc.textures.Size() ||
        desc.subsurfaceProfiles.Size() != desc.subsurfaceProfileCount ||
        desc.toonProfiles.Size() != desc.toonProfileCount ||
        desc.specularProfiles.Size() != desc.specularProfileCount ||
        desc.sparseVolumeTextures.Size() != desc.referencedSparseVolumeTextureCount ||
        !math::IsFinite(desc.maxWorldPositionOffset) || desc.maxWorldPositionOffset < 0.0f ||
        !IsValidDisplacement(desc.displacement)) {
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

    if (auto reserved = material.virtualTextures.TryEnsureCapacity(desc.virtualTextures.Size());
        !reserved) {
        return reserved;
    }

    if (auto reserved = material.userSceneTextureOverrides.TryEnsureCapacity(
            desc.userSceneTextureOverrides.Size());
        !reserved) {
        return reserved;
    }

    Array<RenderMaterialCollectionValues> collections(*allocator_);
    for (const material::MaterialCollectionValues& collection : desc.parameterCollections) {
        auto added = collections.TryEmplaceBack(*allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->collection = collection.collection;
        added.Value()->layout = collection.layout;
        if (auto copied = added.Value()->values.TryAppend(collection.values); !copied) {
            return copied;
        }
    }

    auto parameters =
        material::TryCopyMaterialParameters(desc.parameters, material.parameters.GetAllocator());
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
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
    material.displacement = desc.displacement;
    material.sparseVolumeTextures.Clear();
    (void)material.sparseVolumeTextures.TryAppend(desc.sparseVolumeTextures);
    material.referencedSparseVolumeTextureCount = desc.referencedSparseVolumeTextureCount;
    material.virtualTextures.Clear();
    (void)material.virtualTextures.TryAppend(desc.virtualTextures);
    ReplaceProfiles(profiles_, desc.subsurfaceProfiles, desc.subsurfaceProfileOverride,
                    material.subsurfaceProfiles, material.subsurfaceProfileOverride);
    ReplaceProfiles(toonProfiles_, desc.toonProfiles, desc.toonProfileOverride,
                    material.toonProfiles, material.toonProfileOverride);
    ReplaceProfiles(specularProfiles_, desc.specularProfiles, desc.specularProfileOverride,
                    material.specularProfiles, material.specularProfileOverride);
    material.subsurfaceProfileCount = desc.subsurfaceProfileCount;
    material.toonProfileCount = desc.toonProfileCount;
    material.specularProfileCount = desc.specularProfileCount;
    material.parameters = Move(parameters.Value());
    material.artifacts = desc.artifacts;
    material.formatArtifacts = desc.formatArtifacts;
    material.referencedTextureCount = desc.referencedTextureCount;
    material.parameterCollectionCount = desc.parameterCollectionCount;
    material.collections = Move(collections);
    material.textureContentRevision = desc.textureContentRevision;
    material.lateTextureRevision = desc.lateTextureRevision;
    material.cookedDataValid = false;
    material.contentDropped = false;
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
        material::MaterialTextureReference(artifact, material.parameters.View(), slot);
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

    // 가상 텍스처의 크기를 묻는 노드는 없다(번역이 거부한다 — VirtualTexture 7.6절).
    if (artifact.textures[slot].kind == material::MaterialTextureKind::RuntimeVirtualTexture) {
        return material::MaterialTextureExtent{};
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
    // 행(쿠킹이 null 기본을 첫 profile 칸으로 이미 바꿨다 — 기본 마커는 profile이 없는
    // 머티리얼뿐이다). toon·specular profile의 기본 마커는 override가 있어도 기본 행이다(UE와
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
            texture.kind == material::MaterialTextureKind::RuntimeVirtualTexture ||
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
            {material->parameters.View(), extents_.View(), profileRows_.View(), defaultRow.Value(),
             values, toonProfileRows_.View(), specularProfileRows_.View()},
            workspace_, Span<float>(out.Data() + offset, count));
        !evaluated) {
        (void)out.TryResize(offset);
        return evaluated;
    }

    return Result<void>::Success();
}

void RenderMaterialTable::Evaluate(uint32 row, EvaluateCause cause) noexcept {
    RenderMaterial& material = materials_[row];
    const material::MaterialArtifact* const oldArtifact = material.artifact;
    const RenderMaterialVerdict oldVerdict = material.verdict;
    const RenderMaterialReason oldReason = material.reason;
    material.meshReady = false;
    material.terrainReady = false;
    material.quadReady = false;
    const material::MaterialRenderState oldState = material.state;
    const bool oldPolyteShaders = material.polyteShaders;
    // 상수가 바뀌었는지 보려고 옛 값을 잠시 둔다(작은 블록 — float4 몇 개).
    Array<float> oldConstants(*allocator_);
    const bool keptOld = static_cast<bool>(oldConstants.TryAppend(material.constants.View()));
    bool referencesChanged = false;

    const auto finish = [&]() noexcept {
        const bool structure =
            cause == EvaluateCause::Context || material.artifact != oldArtifact ||
            material.verdict != oldVerdict || material.reason != oldReason ||
            !SameState(material.state, oldState) || material.polyteShaders != oldPolyteShaders;
        const bool values = cause == EvaluateCause::Textures || referencesChanged || !keptOld ||
                            !SameFloats(material.constants.View(), oldConstants.View());
        if (!structure && !values) {
            return;
        }

        ++material.revision;
        ++revision_;
        if (structure) {
            ++material.structureRevision;
            material.shadowRevision = ++shadowRevisionCounter_;
            MarkChanged(row, RenderMaterialChange::Structure);
            return;
        }

        // 값만 바뀌었다. 그림자 깊이를 이 머티리얼의 셰이더로 그릴 때만 장면이 본다.
        if (MaterialValuesShapeDepth(material.traits)) {
            material.shadowRevision = ++shadowRevisionCounter_;
            MarkChanged(row, RenderMaterialChange::ShadowValues);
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

    // 쿠킹 데이터 전체를 한 번 검증한다(머티리얼 EC4c — 번호 필드를 믿기 전에). 그 뒤 값 갱신은
    // 파라미터 순서만 다시 본다(나머지 검증은 수에만 달렸고 Update가 파라미터 수를 확인한다).
    if (material.cookedDataValid) {
        if (!material::ValidateMaterialParameterTable(material.parameters.View())) {
            fail("updated material parameters are out of order (ValidateMaterialParameterTable)");
            return;
        }
    } else if (!material::ValidateCookedMaterial(
                   material.parameters.View(), material.artifacts, material.formatArtifacts,
                   material.referencedTextureCount, material.parameterCollectionCount,
                   material.subsurfaceProfileCount, material.referencedSparseVolumeTextureCount,
                   material.toonProfileCount, material.specularProfileCount,
                   material.virtualTextures.Size())) {
        fail("cooked material data is corrupt (ValidateCookedMaterial)");
        return;
    }

    material.cookedDataValid = true;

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

    // artifact가 바뀌면 slot 수가 다를 수 있다(그때는 구조 변화다).
    if (material.textureReferences.Size() != artifact.textures.Size()) {
        referencesChanged = true;
        if (!material.textureReferences.TryResize(artifact.textures.Size())) {
            fail("texture reference table could not grow");
            return;
        }
    }

    for (usize slot = 0; slot < artifact.textures.Size(); ++slot) {
        extents_[slot] = TextureExtentOf(material, artifact, slot);
        const uint32 reference =
            material::MaterialTextureReference(artifact, material.parameters.View(), slot);
        referencesChanged = referencesChanged || material.textureReferences[slot] != reference;
        material.textureReferences[slot] = reference;
        // SVT와 가상 텍스처의 slot은 상태에 들지 않는다. 아직 GPU 자원이 없으면 SVT는 0 샘플(UE와
        // 같다, 48.10절 4), 가상 텍스처는 비어 있는 것이다(VirtualTexture 7.8절).
        const material::MaterialTextureKind kind = artifact.textures[slot].kind;
        if (kind == material::MaterialTextureKind::SparseVolumeTexture ||
            kind == material::MaterialTextureKind::RuntimeVirtualTexture) {
            continue;
        }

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
            {material.parameters.View(), extents_.View(), profileRows_.View(), defaultRow.Value(),
             Span<const Vec4d>(), toonProfileRows_.View(), specularProfileRows_.View()},
            workspace_, material.constants.View())) {
        material.constants.Clear();
        fail("material constants could not be evaluated");
        return;
    }

    // 지형 조합 머티리얼은 Terrain 셰이더만(지형 14.6절), 그 Polyte 조합은 Polyte 셰이더만
    // 갖는다(지형 16.5절). 정점 입력마다 따로 보고, 쓰는 쪽(메시 section·지형)이 자기 정점 입력을
    // 확인한다. 엔진 기본 머티리얼은 메시의 대체라 StaticMesh가 있어야 한다.
    const auto complete = [&](shader::VertexInputTypeId vertexInput) noexcept {
        return context_.bundleState != nullptr &&
               context_.bundleState(context_.user, material.bundleId, vertexInput,
                                    material.traits) == MaterialBundleState::Complete;
    };
    // UserInterface 머티리얼은 메시에 그리지 않는다. render target에 그릴 때만 이 테이블에 온다.
    const bool userInterface = material.traits.domain == MaterialDomain::UserInterface;
    const bool meshComplete = !userInterface && complete(StaticMeshVertexInputName.hash);
    const bool terrainComplete = material.traits.domain == MaterialDomain::Surface
                                     ? complete(TerrainVertexInputName.hash)
                                     : meshComplete;
    const bool polyteComplete =
        material.traits.domain == MaterialDomain::Surface &&
        (context_.polyteShaders != nullptr
             ? context_.polyteShaders(context_.user, material.bundleId, material.traits)
             : meshComplete);
    const bool quadComplete =
        context_.targetDrawShaders != nullptr &&
        context_.targetDrawShaders(context_.user, material.bundleId, material.traits);

    bool hasCollections = true;
    for (uint32 slot = 0; slot < artifact.collections.Size(); ++slot) {
        hasCollections = hasCollections && MaterialCollectionAt(material, slot) != nullptr;
    }

    if (!hasCollections) {
        SetVerdict(row, RenderMaterialVerdict::Skip, RenderMaterialReason::Collections);
    } else if (!RendererSupportsMaterial(material.traits, context_.format) &&
               !RenderTargetDrawSupported(material.traits, context_.format)) {
        SetVerdict(row, RenderMaterialVerdict::Skip, RenderMaterialReason::Unsupported);
    } else if (!meshComplete && ((!terrainComplete && !polyteComplete && !quadComplete) ||
                                 material.traits.engineDefaultMaterial)) {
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
                           "shader provider; meshes that use it draw with the engine default "
                           "material and drawing it to a render target fails",
                           row, generations_[row]);
            }

            SetVerdict(row, RenderMaterialVerdict::Skip, RenderMaterialReason::CompileFailed);
        } else {
            SetVerdict(row, RenderMaterialVerdict::Skip, RenderMaterialReason::Incomplete);
        }
    } else {
        material.meshReady = meshComplete;
        material.terrainReady = terrainComplete;
        material.quadReady = quadComplete;
        if (pending) {
            SetVerdict(row, RenderMaterialVerdict::Wait, RenderMaterialReason::PendingTexture);
        } else {
            SetVerdict(row, RenderMaterialVerdict::Draw, RenderMaterialReason::None);
            material.polyteShaders = polyteComplete;
        }
    }

    finish();
}

MeshSectionMaterial ChooseMeshSectionMaterial(const RenderMaterialTable& materials,
                                              RenderMaterialId own, bool isPolyteOnly) noexcept {
    MeshSectionMaterial result;
    const RenderMaterial* const engineDefault = materials.FindEngineDefault();
    const RenderMaterial* const material = own.IsNull() ? nullptr : materials.Find(own);
    if (material != nullptr && material->traits.domain != MaterialDomain::Surface &&
        material->traits.domain != MaterialDomain::Volume) {
        // decal 등 표면이 아닌 머티리얼은 메시가 그릴 수 없다(대체 로그의 원인 — 30.5절 개정 133).
        result.reason = RenderMaterialReason::NotSurfaceDomain;
    } else if (material != nullptr) {
        result.verdict = material->verdict;
        result.reason = material->reason;
    }

    result.choice = ChooseSectionMaterial(material, engineDefault, materials.HasContext());
    // 메시 셰이더가 없는 머티리얼(지형 조합)은 머티리얼 전체를 엔진 기본으로 바꾼다(지형 고르기의
    // NoTerrainShaders와 짝 — 45.2.12절 TNR1d2). Polyte로만 그리는 행은 Polyte 셰이더를 본다(지형
    // 16.5절).
    if (result.choice == SectionMaterialChoice::Own &&
        !(isPolyteOnly ? material->polyteShaders : material->meshReady)) {
        result.verdict = RenderMaterialVerdict::Skip;
        result.reason = isPolyteOnly ? RenderMaterialReason::NoPolyteShaders
                                     : RenderMaterialReason::NoMeshShaders;
        result.choice = ChooseSectionMaterial(nullptr, engineDefault, materials.HasContext());
    }

    if (result.choice == SectionMaterialChoice::Own) {
        result.id = own;
        result.material = material;
    } else if (result.choice == SectionMaterialChoice::EngineDefault) {
        result.id = materials.EngineDefault();
        result.material = engineDefault;
    }

    return result;
}

} // namespace rocks::render
