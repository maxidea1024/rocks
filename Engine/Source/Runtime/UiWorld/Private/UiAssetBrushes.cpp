#include <UiWorld/UiAssetBrushes.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <Meta/GeneratedType.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <UiWorld/MakeUiMaterialDesc.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiAssetBrushes{"UiWorld.AssetBrushes"};

// 실행 중 render target의 키가 갖는 앞 32 bit다("RTGT"). 나머지는 저장소 번호, slot, 세대다.
constexpr uint64 RuntimeTargetKeyTag = 0x52544754u;
// 런타임 머티리얼의 키다("RTMT"). 배치는 같다.
constexpr uint64 RuntimeMaterialKeyTag = 0x52544d54u;
constexpr uint32 KeyHalfBits = 32;

template <class Id>
UiAssetKey PackRuntimeKey(uint64 tag, const Id& id) noexcept {
    if (id.IsNull()) {
        return {};
    }

    UiAssetKey key;
    key.id.high = (tag << KeyHalfBits) | id.store;
    key.id.low = (static_cast<uint64>(id.slot.index) << KeyHalfBits) | id.slot.generation;
    return key;
}

template <class Id>
Id UnpackRuntimeKey(uint64 tag, UiAssetKey key) noexcept {
    Id id;
    if ((key.id.high >> KeyHalfBits) == tag) {
        id.store = static_cast<uint32>(key.id.high);
        id.slot.index = static_cast<uint32>(key.id.low >> KeyHalfBits);
        id.slot.generation = static_cast<uint32>(key.id.low);
    }

    return id;
}

AssetId AssetOf(UiAssetKey key) noexcept {
    return AssetId{key.id};
}

// 매니페스트 타입으로 종류를 정한다(일반 로드를 먼저 하지 않는다 — 41.16절 7항). 파생 타입도
// 받는다(캐시 요청의 expectedType 판정과 같다).
UiAssetKind KindOf(TypeRegistry& types, TypeId type) noexcept {
    auto lease = types.Acquire(type);
    if (!lease) {
        return UiAssetKind::Unknown;
    }

    if (lease.Value().IsA(GeneratedType<Texture2D>::Id()) ||
        lease.Value().IsA(GeneratedType<RenderTargetTexture2D>::Id())) {
        return UiAssetKind::Texture;
    }

    if (lease.Value().IsA(GeneratedType<MaterialBase>::Id())) {
        return UiAssetKind::Material;
    }

    return UiAssetKind::Unknown;
}

// UI 셰이더가 텍스처를 읽는 방식이다. 장치는 한 채널을 복제해 주지 않는다(RenderBase 6.5절). UE
// 실행 중에 만든 머티리얼의 실패를 한 번만 알리려고 적는 번호다
// (RuntimeMaterialRenderCache::NoteReported).
uint64 ProblemOf(StringView reason, AssetId texture) noexcept {
    constexpr uint64 bit = RuntimeMaterialRenderCache::ExternalProblemBit;
    const uint64 hash = Hash<StringView>{}(reason) ^ Hash<Guid>{}(texture.value);
    return bit | (hash & (bit - 1));
}

// Slate는 Alpha만 덮임률로 읽고 나머지 한 채널 텍스처를 빨갛게 그린다.
ui::UiTextureSampling SamplingOf(TextureCompressionSettings compression) noexcept {
    switch (compression) {
    case TextureCompressionSettings::Alpha:
    case TextureCompressionSettings::DistanceFieldFont:
        return ui::UiTextureSampling::Mask;
    case TextureCompressionSettings::Grayscale:
        return ui::UiTextureSampling::Grayscale;
    default:
        return ui::UiTextureSampling::Image;
    }
}

} // namespace

UiAssetKey UiAssetKeyOf(RuntimeRenderTargetId target) noexcept {
    return PackRuntimeKey(RuntimeTargetKeyTag, target);
}

RuntimeRenderTargetId RuntimeRenderTargetOf(UiAssetKey key) noexcept {
    return UnpackRuntimeKey<RuntimeRenderTargetId>(RuntimeTargetKeyTag, key);
}

UiAssetKey UiAssetKeyOf(RuntimeMaterialId material) noexcept {
    return PackRuntimeKey(RuntimeMaterialKeyTag, material);
}

RuntimeMaterialId RuntimeMaterialOf(UiAssetKey key) noexcept {
    return UnpackRuntimeKey<RuntimeMaterialId>(RuntimeMaterialKeyTag, key);
}

