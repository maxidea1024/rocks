#include <UiWorld/UiAssetBrushes.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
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
constexpr uint32 KeyHalfBits = 32;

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
    if (target.IsNull()) {
        return {};
    }

    UiAssetKey key;
    key.id.high = (RuntimeTargetKeyTag << KeyHalfBits) | target.store;
    key.id.low = (static_cast<uint64>(target.slot.index) << KeyHalfBits) | target.slot.generation;
    return key;
}

RuntimeRenderTargetId RuntimeRenderTargetOf(UiAssetKey key) noexcept {
    if ((key.id.high >> KeyHalfBits) != RuntimeTargetKeyTag) {
        return {};
    }

    RuntimeRenderTargetId target;
    target.store = static_cast<uint32>(key.id.high);
    target.slot.index = static_cast<uint32>(key.id.low >> KeyHalfBits);
    target.slot.generation = static_cast<uint32>(key.id.low);
    return target;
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

    if (record->status != UiAssetStatus::Ready || record->kind != UiAssetKind::Material) {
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
    // 에셋이 먼저다. 매니페스트에 없는 키만 실행 중 render target으로 읽는다.
    const RuntimeRenderTargetId runtime =
        entry == nullptr ? RuntimeRenderTargetOf(key) : RuntimeRenderTargetId{};
    UiAssetKind kind = entry ? KindOf(types_, entry->type) : UiAssetKind::Unknown;
    RenderTargetRef source = asset;
    if (!runtime.IsNull()) {
        kind = UiAssetKind::Texture;
        source = runtime;
    }

    auto created = CreateRecord(asset, kind, source);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    Record& record = *created.Value();
    record.leases = 1;
    if (entry == nullptr && runtime.IsNull()) {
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
    if (auto inserted = records_.Insert(asset, Move(made.Value())); !inserted) {
        return ResultType::Failure(inserted.Error());
    }

    // 캐시 사용을 잡는다. 요청 실패는 그 오류로 Failed다(기록은 남아 다시 읽지 않는다).
    Result<void> acquired = Result<void>::Success();
    if (kind == UiAssetKind::Texture) {
        acquired = textures_.Acquire(source);
    } else if (kind == UiAssetKind::Material) {
        acquired = materials_.Acquire(asset);
    } else {
        return ResultType::Success(record);
    }

    if (!acquired) {
        Fail(asset, *record, acquired.Error(), "could not be requested");
    } else {
        record->cacheHeld = true;
    }

    return ResultType::Success(record);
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

    auto created = CreateRecord(texture, UiAssetKind::Texture, texture);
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
        const Result<void> released = record.kind == UiAssetKind::Texture
                                          ? textures_.Release(record.source)
                                          : materials_.Release(asset);
        if (!released) {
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

    MaterialRenderInfo info;
    if (materials_.Find(asset, info) && info.version != record.seenVersion) {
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
    if (!materials_.Find(asset, info)) {
        Fail(asset, record, ErrorCode::NotFound, "lost its material cache entry");
        return true;
    }

    if (info.state == MaterialRenderState::Loading ||
        info.state == MaterialRenderState::WaitingTextures) {
        return false;
    }

    if (info.state == MaterialRenderState::Failed) {
        record.seenVersion = info.version;
        Fail(asset, record,
             info.error == ErrorCode::None ? ErrorCode::DependencyFailed : info.error,
             "material could not be resolved");
        return true;
    }

    if (info.desc == nullptr || info.textureAssets.Size() != info.desc->referencedTextureCount ||
        info.textureErrors.Size() != info.textureAssets.Size()) {
        record.seenVersion = info.version;
        Fail(asset, record, ErrorCode::CorruptData, "material cache description is inconsistent");
        return true;
    }

    // 캐시가 요청하지 못한 칸은 조용히 빈 칸으로 그리지 않는다(41.16절 6항 — 하나라도 실패면
    // Failed).
    for (const ErrorCode error : info.textureErrors) {
        if (error != ErrorCode::None) {
            record.seenVersion = info.version;
            Fail(asset, record, error, "has a texture slot that could not be requested");
            return true;
        }
    }

    if (!HoldTextures(asset, record, info.textureAssets)) {
        record.seenVersion = info.version;
        return true;
    }

    Array<UiTextureId> textureIds(allocator_);
    if (!textureIds.TryResize(info.textureAssets.Size())) {
        record.seenVersion = info.version;
        Fail(asset, record, ErrorCode::OutOfMemory, "could not size its texture table");
        return true;
    }

    for (usize index = 0; index < info.textureAssets.Size(); ++index) {
        const AssetId texture = info.textureAssets[index];
        textureIds[index] = NoUiTexture;
        if (texture.IsNull()) {
            continue;
        }

        const Record* slot = FindRecord(texture);
        if (slot == nullptr) {
            record.seenVersion = info.version;
            Fail(asset, record, ErrorCode::NotFound, "lost a texture record", texture);
            return true;
        }

        // 새 판이 아직 읽는 텍스처를 쓰면 보이던 판을 그대로 둔다(seenVersion이 옛 값이라 다음
        // Update가 다시 본다).
        if (slot->status == UiAssetStatus::Loading) {
            return false;
        }

        // 하나라도 Failed면 머티리얼도 Failed다(41.16절 6항 — UI는 에셋 하나를 통째로 쓴다).
        if (slot->status == UiAssetStatus::Failed) {
            record.seenVersion = info.version;
            Fail(asset, record, slot->error, "failed", texture);
            return true;
        }

        textureIds[index] = slot->texture;
    }

    // 칸 텍스처의 handle만 바뀌었다. 렌더러가 id를 따라가므로 머티리얼은 그대로다.
    if (record.status == UiAssetStatus::Ready && record.seenVersion == info.version &&
        record.textureIds == textureIds) {
        return false;
    }

    record.seenVersion = info.version;
    UiMaterialDesc desc;
    if (auto made = MakeUiMaterialDesc(*info.desc, textureIds.View(), desc); !made) {
        Fail(asset, record, made.Error(), "description could not be made");
        return true;
    }

    auto created = renderer_.CreateMaterial(desc);
    if (!created) {
        Fail(asset, record, created.Error(), "could not be registered with the UI renderer");
        return true;
    }

    if (!record.material.IsNull()) {
        renderer_.ReleaseMaterial(record.material);
    }

    record.material = created.Value();
    record.textureIds = Move(textureIds);
    record.error = ErrorCode::None;
    record.status = UiAssetStatus::Ready;
    return true;
}

bool UiAssetBrushes::Update() noexcept {
    if (IsShutDown()) {
        return false;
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
            MaterialRenderInfo info;
            loading = materials_.Find(asset, info) && info.version != record->seenVersion;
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
                (void)materials_.Release(asset);
            }

            record->heldTextures.Clear();
        }
    });
    records_.ForEach([&](const AssetId&, UniquePtr<Record>& record) noexcept {
        if (record->kind == UiAssetKind::Texture) {
            if (!record->texture.IsNull()) {
                renderer_.ReleaseTexture(record->texture);
                record->texture = NoUiTexture;
            }

            if (record->cacheHeld) {
                record->cacheHeld = false;
                (void)textures_.Release(record->source);
            }
        }
    });
    records_.Clear();
    ++revision_;
}

} // namespace rocks::ui
