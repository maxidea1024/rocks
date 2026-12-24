#include <WorldIntegration/Materials/MaterialRenderCache.h>

#include "ResolvedAssetId.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialPostProcessResolution.h>
#include <Material/MaterialWorldOffsetResolution.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/MaterialSparseVolumeTextureParameter.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Materials/MaterialProfileTable.h>
#include <WorldIntegration/Materials/MaterialTextureTable.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogMaterialRenderCache{"WorldIntegration.Materials"};

} // namespace

const char* MaterialRenderStateName(MaterialRenderState state) noexcept {
    switch (state) {
    case MaterialRenderState::Loading:
        return "Loading";
    case MaterialRenderState::WaitingTextures:
        return "WaitingTextures";
    case MaterialRenderState::Ready:
        return "Ready";
    case MaterialRenderState::Failed:
        return "Failed";
    }

    return "Unknown";
}

MaterialRenderCache::MaterialRenderCache(Allocator& allocator, AssetManager& manager,
                                         TextureRenderCache& textures) noexcept
    : allocator_(allocator), manager_(manager), textures_(textures), entries_(allocator) {
}

MaterialRenderCache::~MaterialRenderCache() noexcept {
    Shutdown();
}

Result<void> MaterialRenderCache::Acquire(AssetId material) noexcept {
    if (material.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shutDown_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (Entry* existing = entries_.Find(material)) {
        ++existing->users;
        return Result<void>::Success();
    }

    AssetRequest request;
    request.id = material;
    request.expectedType = GeneratedType<MaterialBase>::Id();
    auto ticket = manager_.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    Entry entry;
    entry.serial = nextSerial_++;
    entry.users = 1;
    entry.ticket = Move(ticket.Value());
    const uint64 serial = entry.serial;
    if (auto inserted = entries_.Insert(material, Move(entry)); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    Entry* stored = entries_.Find(material);
    auto callback = AssetReadyCallback::TryCreate(
        allocator_,
        [this, material, serial](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            OnReady(material, serial, Move(lease));
        });
    if (!callback) {
        (void)entries_.Erase(material);
        return Result<void>::Failure(callback.Error());
    }

    if (auto registered = manager_.OnReady(stored->ticket, TaskLane::Game, Move(callback.Value()));
        !registered) {
        (void)entries_.Erase(material);
        return registered;
    }

    return Result<void>::Success();
}

Result<void> MaterialRenderCache::Release(AssetId material) noexcept {
    Entry* entry = entries_.Find(material);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (--entry->users != 0) {
        return Result<void>::Success();
    }

    ReleaseTextures(*entry);
    (void)entries_.Erase(material);
    return Result<void>::Success();
}

void MaterialRenderCache::OnReady(AssetId material, uint64 serial,
                                  Result<AssetLease> lease) noexcept {
    if (shutDown_) {
        return;
    }

    Entry* entry = entries_.Find(material);
    if (entry == nullptr || entry->serial != serial) {
        return;
    }

    if (!lease) {
        entry->info.state = MaterialRenderState::Failed;
        entry->info.error = lease.Error();
        Log::Warning(LogMaterialRenderCache, "Material {Asset} could not be loaded: {Error}",
                     material, ErrorCodeName(lease.Error()));
        return;
    }

    entry->lease = Move(lease.Value());
}

uint32 MaterialRenderCache::Update() noexcept {
    if (shutDown_) {
        return 0;
    }

    uint32 changed = 0;
    entries_.ForEach([this, &changed](const AssetId& material, Entry& entry) noexcept {
        if (entry.info.state == MaterialRenderState::Loading && entry.lease.IsValid()) {
            Resolve(material, entry);
            ++changed;
        }

        if (entry.info.state == MaterialRenderState::WaitingTextures &&
            TexturesSettled(material, entry)) {
            entry.info.state = MaterialRenderState::Ready;
            entry.info.desc = &entry.storage->desc;
            entry.info.textureAssets = entry.storage->textureAssets.View();
            entry.info.textureErrors = entry.storage->textureErrors.View();
            const MaterialProfileTable& profiles = entry.storage->profiles;
            entry.info.subsurfaceProfileAssets = profiles.assets.View();
            entry.info.subsurfaceProfileSettings = profiles.settings.View();
            entry.info.subsurfaceProfileOverride = profiles.overrideProfile;
            entry.info.subsurfaceProfileOverrideSettings =
                profiles.overrideProfile.IsNull() ? nullptr : &profiles.overrideSettings;
            entry.info.toonProfileAssets = profiles.toonAssets.View();
            entry.info.toonProfiles = profiles.toonProfiles.View();
            entry.info.toonProfileOverride = profiles.toonOverride;
            entry.info.toonProfileOverrideData =
                profiles.toonOverride.IsNull() ? nullptr : &profiles.toonOverrideProfile;
            entry.info.sparseVolumeTextureAssets = entry.storage->sparseVolumeTextureAssets.View();
            entry.info.firstSparseVolumeTexture = entry.storage->firstSparseVolumeTexture;
            if (entry.storage->hasPostProcess) {
                entry.info.rootMaterial = entry.storage->rootMaterial;
                entry.info.isInstance = entry.storage->isInstance;
                entry.info.baseValues = entry.storage->baseValues.View();
            }

            ++changed;
        }
    });
    return changed;
}

void MaterialRenderCache::Resolve(AssetId material, Entry& entry) noexcept {
    if (!entry.storage) {
        auto made = UniquePtr<Storage>::TryMake(allocator_, allocator_);
        if (!made) {
            Fail(material, entry, made.Error());
            return;
        }

        entry.storage = Move(made.Value());
    }

    Storage& storage = *entry.storage;
    ErrorCode error = ErrorCode::None;
    auto opened = manager_.With(entry.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager_.Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        Array<ObjectHandle> parameterTextures(allocator_);
        auto resolved = ResolveMaterialInstanceParameters(registry, access, object,
                                                          storage.parameters, parameterTextures);
        if (!resolved) {
            error = resolved.Error();
            return;
        }

        auto rootRef = registry.Resolve<Material>(access, resolved.Value().root);
        auto rootValue =
            rootRef ? rootRef.Value().Get() : Result<Material*>::Failure(rootRef.Error());
        if (!rootValue) {
            error = rootValue.Error();
            return;
        }

        const Material& root = *rootValue.Value();
        render::RenderMaterialDesc& desc = storage.desc;
        // artifact 주인의 파라미터 표다(기반 값 — storage.parameters와 같은 순서).
        Span<const material::MaterialParameterInfo> ownerParameters = root.parameters.View();
        if (resolved.Value().artifactOwner == resolved.Value().root) {
            desc.artifacts = root.artifacts.View();
            desc.formatArtifacts = root.formatArtifacts.View();
        } else {
            auto owner = registry.Resolve<MaterialInstance>(access, resolved.Value().artifactOwner);
            auto ownerValue =
                owner ? owner.Value().Get() : Result<MaterialInstance*>::Failure(owner.Error());
            if (!ownerValue) {
                error = ownerValue.Error();
                return;
            }

            desc.artifacts = ownerValue.Value()->staticPermutation.artifacts.View();
            desc.formatArtifacts = ownerValue.Value()->staticPermutation.formatArtifacts.View();
            ownerParameters = ownerValue.Value()->staticPermutation.parameters.View();
        }

        // artifact 주인의 텍스처·컬렉션 번호 공간(루트 ++ 사슬 레이어 — MS7a 5항)에 parameter 단위
        // override를 덧붙인 표를 만들고 칸마다 에셋 id를 얻는다.
        MaterialReferenceTables owner(allocator_);
        if (auto tables = ResolveMaterialReferenceTables(registry, access,
                                                         resolved.Value().artifactOwner, owner);
            !tables) {
            error = tables.Error();
            return;
        }

        Array<ObjectHandle> table(allocator_);
        if (auto built =
                BuildMaterialTextureTable(registry, access, owner.textures.View(),
                                          parameterTextures.View(), storage.parameters, table);
            !built) {
            error = built.Error();
            return;
        }

        if (!storage.textureAssets.TryResize(table.Size()) ||
            !storage.textureErrors.TryResize(table.Size())) {
            error = ErrorCode::OutOfMemory;
            return;
        }

        for (usize index = 0; index < table.Size(); ++index) {
            auto asset = detail::ResolvedAssetId<Texture>(registry, access, table[index]);
            if (!asset) {
                error = asset.Error();
                return;
            }

            storage.textureAssets[index] = asset.Value();
            storage.textureErrors[index] = ErrorCode::None;
        }

        // SVT 표다(번호 공간이 따로다 — MaterialSystem 6.14절 8항).
        Array<ObjectHandle> volumes(allocator_);
        if (auto built = BuildMaterialSparseVolumeTextureTable(owner.sparseVolumeTextures.View(),
                                                               parameterTextures.View(),
                                                               storage.parameters, volumes);
            !built) {
            error = built.Error();
            return;
        }

        if (!storage.sparseVolumeTextureAssets.TryResize(volumes.Size())) {
            error = ErrorCode::OutOfMemory;
            return;
        }

        for (usize index = 0; index < volumes.Size(); ++index) {
            auto asset =
                detail::ResolvedAssetId<SparseVolumeTexture>(registry, access, volumes[index]);
            if (!asset) {
                error = asset.Error();
                return;
            }

            storage.sparseVolumeTextureAssets[index] = asset.Value();
        }

        // 이종 볼륨이 쓰는 첫 SVT 파라미터다(Renderer 47.5g절 6). SVT를 쓰지 않는 머티리얼은 찾지
        // 않는다.
        if (!volumes.IsEmpty()) {
            auto first = FindFirstSparseVolumeTextureParameter(registry, access, object);
            if (!first) {
                error = first.Error();
                return;
            }

            if (!first.Value().IsNull()) {
                auto asset =
                    detail::ResolvedAssetId<SparseVolumeTexture>(registry, access, first.Value());
                if (!asset) {
                    error = asset.Error();
                    return;
                }

                storage.firstSparseVolumeTexture = asset.Value();
            }
        }

        // subsurface·toon profile 칸과 override다(Renderer 32.6.12절 — 칸 수 = 쿠킹 데이터 검증의
        // profile 표 크기).
        if (auto profiles =
                BuildMaterialProfileTable(registry, access, owner.subsurfaceProfiles.View(),
                                          owner.toonProfiles.View(), object, storage.profiles);
            !profiles) {
            error = profiles.Error();
            return;
        }

        entry.info.names = registry.Names();
        storage.rootMaterial = root.Id();
        storage.isInstance = object != resolved.Value().root;
        if (auto post = ResolvePostProcess(registry, access, object, ownerParameters, storage);
            !post) {
            error = post.Error();
            return;
        }

        auto worldOffset = ResolveMaterialMaxWorldPositionOffset(registry, access, object);
        if (!worldOffset) {
            error = worldOffset.Error();
            return;
        }

        desc.maxWorldPositionOffset = worldOffset.Value();
        desc.parameters = storage.parameters.View();
        desc.subsurfaceProfileCount = static_cast<uint32>(storage.profiles.assets.Size());
        desc.toonProfileCount = static_cast<uint32>(storage.profiles.toonAssets.Size());
        desc.referencedTextureCount = static_cast<uint32>(storage.textureAssets.Size());
        desc.parameterCollectionCount = static_cast<uint32>(owner.collections.Size());
        desc.referencedSparseVolumeTextureCount =
            static_cast<uint32>(storage.sparseVolumeTextureAssets.Size());
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        storage.textureAssets.Clear();
        storage.textureErrors.Clear();
        storage.profiles.Clear();
        storage.sparseVolumeTextureAssets.Clear();
        storage.firstSparseVolumeTexture = AssetId{};
        Fail(material, entry, error);
        return;
    }

    // 텍스처 사용자를 잡는다(실패한 칸은 null로 둔다 — 그 텍스처 없이 그린다).
    for (usize index = 0; index < storage.textureAssets.Size(); ++index) {
        AssetId& texture = storage.textureAssets[index];
        if (texture.IsNull()) {
            continue;
        }

        if (auto acquired = textures_.Acquire(texture); !acquired) {
            Log::Warning(LogMaterialRenderCache,
                         "Material {Asset} texture {Texture} could not be requested: {Error}",
                         material, texture, ErrorCodeName(acquired.Error()));
            texture = AssetId{};
            storage.textureErrors[index] = acquired.Error();
        }
    }

    AcquireToonPatterns(material, storage);
    entry.info.state = MaterialRenderState::WaitingTextures;
}

Result<void> MaterialRenderCache::ResolvePostProcess(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle material,
    Span<const material::MaterialParameterInfo> table, Storage& storage) noexcept {
    render::RenderMaterialDesc& desc = storage.desc;
    desc.postProcess = nullptr;
    desc.userSceneTextureOverrides = {};
    desc.sceneColorTextureName = Name{};
    storage.hasPostProcess = false;
    storage.userSceneTextures.Clear();
    storage.baseValues.Clear();
    Array<UserSceneTextureOverride> overrides(allocator_);
    auto resolved =
        ResolveMaterialPostProcess(registry, access, material, storage.postProcess, overrides);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    if (!resolved.Value()) {
        return Result<void>::Success();
    }

    if (auto reserved = storage.userSceneTextures.TryReserve(overrides.Size()); !reserved) {
        return reserved;
    }

    for (const UserSceneTextureOverride& entry : overrides) {
        (void)storage.userSceneTextures.TryPushBack({entry.key, entry.value});
    }

    if (auto reserved = storage.baseValues.TryReserve(table.Size()); !reserved) {
        return reserved;
    }

    for (const material::MaterialParameterInfo& parameter : table) {
        (void)storage.baseValues.TryPushBack(Vec4d(parameter.defaults[0], parameter.defaults[1],
                                                   parameter.defaults[2], parameter.defaults[3]));
    }

    // 이 이름으로 쓰는 머티리얼은 보통 장면 색에 쓴다(UE NAME_SceneColor).
    if (NamePool* names = registry.Names()) {
        auto name = names->TryIntern("SceneColor");
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        desc.sceneColorTextureName = name.Value();
    }

    storage.hasPostProcess = true;
    desc.postProcess = &storage.postProcess;
    desc.userSceneTextureOverrides = storage.userSceneTextures.View();
    return Result<void>::Success();
}

template <class Visitor>
void MaterialRenderCache::ForEachToonProfile(Storage& storage, Visitor visit) noexcept {
    for (const SharedPtr<ToonProfileRenderData>& profile : storage.profiles.toonProfiles) {
        visit(*profile);
    }

    if (storage.profiles.toonOverrideProfile) {
        visit(*storage.profiles.toonOverrideProfile);
    }
}

void MaterialRenderCache::AcquireToonPatterns(AssetId material, Storage& storage) noexcept {
    ForEachToonProfile(storage, [this, &material](ToonProfileRenderData& profile) noexcept {
        for (AssetId& texture : profile.patternAssets) {
            if (texture.IsNull()) {
                continue;
            }

            if (auto acquired = textures_.Acquire(texture); !acquired) {
                Log::Warning(LogMaterialRenderCache,
                             "Material {Asset} toon pattern texture {Texture} could not be "
                             "requested: {Error}; it is drawn without that pattern",
                             material, texture, ErrorCodeName(acquired.Error()));
                texture = AssetId{};
            }
        }
    });
}

bool MaterialRenderCache::ToonPatternsSettled(AssetId material, Storage& storage) noexcept {
    bool settled = true;
    ForEachToonProfile(storage, [this, &settled](ToonProfileRenderData& profile) noexcept {
        for (const AssetId texture : profile.patternAssets) {
            TextureRenderInfo info;
            settled = settled && (texture.IsNull() || !textures_.Find(texture, info) ||
                                  info.state != TextureRenderState::Loading);
        }
    });
    if (!settled) {
        return false;
    }

    ForEachToonProfile(storage, [this, &material](ToonProfileRenderData& profile) noexcept {
        for (uint32 pattern = 0; pattern < ToonProfileRenderData::PatternCount; ++pattern) {
            const AssetId texture = profile.patternAssets[pattern];
            render::RenderToonProfileTexture& out = profile.patterns[pattern];
            out = render::RenderToonProfileTexture{};
            TextureRenderInfo info;
            if (texture.IsNull() || !textures_.Find(texture, info) || info.handle.IsNull()) {
                continue;
            }

            if (info.dimension != graphics::TextureDimension::Texture2D) {
                Log::Warning(LogMaterialRenderCache,
                             "Material {Asset} toon pattern texture {Texture} is not a 2D texture; "
                             "it is drawn without that pattern",
                             material, texture);
                continue;
            }

            // GPU 텍스처의 크기와 mip 수다(건너뛴 선택 mip을 뺀다).
            out.texture = render::RenderTextureRef{info.handle.slot};
            out.width = math::Max(info.width >> info.baseMip, 1u);
            out.height = math::Max(info.height >> info.baseMip, 1u);
            out.mips = info.mips > info.baseMip ? info.mips - info.baseMip : 1u;
        }
    });
    return true;
}

bool MaterialRenderCache::TexturesSettled(AssetId material, Entry& entry) noexcept {
    Storage& storage = *entry.storage;
    if (!storage.textures.TryResize(storage.textureAssets.Size()) ||
        !storage.textureExtents.TryResize(storage.textureAssets.Size())) {
        return false;
    }

    for (usize index = 0; index < storage.textureAssets.Size(); ++index) {
        const AssetId texture = storage.textureAssets[index];
        storage.textures[index] = render::RenderTextureRef{};
        storage.textureExtents[index] = render::RenderTextureExtent{};
        if (texture.IsNull()) {
            continue;
        }

        TextureRenderInfo info;
        if (!textures_.Find(texture, info)) {
            continue;
        }

        if (info.state == TextureRenderState::Loading) {
            return false;
        }

        // Uploading·Ready·Failed(장치 생성 실패)는 handle이 있다. CpuPlaceholder·로드 실패는
        // null이다.
        storage.textures[index] = render::RenderTextureRef{info.handle.slot};
        if (!info.handle.IsNull()) {
            const bool volume = info.dimension == graphics::TextureDimension::Texture3D;
            const bool array = info.dimension == graphics::TextureDimension::Texture2DArray;
            storage.textureExtents[index] = {info.width, info.height,
                                             volume  ? info.depth
                                             : array ? info.slices
                                                     : 1u};
        }
    }

    storage.desc.textures = storage.textures.View();
    storage.desc.textureExtents = storage.textureExtents.View();
    return ToonPatternsSettled(material, storage);
}

void MaterialRenderCache::Fail(AssetId material, Entry& entry, ErrorCode error) noexcept {
    entry.info.state = MaterialRenderState::Failed;
    entry.info.error = error;
    entry.info.desc = nullptr;
    entry.info.textureAssets = {};
    entry.info.textureErrors = {};
    entry.info.subsurfaceProfileAssets = {};
    entry.info.subsurfaceProfileSettings = {};
    entry.info.subsurfaceProfileOverride = AssetId{};
    entry.info.subsurfaceProfileOverrideSettings = nullptr;
    entry.info.toonProfileAssets = {};
    entry.info.toonProfiles = {};
    entry.info.toonProfileOverride = AssetId{};
    entry.info.toonProfileOverrideData = nullptr;
    entry.info.rootMaterial = AssetId{};
    entry.info.isInstance = false;
    entry.info.baseValues = {};
    entry.info.sparseVolumeTextureAssets = {};
    entry.info.firstSparseVolumeTexture = AssetId{};
    Log::Warning(LogMaterialRenderCache,
                 "Material {Asset} could not be prepared for rendering: {Error}; the engine "
                 "default material is drawn instead",
                 material, ErrorCodeName(error));
}

void MaterialRenderCache::ReleaseTextures(Entry& entry) noexcept {
    if (!entry.storage) {
        return;
    }

    for (const AssetId texture : entry.storage->textureAssets) {
        if (!texture.IsNull()) {
            (void)textures_.Release(texture);
        }
    }

    ForEachToonProfile(*entry.storage, [this](const ToonProfileRenderData& profile) noexcept {
        for (const AssetId texture : profile.patternAssets) {
            if (!texture.IsNull()) {
                (void)textures_.Release(texture);
            }
        }
    });

    entry.storage->textureAssets.Clear();
    entry.storage->textureErrors.Clear();
    entry.storage->profiles.Clear();
}

bool MaterialRenderCache::Find(AssetId material, MaterialRenderInfo& out) const noexcept {
    const Entry* entry = entries_.Find(material);
    if (entry == nullptr) {
        return false;
    }

    out = entry->info;
    return true;
}

void MaterialRenderCache::Shutdown() noexcept {
    if (shutDown_) {
        return;
    }

    shutDown_ = true;
    entries_.ForEach([this](const AssetId&, Entry& entry) noexcept { ReleaseTextures(entry); });
    entries_.Clear();
}

uint32 MaterialRenderCache::CountIn(MaterialRenderState state) const noexcept {
    uint32 count = 0;
    entries_.ForEach([state, &count](const AssetId&, const Entry& entry) noexcept {
        count += entry.info.state == state ? 1u : 0u;
    });
    return count;
}

uint32 MaterialRenderCache::UsersOf(AssetId material) const noexcept {
    const Entry* entry = entries_.Find(material);
    return entry != nullptr ? entry->users : 0u;
}

} // namespace rocks