UiAssetBrushes::UiAssetBrushes(Allocator& allocator, TypeRegistry& types,
                               const CookedManifest& manifest, TextureRenderCache& textures,
                               MaterialRenderCache& materials, LaneUiRenderer& renderer) noexcept
    : UiAssetResolver(allocator), allocator_(allocator), types_(types), manifest_(manifest),
      textures_(textures), materials_(materials), renderer_(renderer), records_(allocator),
      pendingMaterials_(allocator) {
}

UiAssetBrushes::~UiAssetBrushes() noexcept {
    Shutdown();
}

UiAssetBrushes::Record* UiAssetBrushes::FindRecord(AssetId asset) const noexcept {
    const UniquePtr<Record>* found = records_.Find(asset);
    return found ? found->Get() : nullptr;
}

UiAssetState UiAssetBrushes::Find(UiAssetKey key) const noexcept {
    UiAssetState state;
    state.status = UiAssetStatus::Failed;
    if (IsShutDown()) {
        state.error = ErrorCode::Destroyed;
        return state;
    }

    const Record* record = FindRecord(AssetOf(key));
    if (record == nullptr || record->leases == 0) {
        state.error = ErrorCode::NotFound;
        return state;
    }

    state.status = record->status;
    state.kind = record->kind;
    state.error = record->error;
    if (record->status == UiAssetStatus::Ready) {
        state.texture = record->texture;
        state.material = record->material;
        state.size = record->size;
        state.distanceField = record->distanceField;
    }

    return state;
}

