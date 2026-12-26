#include <UiWorld/UiAssetBrushes.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Meta/GeneratedType.h>
#include <Texture/Texture.generated.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.h>
#include <UiWorld/MakeUiMaterialDesc.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiAssetBrushes{"UiWorld.AssetBrushes"};

// 실행 중 render target의 키가 갖는 앞 32 bit다("RTGT"). 나머지는 저장소 번호, slot, 세대다.
constexpr uint64 RuntimeTargetKeyTag = 0x52544754u;
constexpr uint32 KeyHalfBits = 32;

// Update가 도는 수다: 칸 텍스처를 잡는 한 번과, 잡은 텍스처로 머티리얼을 만드는 한 번.
constexpr uint32 UpdatePasses = 2;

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
      textures_(textures), materials_(materials), renderer_(renderer), records_(allocator) {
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

    // desc는 캐시의 그 판을 빌린다. 새 판으로 바뀌었으면 다음 Update가 다시 만든 뒤에 받는다.
    MaterialRenderInfo info;
    if (!materials_.Find(AssetOf(key), info) || info.version != record->version) {
        return ResultType::Failure(ErrorCode::NotReady);
    }

    return MaterialBrush::TryCreate(renderer_, record->desc, allocator_);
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

    if (record.texturesHeld) {
        record.texturesHeld = false;
        for (const AssetId& texture : record.textureAssets) {
            if (!texture.IsNull()) {
                ReleaseDependency(texture);
            }
        }
    }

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

bool UiAssetBrushes::UpdateTexture(AssetId asset, Record& record) noexcept {
    TextureRenderInfo info;
    if (!textures_.Find(record.source, info)) {
        Fail(asset, record, ErrorCode::NotFound, "lost its texture cache entry");
        return true;
    }

    // 실패해도 적는다 — 같은 장치 텍스처를 프레임마다 다시 판정하지 않는다.
    record.handle = info.handle;

    switch (info.state) {
    case TextureRenderState::Loading:
    case TextureRenderState::Uploading:
        return false;
    case TextureRenderState::Failed:
        Fail(asset, record,
             info.error == ErrorCode::None ? ErrorCode::DependencyFailed : info.error,
             "texture could not be loaded or uploaded");
        return true;
    case TextureRenderState::CpuPlaceholder:
        Fail(asset, record, ErrorCode::Unsupported,
             "is a CPU-only texture and has no device texture for UI drawing");
        return true;
    case TextureRenderState::Ready:
        break;
    }

    if (!CheckDrawable(asset, record, info)) {
        return true;
    }

    auto registered = renderer_.RegisterExternalTexture(info.handle, info.width, info.height);
    if (!registered) {
        Fail(asset, record, registered.Error(), "could not be registered with the UI renderer");
        return true;
    }

    record.texture = registered.Value();
    CopyTextureInfo(info, record);
    record.status = UiAssetStatus::Ready;
    record.error = ErrorCode::None;
    return true;
}

bool UiAssetBrushes::CheckDrawable(AssetId asset, Record& record,
                                   const TextureRenderInfo& info) noexcept {
    // UI 셰이더는 2D 텍스처만 읽는다.
    if (info.dimension != graphics::TextureDimension::Texture2D) {
        Fail(asset, record, ErrorCode::InvalidArgument, "is not a 2D texture");
        return false;
    }

    if (!ReadsAsFloat(info)) {
        Fail(asset, record, ErrorCode::InvalidArgument,
             "has an integer format that UI shaders cannot sample");
        return false;
    }

    // 거리장은 R16Float 한 채널이다(쿠킹 검증 TexturePlatformData::Validate가 막는 조합이라, 오면
    // 읽은 데이터가 깨진 것이다 — 유리 셰이더가 다른 형식을 거리로 읽지 않게).
    if (info.distanceField.spread != 0 && info.format != graphics::PixelFormat::R16Float) {
        Fail(asset, record, ErrorCode::CorruptData,
             "has distance field metadata but is not an R16Float texture");
        return false;
    }

    return true;
}

void UiAssetBrushes::CopyTextureInfo(const TextureRenderInfo& info, Record& record) noexcept {
    record.handle = info.handle;
    record.contentRevision = info.contentRevision;
    record.size = {static_cast<float>(info.width), static_cast<float>(info.height)};
    record.distanceField = {
        .spread = info.distanceField.spread,
        .contentSize = {static_cast<float>(info.distanceField.contentSizeX),
                        static_cast<float>(info.distanceField.contentSizeY)},
    };
}

bool UiAssetBrushes::FollowTexture(AssetId asset, Record& record) noexcept {
    TextureRenderInfo info;
    if (!textures_.Find(record.source, info)) {
        return false;
    }

    if (record.status == UiAssetStatus::Failed) {
        // 실패한 뒤에 캐시가 다른 장치 텍스처를 내면(다시 저장, 모양 바꾸기) 새로 판정한다.
        return info.state == TextureRenderState::Ready && info.handle != record.handle &&
               UpdateTexture(asset, record);
    }

    if (info.handle == record.handle) {
        if (info.contentRevision != record.contentRevision) {
            record.contentRevision = info.contentRevision;
            renderer_.NoteTextureContentChanged(record.texture);
        }

        return false;
    }

    // 캐시는 새 판을 다 만든 뒤에 바꾼다. GPU에 올리지 않는 텍스처로 다시 저장했으면 장치 텍스처가
    // 없는 판이 온다.
    bool isDrawable = false;
    if (info.state != TextureRenderState::Ready) {
        Fail(asset, record, ErrorCode::Unsupported, "no longer has a device texture");
    } else {
        isDrawable = CheckDrawable(asset, record, info);
    }

    if (isDrawable) {
        if (auto replaced = renderer_.ReplaceExternalTexture(record.texture, info.handle,
                                                             info.width, info.height);
            !replaced) {
            Fail(asset, record, replaced.Error(), "could not follow its new device texture");
            isDrawable = false;
        }
    }

    if (!isDrawable) {
        // 옛 장치 텍스처는 곧 놓인다. id를 남기면 놓은 handle을 그린다.
        renderer_.ReleaseTexture(record.texture);
        record.texture = NoUiTexture;
        record.handle = info.handle;
        return true;
    }

    const Vec2 size = record.size;
    const UiAssetDistanceField distanceField = record.distanceField;
    CopyTextureInfo(info, record);
    return size != record.size || distanceField != record.distanceField;
}

bool UiAssetBrushes::FollowMaterial(AssetId asset, Record& record,
                                    Array<AssetId>& replaced) noexcept {
    MaterialRenderInfo info;
    if (!materials_.Find(asset, info) || info.state != MaterialRenderState::Ready) {
        return false;
    }

    // 머티리얼을 다시 저장했다. 칸 텍스처가 달라졌을 수 있어 표부터 다시 만든다. 옛 칸은 새 칸을
    // 잡은 뒤에 놓는다(둘 다 쓰는 텍스처를 놓았다 다시 읽지 않게).
    const bool isUnstarted = record.status == UiAssetStatus::Loading && !record.texturesHeld;
    if (info.version != record.version && !isUnstarted) {
        if (record.texturesHeld) {
            if (auto queued = replaced.TryAppend(record.textureAssets.View()); !queued) {
                // 다음 Update에 다시 한다.
                return false;
            }

            record.texturesHeld = false;
        }

        RestartMaterial(record);
        return true;
    }

    if (record.status == UiAssetStatus::Loading) {
        return false;
    }

    if (record.status == UiAssetStatus::Failed) {
        // 칸 텍스처 때문에 실패했고 그 텍스처가 다시 그릴 수 있게 됐다.
        const Record* cause =
            record.failedTexture.IsNull() ? nullptr : FindRecord(record.failedTexture);
        if (cause == nullptr || cause->status == UiAssetStatus::Failed) {
            return false;
        }

        RestartMaterial(record);
        return true;
    }

    for (const AssetId& texture : record.textureAssets) {
        const Record* slot = texture.IsNull() ? nullptr : FindRecord(texture);
        if (slot != nullptr && slot->status == UiAssetStatus::Failed) {
            RestartMaterial(record);
            Fail(asset, record, slot->error, "failed", texture);
            record.failedTexture = texture;
            return true;
        }
    }

    return false;
}

void UiAssetBrushes::RestartMaterial(Record& record) noexcept {
    if (!record.material.IsNull()) {
        renderer_.ReleaseMaterial(record.material);
        record.material = NoUiMaterial;
    }

    record.status = UiAssetStatus::Loading;
    record.error = ErrorCode::None;
    record.failedTexture = AssetId{};
}

bool UiAssetBrushes::UpdateMaterial(AssetId asset, Record& record, bool& holdTextures) noexcept {
    MaterialRenderInfo info;
    if (!materials_.Find(asset, info)) {
        Fail(asset, record, ErrorCode::NotFound, "lost its material cache entry");
        return true;
    }

    switch (info.state) {
    case MaterialRenderState::Loading:
    case MaterialRenderState::WaitingTextures:
        return false;
    case MaterialRenderState::Failed:
        Fail(asset, record,
             info.error == ErrorCode::None ? ErrorCode::DependencyFailed : info.error,
             "material could not be resolved");
        return true;
    case MaterialRenderState::Ready:
        break;
    }

    record.version = info.version;
    if (info.desc == nullptr || info.textureAssets.Size() != info.desc->referencedTextureCount ||
        info.textureErrors.Size() != info.textureAssets.Size()) {
        Fail(asset, record, ErrorCode::CorruptData, "material cache description is inconsistent");
        return true;
    }

    // 캐시가 요청하지 못한 칸은 조용히 빈 칸으로 그리지 않는다(41.16절 6항 — 하나라도 실패면
    // Failed).
    for (const ErrorCode error : info.textureErrors) {
        if (error != ErrorCode::None) {
            Fail(asset, record, error, "has a texture slot that could not be requested");
            return true;
        }
    }

    // 칸 텍스처 기록은 이 순회 밖에서 잡는다(표에 기록을 더하면 순회가 깨진다).
    if (!record.texturesHeld) {
        holdTextures = true;
        return false;
    }

    if (!record.textureIds.TryResize(record.textureAssets.Size())) {
        Fail(asset, record, ErrorCode::OutOfMemory, "could not size its texture table");
        return true;
    }

    for (usize index = 0; index < record.textureAssets.Size(); ++index) {
        const AssetId texture = record.textureAssets[index];
        record.textureIds[index] = NoUiTexture;
        if (texture.IsNull()) {
            continue;
        }

        const Record* slot = FindRecord(texture);
        if (slot == nullptr) {
            Fail(asset, record, ErrorCode::NotFound, "lost a texture record", texture);
            return true;
        }

        if (slot->status == UiAssetStatus::Loading) {
            return false;
        }

        // 하나라도 Failed면 머티리얼도 Failed다(41.16절 6항 — UI는 에셋 하나를 통째로 쓴다).
        if (slot->status == UiAssetStatus::Failed) {
            Fail(asset, record, slot->error, "failed", texture);
            record.failedTexture = texture;
            return true;
        }

        record.textureIds[index] = slot->texture;
    }

    if (auto made = MakeUiMaterialDesc(*info.desc, record.textureIds.View(), record.desc); !made) {
        Fail(asset, record, made.Error(), "description could not be made");
        return true;
    }

    auto created = renderer_.CreateMaterial(record.desc);
    if (!created) {
        Fail(asset, record, created.Error(), "could not be registered with the UI renderer");
        return true;
    }

    record.material = created.Value();
    record.status = UiAssetStatus::Ready;
    return true;
}

bool UiAssetBrushes::UpdateTextures() noexcept {
    bool changed = false;
    records_.ForEach([&](const AssetId& asset, UniquePtr<Record>& record) noexcept {
        if (record->kind != UiAssetKind::Texture || !record->cacheHeld) {
            return;
        }

        const bool isUpdated = record->status == UiAssetStatus::Loading
                                   ? UpdateTexture(asset, *record)
                                   : FollowTexture(asset, *record);
        // lease 없는 의존 전용 기록의 변화는 그 머티리얼이 바뀔 때 알린다(같은 Update). 머티리얼이
        // 그대로면 배치에 영향이 없고, 다시 그리기는 텍스처의 내용 번호가 알린다.
        changed = changed || (isUpdated && record->leases > 0);
    });
    return changed;
}

bool UiAssetBrushes::UpdateMaterials(Array<AssetId>& holds, Array<AssetId>& replaced) noexcept {
    bool changed = false;
    records_.ForEach([&](const AssetId& asset, UniquePtr<Record>& record) noexcept {
        if (record->kind != UiAssetKind::Material || !record->cacheHeld) {
            return;
        }

        // 다시 만들기로 한 머티리얼은 바로 이어서 진행한다.
        changed = FollowMaterial(asset, *record, replaced) || changed;
        if (record->status != UiAssetStatus::Loading) {
            return;
        }

        bool hold = false;
        changed = UpdateMaterial(asset, *record, hold) || changed;
        if (hold && !holds.TryPushBack(asset)) {
            Fail(asset, *record, ErrorCode::OutOfMemory, "could not queue its textures");
            changed = true;
        }
    });
    return changed;
}

bool UiAssetBrushes::HoldTextures(Span<const AssetId> holds) noexcept {
    bool changed = false;
    for (const AssetId& asset : holds) {
        Record* record = FindRecord(asset);
        MaterialRenderInfo info;
        if (record == nullptr || !materials_.Find(asset, info)) {
            continue;
        }

        record->textureAssets.Clear();
        if (auto copied = record->textureAssets.TryAppend(info.textureAssets); !copied) {
            Fail(asset, *record, copied.Error(), "could not copy its texture table");
            changed = true;
            continue;
        }

        record->texturesHeld = true;
        bool failed = false;
        for (AssetId& texture : record->textureAssets) {
            if (texture.IsNull()) {
                continue;
            }

            // 첫 실패 뒤 칸은 잡지 않는다(Warning은 키마다 한 번). 잡지 못한 칸은 놓을 때 건너뛰게
            // null로 바꾼다. 기록은 UniquePtr라 표에 더해도 record는 그대로다.
            if (failed) {
                texture = AssetId{};
                continue;
            }

            if (auto held = AcquireDependency(texture); !held) {
                Fail(asset, *record, held.Error(), "could not hold", texture);
                texture = AssetId{};
                failed = true;
                changed = true;
            }
        }
    }

    return changed;
}

bool UiAssetBrushes::Update() noexcept {
    if (IsShutDown()) {
        return false;
    }

    // 텍스처를 먼저 진행한다 — 같은 Update에서 머티리얼이 Ready 텍스처를 본다. 칸 텍스처를 잡은
    // 머티리얼이 있으면 한 번 더 돈다: 이미 올라간 텍스처면 같은 Update에서 Ready가 되어, 다시
    // 저장한 머티리얼이 한 프레임 비지 않는다. 표를 도는 동안에는 기록을 더하거나 지우지 못하므로
    // 잡기와 놓기는 순회 뒤에 한다.
    bool changed = false;
    Array<AssetId> holds(allocator_);
    Array<AssetId> replaced(allocator_);
    for (uint32 pass = 0; pass < UpdatePasses; ++pass) {
        changed = UpdateTextures() || changed;
        holds.Clear();
        changed = UpdateMaterials(holds, replaced) || changed;
        if (holds.IsEmpty()) {
            break;
        }

        changed = HoldTextures(holds.View()) || changed;
    }

    for (const AssetId& texture : replaced) {
        if (!texture.IsNull()) {
            ReleaseDependency(texture);
        }
    }

    bool loading = false;
    records_.ForEach([&](const AssetId&, const UniquePtr<Record>& record) noexcept {
        loading = loading || record->status == UiAssetStatus::Loading;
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

            record->texturesHeld = false;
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