Result<SharedPtr<MaterialBrush>> UiAssetBrushes::CreateDynamicMaterial(UiAssetKey key) noexcept {
    using ResultType = Result<SharedPtr<MaterialBrush>>;
    if (IsShutDown()) {
        return ResultType::Failure(ErrorCode::Destroyed);
    }

    Record* record = FindRecord(AssetOf(key));
    if (record == nullptr || record->leases == 0) {
        return ResultType::Failure(ErrorCode::NotFound);
    }

    if (record->status == UiAssetStatus::Loading) {
        return ResultType::Failure(ErrorCode::NotReady);
    }

    // 런타임 머티리얼의 값은 저장소에서 바꾼다.
    if (record->status != UiAssetStatus::Ready || record->kind != UiAssetKind::Material ||
        !record->runtimeMaterial.IsNull()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 기술은 캐시의 보이는 판이 빌려 주므로 그때마다 만든다. 캐시가 새 판으로 바꾸고 아직 Update를
    // 부르지 않았으면 칸 텍스처가 맞지 않는다 — 다음 Update 뒤에 만든다.
    MaterialRenderInfo info;
    if (!materials_.Find(AssetOf(key), info) || info.desc == nullptr ||
        info.version != record->seenVersion) {
        return ResultType::Failure(ErrorCode::NotReady);
    }

    UiMaterialDesc desc;
    if (auto made = MakeUiMaterialDesc(*info.desc, record->textureIds.View(), desc); !made) {
        return ResultType::Failure(made.Error());
    }

    return MaterialBrush::TryCreate(renderer_, desc, allocator_);
}

Result<void> UiAssetBrushes::OnAcquire(UiAssetKey key) noexcept {
    const AssetId asset = AssetOf(key);
    if (Record* existing = FindRecord(asset)) {
        ++existing->leases;
        return Result<void>::Success();
    }

    const CookedManifestEntry* entry = manifest_.Find(asset);
    // 에셋이 먼저다. 매니페스트에 없는 키만 실행 중에 만든 것으로 읽는다.
    const RenderTargetRef source = TextureSourceOf(asset);
    const bool runtimeMaterial = entry == nullptr && !RuntimeMaterialOf(key).IsNull();
    UiAssetKind kind = entry ? KindOf(types_, entry->type) : UiAssetKind::Unknown;
    if (source.IsRuntime()) {
        kind = UiAssetKind::Texture;
    } else if (runtimeMaterial) {
        kind = UiAssetKind::Material;
    }

    auto created = CreateRecord(asset, kind, source);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    Record& record = *created.Value();
    record.leases = 1;
    if (entry == nullptr && !source.IsRuntime() && !runtimeMaterial) {
        Fail(asset, record, ErrorCode::NotFound, "is not in the cooked manifest");
    } else if (kind == UiAssetKind::Unknown) {
        Fail(asset, record, ErrorCode::InvalidArgument,
             "is not a 2D texture, material or material instance");
    }

    return Result<void>::Success();
}

Result<UiAssetBrushes::Record*>
UiAssetBrushes::CreateRecord(AssetId asset, UiAssetKind kind,
                             const RenderTargetRef& source) noexcept {
    using ResultType = Result<Record*>;
    auto made = UniquePtr<Record>::TryMake(allocator_, allocator_);
    if (!made) {
        return ResultType::Failure(made.Error());
    }

    Record* record = made.Value().Get();
    record->kind = kind;
    record->source = source;
    if (kind == UiAssetKind::Material && manifest_.Find(asset) == nullptr) {
        record->runtimeMaterial = RuntimeMaterialOf(UiAssetKey{asset.value});
    }

    if (auto inserted = records_.Insert(asset, Move(made.Value())); !inserted) {
        return ResultType::Failure(inserted.Error());
    }

    // 캐시 사용을 잡는다. 요청 실패는 그 오류로 Failed다(기록은 남아 다시 읽지 않는다).
    if (kind == UiAssetKind::Unknown) {
        return ResultType::Success(record);
    }

    if (auto acquired = AcquireCache(asset, *record); !acquired) {
        Fail(asset, *record, acquired.Error(), "could not be requested");
    } else {
        record->cacheHeld = true;
    }

    return ResultType::Success(record);
}

RenderTargetRef UiAssetBrushes::TextureSourceOf(AssetId asset) const noexcept {
    const RuntimeRenderTargetId runtime = RuntimeRenderTargetOf(UiAssetKey{asset.value});
    return runtime.IsNull() || manifest_.Find(asset) != nullptr ? RenderTargetRef(asset)
                                                                : RenderTargetRef(runtime);
}

Result<void> UiAssetBrushes::AcquireCache(AssetId asset, const Record& record) noexcept {
    if (record.kind == UiAssetKind::Texture) {
        return textures_.Acquire(record.source);
    }

    if (record.runtimeMaterial.IsNull()) {
        return materials_.Acquire(asset);
    }

    if (runtimeMaterials_ == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto acquired = runtimeMaterials_->Acquire(record.runtimeMaterial);
    runtimeRecords_ += acquired ? 1u : 0u;
    return acquired;
}

Result<void> UiAssetBrushes::ReleaseCache(AssetId asset, const Record& record) noexcept {
    if (record.kind == UiAssetKind::Texture) {
        return textures_.Release(record.source);
    }

    if (record.runtimeMaterial.IsNull()) {
        return materials_.Release(asset);
    }

    runtimeMaterials_->Release(record.runtimeMaterial);
    --runtimeRecords_;
    return Result<void>::Success();
}

void UiAssetBrushes::AttachRuntimeMaterials(RuntimeMaterialRenderCache* materials) noexcept {
    if (IsShutDown() || runtimeMaterials_ == materials) {
        return;
    }

    // 놓으면서 칸 텍스처의 기록이 지워지므로 하나씩 다시 찾는다.
    while (runtimeRecords_ != 0) {
        AssetId held;
        records_.ForEach([&](const AssetId& asset, const UniquePtr<Record>& record) noexcept {
            if (record->cacheHeld && !record->runtimeMaterial.IsNull()) {
                held = asset;
            }
        });
        Record& record = *FindRecord(held);
        ReleaseResources(held, record);
        record.status = UiAssetStatus::Failed;
        record.error = ErrorCode::Unsupported;
        record.textureIds.Clear();
        ++revision_;
    }

    runtimeMaterials_ = materials;
    if (materials == nullptr) {
        return;
    }

    records_.ForEach([&](const AssetId& asset, UniquePtr<Record>& record) noexcept {
        if (record->runtimeMaterial.IsNull()) {
            return;
        }

        if (auto acquired = AcquireCache(asset, *record); !acquired) {
            Fail(asset, *record, acquired.Error(), "could not be requested");
            return;
        }

        record->cacheHeld = true;
        record->status = UiAssetStatus::Loading;
        record->error = ErrorCode::None;
        record->seenVersion = 0;
        record->seenValues = 0;
        record->valuesRejected = false;
    });
    ++revision_;
}

void UiAssetBrushes::OnRelease(UiAssetKey key) noexcept {
    const AssetId asset = AssetOf(key);
    Record* record = FindRecord(asset);
    if (record == nullptr || record->leases == 0) {
        return;
    }

    if (--record->leases == 0 && record->dependents == 0) {
        ReleaseRecord(asset);
    }
}

Result<void> UiAssetBrushes::AcquireDependency(AssetId texture) noexcept {
    if (Record* existing = FindRecord(texture)) {
        ++existing->dependents;
        return Result<void>::Success();
    }

    auto created = CreateRecord(texture, UiAssetKind::Texture, TextureSourceOf(texture));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    created.Value()->dependents = 1;
    return Result<void>::Success();
}

void UiAssetBrushes::ReleaseDependency(AssetId texture) noexcept {
    Record* record = FindRecord(texture);
    if (record == nullptr || record->dependents == 0) {
        return;
    }

    if (--record->dependents == 0 && record->leases == 0) {
        ReleaseRecord(texture);
    }
}

void UiAssetBrushes::ReleaseResources(AssetId asset, Record& record) noexcept {
    // UI id → 머티리얼이 잡은 텍스처 → 캐시 사용 순이다(41.16절 7항 — 캐시가 handle을 Retire하기
    // 전에 UI id를 놓는다).
    if (!record.material.IsNull()) {
        renderer_.ReleaseMaterial(record.material);
        record.material = NoUiMaterial;
    }

    if (!record.texture.IsNull()) {
        renderer_.ReleaseTexture(record.texture);
        record.texture = NoUiTexture;
    }

    for (const AssetId& texture : record.heldTextures) {
        ReleaseDependency(texture);
    }

    record.heldTextures.Clear();

    if (record.cacheHeld) {
        record.cacheHeld = false;
        if (auto released = ReleaseCache(asset, record); !released) {
            Log::Warning(LogUiAssetBrushes, "UI asset {Asset} cache release failed: {Error}", asset,
                         ErrorCodeName(released.Error()));
        }
    }
}

void UiAssetBrushes::ReleaseRecord(AssetId asset) noexcept {
    Record* record = FindRecord(asset);
    if (record == nullptr) {
        return;
    }

    ReleaseResources(asset, *record);
    (void)records_.Erase(asset);
}

void UiAssetBrushes::Fail(AssetId asset, Record& record, ErrorCode error, const char* reason,
                          AssetId texture) noexcept {
    record.status = UiAssetStatus::Failed;
    record.error = error;
    // 새 판이 실패하면 옛 판의 id를 더 쓰지 않는다(옛 자원은 곧 놓인다).
    if (!record.material.IsNull()) {
        renderer_.ReleaseMaterial(record.material);
        record.material = NoUiMaterial;
    }

    if (!record.texture.IsNull()) {
        renderer_.ReleaseTexture(record.texture);
        record.texture = NoUiTexture;
    }

    // 실행 중에 만든 머티리얼은 값을 고칠 때마다 다시 보고, render target에 그릴 때마다 사본을
    // 만든다. 키가 아니라 원본마다 한 번 알린다.
    if (!record.runtimeMaterial.IsNull()) {
        if (runtimeMaterials_ == nullptr ||
            runtimeMaterials_->NoteReported(record.runtimeMaterial, ProblemOf(reason, texture))) {
            Log::Warning(LogUiAssetBrushes,
                         "UI runtime material of {Asset} {Reason}: {Error} (texture {Texture})",
                         runtimeMaterials_ != nullptr
                             ? runtimeMaterials_->ParentOf(record.runtimeMaterial)
                             : AssetId{},
                         StringView(reason), ErrorCodeName(error), texture);
        }

        return;
    }

    // 실패는 키마다 한 번 알린다(기록은 마지막 lease까지 남아 다시 읽지 않는다 — 조용한 대체 없음).
    if (texture.IsNull()) {
        Log::Warning(LogUiAssetBrushes, "UI asset {Asset} {Reason}: {Error}", asset,
                     StringView(reason), ErrorCodeName(error));
    } else {
        Log::Warning(LogUiAssetBrushes,
                     "UI material asset {Asset} texture {Texture} {Reason}: {Error}", asset,
                     texture, StringView(reason), ErrorCodeName(error));
    }
}

bool UiAssetBrushes::NeedsTextureUpdate(const Record& record) const noexcept {
    if (record.kind != UiAssetKind::Texture || !record.cacheHeld) {
        return false;
    }

    if (record.status == UiAssetStatus::Loading) {
        return true;
    }

    TextureRenderInfo info;
    if (!textures_.Find(record.source, info)) {
        return false;
    }

    // 그리고 있는 텍스처는 상주 mip이 바뀌어도 다시 그려야 한다. handle은 그대로다.
    const bool mipsChanged =
        record.status == UiAssetStatus::Ready && info.baseMip != record.seenBaseMip;
    return !(info.handle == record.seenHandle) || info.state != record.seenState || mipsChanged;
}

void UiAssetBrushes::FollowTextureContent(Record& record) noexcept {
    TextureRenderInfo info;
    if (record.kind != UiAssetKind::Texture || record.status != UiAssetStatus::Ready ||
        !record.cacheHeld || !textures_.Find(record.source, info) ||
        info.contentRevision == record.contentRevision) {
        return;
    }

    record.contentRevision = info.contentRevision;
    renderer_.NoteTextureContentChanged(record.texture);
}

bool UiAssetBrushes::UpdateTexture(AssetId asset, Record& record) noexcept {
    TextureRenderInfo info;
    if (!textures_.Find(record.source, info)) {
        Fail(asset, record, ErrorCode::NotFound, "lost its texture cache entry");
        return true;
    }

    if (info.state == TextureRenderState::Loading || info.state == TextureRenderState::Uploading) {
        return false;
    }

    record.seenHandle = info.handle;
    record.seenState = info.state;
    record.seenBaseMip = info.baseMip;
    if (info.state == TextureRenderState::Failed) {
        Fail(asset, record,
             info.error == ErrorCode::None ? ErrorCode::DependencyFailed : info.error,
             "texture could not be loaded or uploaded");
        return true;
    }

    if (info.state == TextureRenderState::CpuPlaceholder) {
        Fail(asset, record, ErrorCode::Unsupported,
             "is a CPU-only texture and has no device texture for UI drawing");
        return true;
    }

    // UI 셰이더는 2D 텍스처만 읽는다.
    if (info.dimension != graphics::TextureDimension::Texture2D) {
        Fail(asset, record, ErrorCode::InvalidArgument, "is not a 2D texture");
        return true;
    }

    if (!ReadsAsFloat(info)) {
        Fail(asset, record, ErrorCode::InvalidArgument,
             "has an integer format that UI shaders cannot sample");
        return true;
    }

    // 거리장은 R16Float 한 채널이다(쿠킹 검증 TexturePlatformData::Validate가 막는 조합이라, 오면
    // 읽은 데이터가 깨진 것이다 — 유리 셰이더가 다른 형식을 거리로 읽지 않게).
    const TextureDistanceFieldMeta& field = info.distanceField;
    if (field.spread != 0 && info.format != graphics::PixelFormat::R16Float) {
        Fail(asset, record, ErrorCode::CorruptData,
             "has distance field metadata but is not an R16Float texture");
        return true;
    }

    // 새 판은 같은 UI id로 옮긴다. 이 텍스처를 쓰는 brush와 동적 인스턴스가 따라간다. mip만
    // 바뀌어도 부른다. 그래야 창과 보관 표면이 다시 그린다.
    const ui::UiTextureSampling sampling = SamplingOf(info.compression);
    if (!record.texture.IsNull()) {
        if (auto replaced = renderer_.UpdateExternalTexture(record.texture, info.handle, info.width,
                                                            info.height, sampling);
            !replaced) {
            Fail(asset, record, replaced.Error(),
                 "new version could not be registered with the UI renderer");
            return true;
        }
    } else {
        auto registered =
            renderer_.RegisterExternalTexture(info.handle, info.width, info.height, sampling);
        if (!registered) {
            Fail(asset, record, registered.Error(), "could not be registered with the UI renderer");
            return true;
        }

        record.texture = registered.Value();
    }

    record.contentRevision = info.contentRevision;
    record.size = {static_cast<float>(info.width), static_cast<float>(info.height)};
    record.distanceField = {
        .spread = field.spread,
        .contentSize = {static_cast<float>(field.contentSizeX),
                        static_cast<float>(field.contentSizeY)},
    };
    record.error = ErrorCode::None;
    record.status = UiAssetStatus::Ready;
    return true;
}

bool UiAssetBrushes::NeedsMaterialUpdate(AssetId asset, const Record& record) const noexcept {
    if (record.kind != UiAssetKind::Material || !record.cacheHeld) {
        return false;
    }

    if (record.status == UiAssetStatus::Loading) {
        return true;
    }

    if (HasNewMaterialValues(asset, record)) {
        return true;
    }

    for (const AssetId& texture : record.heldTextures) {
        const Record* slot = FindRecord(texture);
        if (slot != nullptr && slot->changed) {
            return true;
        }
    }

    return false;
}

bool UiAssetBrushes::FindMaterial(AssetId asset, const Record& record,
                                  MaterialRenderInfo& out) const noexcept {
    if (record.runtimeMaterial.IsNull()) {
        return materials_.Find(asset, out);
    }

    return runtimeMaterials_ != nullptr && runtimeMaterials_->Find(record.runtimeMaterial, out);
}

bool UiAssetBrushes::AreValuesRejected(const Record& record) const noexcept {
    if (record.runtimeMaterial.IsNull() || runtimeMaterials_ == nullptr) {
        return false;
    }

    const auto latest = runtimeMaterials_->CheckLatest(record.runtimeMaterial);
    return !latest && latest.Error() == ErrorCode::DependencyFailed;
}

bool UiAssetBrushes::HasNewMaterialValues(AssetId asset, const Record& record) const noexcept {
    MaterialRenderInfo info;
    if (!FindMaterial(asset, record, info)) {
        return false;
    }

    return info.version != record.seenVersion ||
           (!record.runtimeMaterial.IsNull() &&
            (runtimeMaterials_->ValuesRevision(record.runtimeMaterial) != record.seenValues ||
             AreValuesRejected(record) != record.valuesRejected));
}

Result<void> UiAssetBrushes::ListTextures(const MaterialRenderInfo& info, bool isRuntime,
                                          Array<AssetId>& textures) const noexcept {
    const usize count = info.textureAssets.Size();
    if (auto sized = textures.TryResize(count); !sized) {
        return sized;
    }

    // 런타임 머티리얼은 셰이더가 읽는 칸만 본다. 텍스처를 바꾼 파라미터의 부모 텍스처도 표에 남아
    // 있는데, 그것을 읽지 못했다고 실패하거나 기다리면 안 된다.
    Array<bool> read(allocator_);
    if (auto sized = read.TryResize(count); !sized) {
        return sized;
    }

    for (bool& slot : read) {
        slot = !isRuntime;
    }

    for (const material::MaterialArtifact& artifact : info.desc->artifacts) {
        for (usize slot = 0; slot < artifact.textures.Size(); ++slot) {
            const uint32 texture =
                material::MaterialTextureReference(artifact, info.desc->parameters, slot);
            if (material::ReadsReferencedTextures(artifact.textures[slot].kind) &&
                texture < count) {
                read[texture] = true;
            }
        }
    }

    for (usize index = 0; index < count; ++index) {
        textures[index] = AssetId{};
        if (!read[index]) {
            continue;
        }

        // 캐시가 요청하지 못한 칸은 조용히 빈 칸으로 그리지 않는다(41.16절 6항).
        if (info.textureErrors[index] != ErrorCode::None) {
            return Result<void>::Failure(info.textureErrors[index]);
        }

        textures[index] = info.textureAssets[index];
        if (index >= info.renderTargets.Size() || !textures[index].IsNull()) {
            continue;
        }

        // 여기서부터 런타임 머티리얼의 칸이다. 에셋도 render target도 아닌데 텍스처가 있으면 렌더
        // lane에 직접 만든 것이라 UI id가 없다.
        if (!info.renderTargets[index].IsNull()) {
            textures[index] = AssetId{UiAssetKeyOf(info.renderTargets[index]).id};
        } else if (index < info.desc->textures.Size() && !info.desc->textures[index].IsNull()) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    return Result<void>::Success();
}

void UiAssetBrushes::DropUnusedTextures(Record& record, Span<const AssetId> textures) noexcept {
    for (usize index = record.heldTextures.Size(); index > 0; --index) {
        const AssetId held = record.heldTextures[index - 1];
        bool used = false;
        for (const AssetId& texture : textures) {
            used = used || texture == held;
        }

        if (!used) {
            (void)record.heldTextures.TryRemoveAtSwap(index - 1);
            ReleaseDependency(held);
        }
    }
}

bool UiAssetBrushes::HoldTextures(AssetId asset, Record& record,
                                  Span<const AssetId> textures) noexcept {
    for (const AssetId& texture : textures) {
        if (texture.IsNull() || record.heldTextures.Contains(texture)) {
            continue;
        }

        // 자리를 먼저 잡는다(잡은 사용을 적지 못하면 놓을 수 없다).
        Result<void> held = record.heldTextures.TryEnsureCapacity(record.heldTextures.Size() + 1);
        if (held) {
            held = AcquireDependency(texture);
        }

        // 첫 실패 뒤 칸은 잡지 않는다(Warning은 키마다 한 번).
        if (!held) {
            Fail(asset, record, held.Error(), "could not hold", texture);
            return false;
        }

        (void)record.heldTextures.TryPushBack(texture);
        // 캐시가 이미 읽은 텍스처는 곧바로 Ready다. 새 판의 머티리얼이 한 프레임 늦지 않는다.
        Record* slot = FindRecord(texture);
        if (slot != nullptr && NeedsTextureUpdate(*slot)) {
            (void)UpdateTexture(texture, *slot);
        }
    }

    return true;
}

bool UiAssetBrushes::UpdateMaterial(AssetId asset, Record& record) noexcept {
    MaterialRenderInfo info;
    if (!FindMaterial(asset, record, info)) {
        Fail(asset, record, ErrorCode::NotFound, "lost its material cache entry");
        return true;
    }

    const bool isRuntime = !record.runtimeMaterial.IsNull();
    // 판정이 끝나면 다음에 값이 바뀔 때까지 다시 보지 않는다.
    const uint64 values = isRuntime ? runtimeMaterials_->ValuesRevision(record.runtimeMaterial) : 0;
    const bool rejected = AreValuesRejected(record);
    const auto settle = [&]() noexcept {
        record.seenVersion = info.version;
        record.seenValues = values;
        record.valuesRejected = rejected;
    };
    if (info.state == MaterialRenderState::Loading ||
        info.state == MaterialRenderState::WaitingTextures) {
        // 저장소에서 지웠으면 기다려도 오지 않는다. 그리던 것은 마지막 값으로 남고, 첫 값을 만들기
        // 전이면 실패다.
        const auto latest = isRuntime ? runtimeMaterials_->CheckLatest(record.runtimeMaterial)
                                      : Result<void>::Success();
        if (latest || latest.Error() != ErrorCode::NotFound) {
            return false;
        }

        settle();
        if (record.status != UiAssetStatus::Loading) {
            return false;
        }

        Fail(asset, record, ErrorCode::NotFound, "was released before it could be drawn");
        return true;
    }

    // 이미 실패한 런타임 머티리얼이 같은 오류로 남으면 다시 알리지 않는다(값은 프레임마다 바뀔 수
    // 있다).
    const auto fail = [&](ErrorCode error, const char* reason, AssetId texture = {}) noexcept {
        settle();
        if (isRuntime && record.status == UiAssetStatus::Failed && record.error == error) {
            return false;
        }

        Fail(asset, record, error, reason, texture);
        return true;
    };
    if (info.state == MaterialRenderState::Failed) {
        return fail(info.error == ErrorCode::None ? ErrorCode::DependencyFailed : info.error,
                    "material could not be resolved");
    }

    if (info.desc == nullptr || info.textureAssets.Size() != info.desc->referencedTextureCount ||
        info.textureErrors.Size() != info.textureAssets.Size()) {
        return fail(ErrorCode::CorruptData, "material cache description is inconsistent");
    }

    if (rejected) {
        return fail(ErrorCode::DependencyFailed, "has a texture value that cannot be used");
    }

    Array<AssetId> textures(allocator_);
    if (auto listed = ListTextures(info, isRuntime, textures); !listed) {
        return fail(listed.Error(), "has a texture slot that the UI cannot use");
    }

    if (!HoldTextures(asset, record, textures.View())) {
        settle();
        return true;
    }

    Array<UiTextureId> textureIds(allocator_);
    if (!textureIds.TryResize(textures.Size())) {
        return fail(ErrorCode::OutOfMemory, "could not size its texture table");
    }

    for (usize index = 0; index < textures.Size(); ++index) {
        const AssetId texture = textures[index];
        textureIds[index] = NoUiTexture;
        if (texture.IsNull()) {
            continue;
        }

        const Record* slot = FindRecord(texture);
        if (slot == nullptr) {
            return fail(ErrorCode::NotFound, "lost a texture record", texture);
        }

        // 새 판이 아직 읽는 텍스처를 쓰면 보이던 판을 그대로 둔다(seenVersion이 옛 값이라 다음
        // Update가 다시 본다).
        if (slot->status == UiAssetStatus::Loading) {
            return false;
        }

        // 하나라도 Failed면 머티리얼도 Failed다(41.16절 6항 — UI는 에셋 하나를 통째로 쓴다).
        if (slot->status == UiAssetStatus::Failed) {
            return fail(slot->error, "failed", texture);
        }

        textureIds[index] = slot->texture;
    }

    const bool sameVersion =
        record.status == UiAssetStatus::Ready && record.seenVersion == info.version;
    const bool sameValues = record.seenValues == values && record.textureIds == textureIds;
    settle();
    // 칸 텍스처의 handle만 바뀌었다. 렌더러가 id를 따라가므로 머티리얼은 그대로다.
    if (sameVersion && sameValues) {
        return false;
    }

    // 값만 바뀐 런타임 머티리얼이다. 번호를 지키므로 그리는 쪽은 아무것도 다시 하지 않는다.
    if (isRuntime && sameVersion &&
        renderer_.UpdateMaterial(record.material, info.desc->parameters, textureIds.View())) {
        record.textureIds = Move(textureIds);
        DropUnusedTextures(record, textures.View());
        return false;
    }

    UiMaterialDesc desc;
    if (auto made = MakeUiMaterialDesc(*info.desc, textureIds.View(), desc); !made) {
        return fail(made.Error(), "description could not be made");
    }

    auto created = renderer_.CreateMaterial(desc);
    if (!created) {
        return fail(created.Error(), "could not be registered with the UI renderer");
    }

    if (!record.material.IsNull()) {
        renderer_.ReleaseMaterial(record.material);
    }

    record.material = created.Value();
    record.textureIds = Move(textureIds);
    if (isRuntime) {
        DropUnusedTextures(record, textures.View());
    }

    record.error = ErrorCode::None;
    record.status = UiAssetStatus::Ready;
    return true;
}

bool UiAssetBrushes::Update() noexcept {
    if (IsShutDown()) {
        return false;
    }

    // 이번 프레임에 바꾼 값을 바로 그린다.
    if (runtimeRecords_ != 0) {
        runtimeMaterials_->Update();
    }

    bool changed = false;
    // 텍스처를 먼저 진행한다 — 같은 Update에서 머티리얼이 Ready 텍스처를 본다.
    records_.ForEach([&](const AssetId& asset, UniquePtr<Record>& record) noexcept {
        record->changed = NeedsTextureUpdate(*record) && UpdateTexture(asset, *record);
        FollowTextureContent(*record);
        // lease 없는 의존 전용 기록의 변화는 그 머티리얼이 바뀔 때 알린다(아래 — 같은 Update).
        changed = changed || (record->changed && record->leases > 0);
    });

    // 머티리얼은 순회 밖에서 진행한다(칸 텍스처를 잡으면 표에 기록이 더해진다).
    bool queued = true;
    pendingMaterials_.Clear();
    records_.ForEach([&](const AssetId& asset, UniquePtr<Record>& record) noexcept {
        if (NeedsMaterialUpdate(asset, *record)) {
            queued = pendingMaterials_.TryPushBack(asset).IsOk() && queued;
        }
    });
    if (!queued) {
        Log::Error(LogUiAssetBrushes, "UI materials could not be queued for an update (out of "
                                      "memory); this is tried again next frame");
    }

    for (const AssetId& asset : pendingMaterials_) {
        // 기록은 UniquePtr라 표에 더해도 그 자리에 있다.
        if (Record* record = FindRecord(asset)) {
            changed = UpdateMaterial(asset, *record) || changed;
        }
    }

    bool loading = !queued;
    records_.ForEach([&](const AssetId& asset, const UniquePtr<Record>& record) noexcept {
        loading = loading || record->status == UiAssetStatus::Loading;
        // 새 판을 기다리는 머티리얼도 다음 프레임에 다시 본다.
        if (!loading && record->kind == UiAssetKind::Material && record->cacheHeld) {
            loading = HasNewMaterialValues(asset, *record);
        }
    });
    if (changed) {
        ++revision_;
    }

    return loading;
}

void UiAssetBrushes::Shutdown() noexcept {
    if (IsShutDown()) {
        return;
    }

    // 표지를 먼저 놓는다 — 아래에서 자원을 놓는 동안 풀리는 lease가 OnRelease를 부르지 않게.
    ShutdownLifetime();
    // 머티리얼 먼저(그 칸 텍스처 의존을 놓는다), 그다음 텍스처다.
    records_.ForEach([&](const AssetId& asset, UniquePtr<Record>& record) noexcept {
        if (record->kind == UiAssetKind::Material) {
            if (!record->material.IsNull()) {
                renderer_.ReleaseMaterial(record->material);
                record->material = NoUiMaterial;
            }

            if (record->cacheHeld) {
                record->cacheHeld = false;
                (void)ReleaseCache(asset, *record);
            }

            record->heldTextures.Clear();
        }
    });
    records_.ForEach([&](const AssetId& asset, UniquePtr<Record>& record) noexcept {
        if (record->kind == UiAssetKind::Texture) {
            if (!record->texture.IsNull()) {
                renderer_.ReleaseTexture(record->texture);
                record->texture = NoUiTexture;
            }

            if (record->cacheHeld) {
                record->cacheHeld = false;
                (void)ReleaseCache(asset, *record);
            }
        }
    });
    records_.Clear();
    ++revision_;
}

} // namespace rocks::ui
