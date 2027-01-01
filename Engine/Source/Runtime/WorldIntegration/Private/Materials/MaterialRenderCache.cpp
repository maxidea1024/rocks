#include <MaterialSchema/MaterialCollectionValues.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>

#include "FindMaterialTexture.h"
#include "MaterialTextureExtentOf.h"
#include "MaterialTextureScales.h"
#include "MaterialArtifactTraits.h"
#include "MaterialTextureUsers.h"
#include "ResolvedAssetId.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/MaterialDisplacementResolution.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/ParameterCollectionFlatten.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialPostProcessResolution.h>
#include <Material/MaterialWorldOffsetResolution.h>
#include <MaterialSchema/MaterialDisplacementTraits.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/MaterialSparseVolumeTextureParameter.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <RenderData/PolyteDisplacementRange.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <WorldIntegration/Materials/MaterialProfileTable.h>
#include <WorldIntegration/Materials/MaterialTextureTable.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogMaterialRenderCache{"WorldIntegration.Materials"};

// 화면에 같은 값이다(NaN은 NaN과 같다).
bool SameNumber(double left, double right) noexcept {
    return left == right || (left != left && right != right);
}

// 두 테이블이 같은 파라미터를 같은 차례로 담는가다.
bool HasSameParameters(Span<const material::MaterialParameterInfo> left,
                       Span<const material::MaterialParameterInfo> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index].type == right[index].type &&
               material::CompareParameterKeys(left[index].key, right[index].key) == 0;
    }

    return same;
}

Vec4d BaseValueOf(const material::MaterialParameterInfo& parameter,
                  Span<const MaterialDraftDefault> drafts) noexcept {
    const MaterialDraftDefault* draft = FindMaterialDraftDefault(drafts, parameter);
    const double* values = draft != nullptr ? draft->values : parameter.defaults;
    return Vec4d(values[0], values[1], values[2], values[3]);
}

// material 사슬의 artifact 주인이 쿠킹한 파라미터 표를 visit에 준다.
template <class Visitor>
Result<void> VisitOwnerParameters(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  const MaterialInstanceResolution& resolution,
                                  Visitor visit) noexcept {
    if (resolution.artifactOwner == resolution.root) {
        auto root = registry.Resolve<Material>(access, resolution.root);
        auto value = root ? root.Value().Get() : Result<Material*>::Failure(root.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        visit(value.Value()->parameters.View());
        return Result<void>::Success();
    }

    auto owner = registry.Resolve<MaterialInstance>(access, resolution.artifactOwner);
    auto value = owner ? owner.Value().Get() : Result<MaterialInstance*>::Failure(owner.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    visit(value.Value()->staticPermutation.parameters.View());
    return Result<void>::Success();
}

// 물리 재질 출력의 재질 에셋을 out에 출력 번호 순으로 푼다. table은 artifact 주인의 물리 재질 번호
// 공간이다. 한 주인의 artifact는 목록이 모두 같다: 번역은 품질과 static switch와 관계없이 출력
// 노드를 찾는다. 오류: 번호가 table 밖이면 CorruptData, 에셋을 열지 못함, 할당 실패.
Result<void> ResolvePhysicalMaterialOutputs(ObjectRegistry& registry,
                                            const ObjectAccessContext& access,
                                            Span<const material::MaterialArtifact> artifacts,
                                            Span<const ObjectHandle> table,
                                            Array<AssetId>& out) noexcept {
    out.Clear();
    if (artifacts.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const uint32 index : artifacts[0].physicalMaterialOutputs) {
        if (index >= table.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto asset = detail::ResolvedAssetId<PhysicalMaterial>(registry, access, table[index]);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        if (auto pushed = out.TryPushBack(asset.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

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
    : allocator_(allocator), manager_(manager), textures_(textures), entries_(allocator),
      retired_(allocator), drafts_(allocator), draftChanges_(allocator),
      releasedDrafts_(allocator) {
}

MaterialRenderCache::~MaterialRenderCache() noexcept {
    Shutdown();
}

Result<void> MaterialRenderCache::Acquire(AssetId material, MaterialUserKind kind) noexcept {
    const uint32 unmeasured = kind == MaterialUserKind::Unmeasured ? 1u : 0u;
    if (material.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shutDown_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (Entry* existing = entries_.Find(material)) {
        ++existing->users;
        existing->unmeasuredUsers += unmeasured;
        SyncUnmeasured(material, *existing);
        return Result<void>::Success();
    }

    Entry entry;
    entry.users = 1;
    entry.unmeasuredUsers = unmeasured;
    entry.revision = nextRevision_++;
    entry.watch.Note(manager_, material);
    if (auto inserted = entries_.Insert(material, Move(entry)); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    // 요청이 실패하면 callback은 등록되지 않으므로 항목(티켓)을 지워도 늦은 통지가 없다.
    if (auto requested = Request(material, entries_.Find(material)->current); !requested) {
        (void)entries_.Erase(material);
        return requested;
    }

    return Result<void>::Success();
}

Result<void> MaterialRenderCache::Request(AssetId material, Version& version) noexcept {
    AssetRequest request;
    request.id = material;
    request.expectedType = GeneratedType<MaterialBase>::Id();
    auto ticket = manager_.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    version.serial = nextSerial_++;
    version.shown = version.serial;
    version.ticket = Move(ticket.Value());
    auto callback = AssetReadyCallback::TryCreate(
        allocator_, [this, material, serial = version.serial](
                        Result<AssetLease> lease, const AssetDiagnostic& diagnostic) noexcept {
            OnReady(material, serial, Move(lease), diagnostic.reported);
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    return manager_.OnReady(version.ticket, TaskLane::Game, Move(callback.Value()));
}

Result<void> MaterialRenderCache::Release(AssetId material, MaterialUserKind kind) noexcept {
    Entry* entry = entries_.Find(material);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const bool unmeasured = kind == MaterialUserKind::Unmeasured;
    if ((unmeasured ? entry->unmeasuredUsers : entry->users - entry->unmeasuredUsers) == 0) {
        // 잡은 종류와 다른 종류로 놓았다. 사용자가 새어 머티리얼이 메모리에 남는다.
        Log::Error(LogMaterialRenderCache,
                   "Material {Asset} was released as a {Kind} user but has no such user", material,
                   unmeasured ? "unmeasured" : "measured");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    --entry->users;
    entry->unmeasuredUsers -= unmeasured ? 1u : 0u;
    if (entry->users != 0) {
        SyncUnmeasured(material, *entry);
        return Result<void>::Success();
    }

    DropNext(*entry);
    ReleaseTextures(entry->current);
    (void)entries_.Erase(material);
    return Result<void>::Success();
}

void MaterialRenderCache::OnReady(AssetId material, uint64 serial, Result<AssetLease> lease,
                                  bool reported) noexcept {
    if (shutDown_) {
        return;
    }

    Entry* entry = entries_.Find(material);
    if (entry == nullptr) {
        return;
    }

    Version* version = nullptr;
    if (entry->current.serial == serial) {
        version = &entry->current;
    } else if (entry->next && entry->next->serial == serial) {
        version = entry->next.Get();
    }

    if (version == nullptr) {
        return;
    }

    if (lease) {
        version->lease = Move(lease.Value());
        return;
    }

    version->info.state = MaterialRenderState::Failed;
    version->info.error = lease.Error();
    // 그만둔 로드는 실패가 아니다(거둔 미리보기 사본).
    if (lease.Error() == ErrorCode::Cancelled) {
        return;
    }

    if (reported) {
        Log::Info(LogMaterialRenderCache, "Material {Asset} could not be loaded: {Error}", material,
                  ErrorCodeName(lease.Error()));
        return;
    }

    if (version == entry->next.Get()) {
        // 실패한 새 판은 다음 Update가 지운다(여기는 그 티켓의 callback 안이다).
        Log::Error(LogMaterialRenderCache,
                   "The new version of material {Asset} could not be loaded: {Error}; the current "
                   "version stays",
                   material, ErrorCodeName(lease.Error()));
        return;
    }

    Log::Warning(LogMaterialRenderCache, "Material {Asset} could not be loaded: {Error}", material,
                 ErrorCodeName(lease.Error()));
}

void MaterialRenderCache::StartNext(AssetId material, Entry& entry) noexcept {
    const bool failed = !entry.next && (entry.nextFailed ||
                                        entry.current.info.state == MaterialRenderState::Failed);
    if (!entry.watch.NeedsRequest(manager_, material, failed)) {
        return;
    }

    entry.watch.Note(manager_, material);
    entry.nextFailed = false;
    DropNext(entry);
    auto made = UniquePtr<Version>::TryMake(allocator_);
    Result<void> requested = Result<void>::Success();
    if (!made) {
        requested = Result<void>::Failure(made.Error());
    } else {
        entry.next = Move(made.Value());
        requested = Request(material, *entry.next);
    }

    if (!requested) {
        entry.next.Reset();
        NoteNextFailed(entry);
        Log::Error(LogMaterialRenderCache,
                   "The new version of material {Asset} could not be requested: {Error}; the "
                   "current version stays",
                   material, ErrorCodeName(requested.Error()));
    }
}

void MaterialRenderCache::NoteNextFailed(Entry& entry) noexcept {
    entry.nextFailed = true;
    entry.refreshFailed = true;
}

void MaterialRenderCache::DropNext(Entry& entry) noexcept {
    if (!entry.next) {
        return;
    }

    // 항목에서 먼저 뗀다 — 놓는 티켓의 늦은 callback이 이 판을 찾지 못하게.
    UniquePtr<Version> dropped = Move(entry.next);
    entry.next.Reset();
    ReleaseTextures(*dropped);
}

uint32 MaterialRenderCache::Update() noexcept {
    if (shutDown_) {
        return 0;
    }

    uint32 changed = 0;
    entries_.ForEach([this, &changed](const AssetId& material, Entry& entry) noexcept {
        StartNext(material, entry);
        changed += Advance(material, entry, entry.current);
        if (entry.next) {
            changed += Advance(material, entry, *entry.next);
            if (entry.next->info.state == MaterialRenderState::Failed) {
                DropNext(entry);
                NoteNextFailed(entry);
            }
        }

        SyncUnmeasured(material, entry);
    });
    return changed;
}

uint32 MaterialRenderCache::Advance(AssetId material, const Entry& entry,
                                    Version& version) noexcept {
    uint32 changed = 0;
    MaterialRenderInfo& info = version.info;
    if (info.state == MaterialRenderState::Loading && version.lease.IsValid()) {
        Resolve(material, entry, version);
        ++changed;
    }

    if (info.state == MaterialRenderState::WaitingTextures &&
        TexturesSettled(material, version,
                        &version == entry.next.Get() ? &entry.current : nullptr)) {
        const Storage& storage = *version.storage;
        const MaterialProfileTable& profiles = storage.profiles;
        info.state = MaterialRenderState::Ready;
        info.desc = &storage.desc;
        info.textureAssets = storage.textureAssets.View();
        info.textureErrors = storage.textureErrors.View();
        info.textureScales = storage.textureScales.View();
        info.subsurfaceProfileAssets = profiles.assets.View();
        info.subsurfaceProfileSettings = profiles.settings.View();
        info.subsurfaceProfileOverride = profiles.overrideProfile;
        info.subsurfaceProfileOverrideSettings =
            profiles.overrideProfile.IsNull() ? nullptr : &profiles.overrideSettings;
        info.toonProfileAssets = profiles.toonAssets.View();
        info.toonProfiles = profiles.toonProfiles.View();
        info.toonProfileOverride = profiles.toonOverride;
        info.toonProfileOverrideData =
            profiles.toonOverride.IsNull() ? nullptr : &profiles.toonOverrideProfile;
        info.specularProfileAssets = profiles.specularAssets.View();
        info.specularProfiles = profiles.specularProfiles.View();
        info.specularProfileOverride = profiles.specularOverride;
        info.specularProfileOverrideData =
            profiles.specularOverride.IsNull() ? nullptr : &profiles.specularOverrideProfile;
        info.sparseVolumeTextureAssets = storage.sparseVolumeTextureAssets.View();
        info.physicalMaterialOutputs = storage.physicalMaterialOutputs.View();
        info.firstSparseVolumeTexture = storage.firstSparseVolumeTexture;
        info.polyte = storage.polyte;
        info.polyteOverride = storage.polyteOverride;
        info.hasTexturedShape = storage.hasTexturedShape;
        info.drawsVirtualTextures = storage.drawsVirtualTextures;
        info.worldOffsetReach = storage.worldOffsetReach;
        info.displacementReach = storage.displacementReach;
        if (storage.hasPostProcess) {
            info.rootMaterial = storage.rootMaterial;
            info.isInstance = storage.isInstance;
            info.baseValues = storage.baseValues.View();
        }

        ++changed;
    }

    return changed;
}

uint32 MaterialRenderCache::PublishNext(Span<const AssetId> changedTextures,
                                        MaterialNextJudge judge, void* context,
                                        Array<AssetId>& published,
                                        Array<AssetId>& refilled) noexcept {
    uint32 count = 0;
    entries_.ForEach([&](const AssetId& material, Entry& entry) noexcept {
        const bool redrawn = RefillDrafts(material, entry.current, count);
        const bool filled =
            RefillTextures(material, entry.current, nullptr, changedTextures) || redrawn;
        if (entry.next) {
            (void)RefillDrafts(material, *entry.next, count);
            (void)RefillTextures(material, *entry.next, &entry.current, changedTextures);
        }

        if (entry.next && entry.next->info.state == MaterialRenderState::Ready) {
            const MaterialNextVerdict verdict = judge(context, material, entry.next->info);
            if (verdict == MaterialNextVerdict::Drop) {
                // 버린 판은 상주에서 풀려 판 번호로는 고친 저장을 알 수 없다.
                DropNext(entry);
                NoteNextFailed(entry);
            } else if (verdict == MaterialNextVerdict::Publish) {
                if (retired_.TryEnsureCapacity(retired_.Size() + 1)) {
                    (void)retired_.TryPushBack(Move(entry.current));
                    entry.current = Move(*entry.next);
                    entry.next.Reset();
                    entry.refreshFailed = false;
                    entry.revision = nextRevision_++;
                    ++count;
                    // 자리는 부르는 쪽이 잡았다.
                    (void)published.TryPushBack(material);
                    return;
                }

                Log::Error(LogMaterialRenderCache,
                           "The new version of material {Asset} could not be shown (out of "
                           "memory); it is tried again next frame",
                           material);
            }
        }

        if (filled) {
            entry.revision = nextRevision_++;
            (void)refilled.TryPushBack(material);
        }
    });
    draftChanges_.Clear();
    for (const AssetId& owner : releasedDrafts_) {
        EraseDrafts(owner);
    }

    releasedDrafts_.Clear();
    return count;
}

Result<void>
MaterialRenderCache::SetDraftDefaults(AssetId owner,
                                      Span<const MaterialDraftDefault> drafts) noexcept {
    if (shutDown_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    usize kept = 0;
    bool same = true;
    for (const MaterialDraftDefault& draft : drafts_) {
        if (!(draft.owner == owner)) {
            continue;
        }

        same = same && kept < drafts.Size() && draft.parameterId == drafts[kept].parameterId &&
               draft.type == drafts[kept].type;
        for (usize component = 0; same && component < material::MaterialParameterComponents;
             ++component) {
            same = SameNumber(draft.values[component], drafts[kept].values[component]);
        }

        ++kept;
    }

    const bool wasReleased = releasedDrafts_.Contains(owner);
    if (same && kept == drafts.Size() && !wasReleased) {
        return Result<void>::Success();
    }

    // 자리를 먼저 잡는다(실패하면 앞의 값이 남는다).
    if (auto reserved = drafts_.TryEnsureCapacity(drafts_.Size() + drafts.Size()); !reserved) {
        return reserved;
    }

    if (!draftChanges_.Contains(owner)) {
        if (auto added = draftChanges_.TryPushBack(owner); !added) {
            return added;
        }
    }

    if (wasReleased) {
        (void)releasedDrafts_.TryRemoveAt(releasedDrafts_.Find(owner));
    }

    EraseDrafts(owner);
    for (const MaterialDraftDefault& draft : drafts) {
        MaterialDraftDefault copy = draft;
        copy.owner = owner;
        (void)drafts_.TryPushBack(copy);
    }

    return Result<void>::Success();
}

void MaterialRenderCache::ReleaseDraftDefaults(AssetId owner) noexcept {
    if (!draftChanges_.Contains(owner)) {
        EraseDrafts(owner);
        return;
    }

    // 마지막으로 준 값이 화면에 가야 한다. 적어 두지 못하면 다음 SetDraftDefaults까지 남는다.
    if (!releasedDrafts_.Contains(owner)) {
        (void)releasedDrafts_.TryPushBack(owner);
    }
}

void MaterialRenderCache::EraseDrafts(AssetId owner) noexcept {
    for (usize index = drafts_.Size(); index-- > 0;) {
        if (drafts_[index].owner == owner) {
            (void)drafts_.TryRemoveAt(index);
        }
    }
}

bool MaterialRenderCache::RefillDrafts(AssetId material, Version& version,
                                       uint32& retired) noexcept {
    // Resolve를 거치지 않은 판은 Resolve가 지금 값을 쓴다.
    const MaterialRenderState state = version.info.state;
    if (draftChanges_.IsEmpty() ||
        (state != MaterialRenderState::Ready && state != MaterialRenderState::WaitingTextures)) {
        return false;
    }

    Storage& storage = *version.storage;
    bool uses = false;
    for (const material::MaterialParameterInfo& parameter : storage.parameters) {
        uses = uses || draftChanges_.Contains(parameter.defaultOwner);
    }

    if (!uses) {
        return false;
    }

    bool changed = false;
    ErrorCode error = ErrorCode::None;
    auto opened = manager_.With(version.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager_.Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        Array<material::MaterialParameterInfo> parameters(allocator_);
        Array<ObjectHandle> textures(allocator_);
        auto resolved = ResolveMaterialInstanceParameters(registry, access, object, parameters,
                                                          textures, drafts_.View());
        if (!resolved) {
            error = resolved.Error();
            return;
        }

        // 부모가 다른 구성으로 다시 저장됐다. 준비 중인 새 판이 지금 값을 쓴다.
        if (!HasSameParameters(parameters.View(), storage.parameters.View())) {
            return;
        }

        bool replaced = false;
        for (usize index = 0; index < parameters.Size(); ++index) {
            const material::MaterialParameterInfo& shown = storage.parameters[index];
            // 텍스처 번호는 덧붙인 테이블의 번호다.
            parameters[index].texture = shown.texture;
            for (usize component = 0; component < material::MaterialParameterComponents;
                 ++component) {
                replaced = replaced || !SameNumber(shown.defaults[component],
                                                   parameters[index].defaults[component]);
            }
        }

        if (replaced) {
            if (auto swapped = ReplaceParameters(storage, Move(parameters)); !swapped) {
                error = swapped.Error();
                return;
            }

            version.info.textureScales = state == MaterialRenderState::Ready
                                             ? storage.textureScales.View()
                                             : Span<const MaterialTextureScale>{};
            ++retired;
            changed = true;
        }

        if (!storage.hasPostProcess) {
            return;
        }

        const auto refill = [&](Span<const material::MaterialParameterInfo> table) noexcept {
            for (usize index = 0; index < table.Size() && index < storage.baseValues.Size();
                 ++index) {
                const Vec4d value = BaseValueOf(table[index], drafts_.View());
                Vec4d& shown = storage.baseValues[index];
                changed =
                    changed || !(SameNumber(shown.x, value.x) && SameNumber(shown.y, value.y) &&
                                 SameNumber(shown.z, value.z) && SameNumber(shown.w, value.w));
                shown = value;
            }
        };
        if (auto visited = VisitOwnerParameters(registry, access, resolved.Value(), refill);
            !visited) {
            error = visited.Error();
        }
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        Log::Error(LogMaterialRenderCache,
                   "The edited default values could not be shown on material {Asset} ({Error})",
                   material, ErrorCodeName(error));
    }

    if (changed) {
        version.shown = nextSerial_++;
    }

    return changed && state == MaterialRenderState::Ready;
}

Result<void> MaterialRenderCache::ReplaceParameters(
    Storage& storage, Array<material::MaterialParameterInfo>&& parameters) noexcept {
    // 앞 packet의 desc가 옛 배열을 가리킨다. 렌더 lane이 다 읽을 때까지 옛 판처럼 붙든다.
    auto kept = UniquePtr<Storage>::TryMake(allocator_, allocator_);
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    if (auto reserved = retired_.TryEnsureCapacity(retired_.Size() + 1); !reserved) {
        return reserved;
    }

    Array<MaterialTextureScale> scales(allocator_);
    render::RenderMaterialDesc changed = storage.desc;
    changed.parameters = parameters.View();
    if (auto built = BuildMaterialTextureScales(changed, scales); !built) {
        return built;
    }

    kept.Value()->parameters = Move(storage.parameters);
    kept.Value()->textureScales = Move(storage.textureScales);
    Version old;
    old.storage = Move(kept.Value());
    (void)retired_.TryPushBack(Move(old));
    storage.parameters = Move(parameters);
    storage.desc.parameters = storage.parameters.View();
    storage.textureScales = Move(scales);
    return Result<void>::Success();
}

void MaterialRenderCache::ReleaseRetired(uint32 count) noexcept {
    const usize released = count < retired_.Size() ? count : retired_.Size();
    for (usize index = 0; index < released; ++index) {
        ReleaseTextures(retired_[index]);
    }

    // 지우면서 lease를 놓는다.
    (void)retired_.TryRemoveAt(0, released);
}

uint32 MaterialRenderCache::NextCount() const noexcept {
    uint32 count = 0;
    entries_.ForEach(
        [&count](const AssetId&, const Entry& entry) noexcept { count += entry.next ? 1u : 0u; });
    return count;
}

bool MaterialRenderCache::IsRefreshPending(AssetId material, const Entry& entry) const noexcept {
    const bool failed = entry.nextFailed || entry.current.info.state == MaterialRenderState::Failed;
    return entry.next || HasBlankTexture(entry) ||
           entry.watch.NeedsRequest(manager_, material, failed) || manager_.PendingRefreshes() != 0;
}

bool MaterialRenderCache::HasBlankTexture(const Entry& entry) noexcept {
    if (entry.current.info.state != MaterialRenderState::Ready) {
        return false;
    }

    for (const TextureShape& shape : entry.current.storage->textureShapes) {
        if (shape.waiting) {
            return true;
        }
    }

    return false;
}

bool MaterialRenderCache::HasBlankTextures() const noexcept {
    bool blank = false;
    entries_.ForEach([&blank](const AssetId&, const Entry& entry) noexcept {
        blank = blank || HasBlankTexture(entry);
    });
    return blank;
}

bool MaterialRenderCache::HasReadyNext() const noexcept {
    bool ready = false;
    entries_.ForEach([&ready](const AssetId&, const Entry& entry) noexcept {
        ready = ready || (entry.next && entry.next->info.state == MaterialRenderState::Ready);
    });
    return ready;
}

void MaterialRenderCache::Resolve(AssetId material, const Entry& entry, Version& version) noexcept {
    if (!version.storage) {
        auto made = UniquePtr<Storage>::TryMake(allocator_, allocator_);
        if (!made) {
            Fail(material, entry, version, made.Error());
            return;
        }

        version.storage = Move(made.Value());
    }

    Storage& storage = *version.storage;
    ErrorCode error = ErrorCode::None;
    auto opened = manager_.With(version.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager_.Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        Array<ObjectHandle> parameterTextures(allocator_);
        auto resolved = ResolveMaterialInstanceParameters(
            registry, access, object, storage.parameters, parameterTextures, drafts_.View());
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

        bool usesWorldOffset = false;
        bool usesDisplacement = false;
        // 렌더러가 어느 형식을 고를지 여기서는 모른다. 한 형식이라도 쓰는 기능은 쓴다고 보고, 한
        // 형식이라도 Polyte로 그리지 못하면 보통 메시로 그린다.
        const auto note = [&](const material::MaterialShaderTraitsFixed& shader) noexcept {
            usesWorldOffset = usesWorldOffset || shader.usesWpo;
            usesDisplacement = usesDisplacement || shader.usesDisplacement;
            storage.hasTexturedShape = storage.hasTexturedShape || shader.usesOpacityMask ||
                                       shader.usesWpo || shader.usesPdo || shader.usesDisplacement;
            storage.drawsVirtualTextures = storage.drawsVirtualTextures ||
                                           shader.engineDefaultMaterial ||
                                           shader.virtualTextureOutputs != 0;
            const material::PolyteMaterialSupport polyte =
                material::PolyteMaterialSupportOf(shader);
            if (polyte == material::PolyteMaterialSupport::Unsupported ||
                storage.polyte == material::PolyteMaterialSupport::Opaque) {
                storage.polyte = polyte;
            }
        };
        ForEachArtifactTraits(desc.artifacts, note);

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

        // 런타임 가상 텍스처 표다. 렌더러의 id가 에셋의 id라 바로 채운다(VirtualTexture 7.7절).
        Array<ObjectHandle> virtualTextures(allocator_);
        if (auto built = BuildMaterialVirtualTextureTable(owner.virtualTextures.View(),
                                                          parameterTextures.View(),
                                                          storage.parameters, virtualTextures);
            !built) {
            error = built.Error();
            return;
        }

        if (!storage.virtualTextures.TryResize(virtualTextures.Size())) {
            error = ErrorCode::OutOfMemory;
            return;
        }

        for (usize index = 0; index < virtualTextures.Size(); ++index) {
            auto asset = detail::ResolvedAssetId<RuntimeVirtualTexture>(registry, access,
                                                                        virtualTextures[index]);
            if (!asset) {
                error = asset.Error();
                return;
            }

            storage.virtualTextures[index] = render::RenderVirtualTextureId{asset.Value()};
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

        // profile 칸과 override다(Renderer 32.6.12절 — 칸 수 = 쿠킹 데이터 검증의 profile 표 크기).
        const MaterialProfileHandles handles{owner.subsurfaceProfiles.View(),
                                             owner.toonProfiles.View(),
                                             owner.specularProfiles.View()};
        if (auto profiles =
                BuildMaterialProfileTable(registry, access, handles, object, storage.profiles);
            !profiles) {
            error = profiles.Error();
            return;
        }

        if (auto outputs = ResolvePhysicalMaterialOutputs(registry, access, desc.artifacts,
                                                          owner.physicalMaterials.View(),
                                                          storage.physicalMaterialOutputs);
            !outputs) {
            error = outputs.Error();
            return;
        }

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

        auto displacement = ResolveMaterialDisplacement(registry, access, object);
        if (!displacement) {
            error = displacement.Error();
            return;
        }

        auto polyteOverride = ResolveMaterialPolyteOverride(registry, access, object);
        if (!polyteOverride) {
            error = polyteOverride.Error();
            return;
        }

        storage.polyteOverride =
            polyteOverride.Value() != material ? polyteOverride.Value() : AssetId{};
        const material::MaterialDisplacementTraits& traits = displacement.Value();
        desc.displacement.magnitude = traits.magnitude;
        desc.displacement.center = traits.center;
        desc.displacement.fadeStartSizePixels = traits.enableFade ? traits.fadeStartSizePixels : 0;
        desc.displacement.fadeEndSizePixels = traits.enableFade ? traits.fadeEndSizePixels : 0;
        desc.maxWorldPositionOffset = worldOffset.Value();
        storage.worldOffsetReach = usesWorldOffset ? desc.maxWorldPositionOffset : 0.0f;
        storage.displacementReach =
            usesDisplacement ? render::PolyteDisplacementRangeOf(desc.displacement).Reach() : 0.0f;
        desc.parameters = storage.parameters.View();
        desc.subsurfaceProfileCount = static_cast<uint32>(storage.profiles.assets.Size());
        desc.toonProfileCount = static_cast<uint32>(storage.profiles.toonAssets.Size());
        desc.specularProfileCount = static_cast<uint32>(storage.profiles.specularAssets.Size());
        desc.referencedTextureCount = static_cast<uint32>(storage.textureAssets.Size());
        desc.parameterCollectionCount = static_cast<uint32>(owner.collections.Size());
        if (auto collections =
                FillCollections(registry, access, material, owner.collections.View(), storage);
            !collections) {
            error = collections.Error();
            return;
        }

        desc.referencedSparseVolumeTextureCount =
            static_cast<uint32>(storage.sparseVolumeTextureAssets.Size());
        if (auto scales = BuildMaterialTextureScales(desc, storage.textureScales); !scales) {
            error = scales.Error();
            return;
        }

        if (auto users = BuildMaterialTextureUsers(desc, storage.textureUsers); !users) {
            error = users.Error();
        }

        desc.virtualTextures = storage.virtualTextures.View();
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        storage.textureAssets.Clear();
        storage.textureUsers.Clear();
        storage.textureErrors.Clear();
        storage.textureScales.Clear();
        storage.profiles.Clear();
        storage.sparseVolumeTextureAssets.Clear();
        storage.physicalMaterialOutputs.Clear();
        storage.virtualTextures.Clear();
        storage.firstSparseVolumeTexture = AssetId{};
        Fail(material, entry, version, error);
        return;
    }

    // 텍스처 사용자를 잡는다(실패한 칸은 null로 둔다 — 그 텍스처 없이 그린다).
    for (usize index = 0; index < storage.textureAssets.Size(); ++index) {
        AssetId& texture = storage.textureAssets[index];
        if (texture.IsNull()) {
            continue;
        }

        if (auto acquired = textures_.Acquire(texture, storage.textureUsers[index]); !acquired) {
            Log::Warning(LogMaterialRenderCache,
                         "Material {Asset} texture {Texture} could not be requested: {Error}",
                         material, texture, ErrorCodeName(acquired.Error()));
            texture = AssetId{};
            storage.textureErrors[index] = acquired.Error();
        }
    }

    AcquireProfileTextures(material, storage);
    version.info.state = MaterialRenderState::WaitingTextures;
}

Result<void> MaterialRenderCache::FillCollections(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  AssetId material,
                                                  Span<const ObjectHandle> collections,
                                                  Storage& storage) noexcept {
    storage.collections.Clear();
    storage.collectionValues.Clear();
    FlattenedParameterCollection flat(allocator_);
    for (usize index = 0; index < collections.Size(); ++index) {
        material::MaterialCollectionValues collection;
        auto asset =
            detail::ResolvedAssetId<ParameterCollection>(registry, access, collections[index]);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        // 지운 에셋의 자리는 비워 둔다. 그 자리를 읽는 머티리얼은 그리지 않는다.
        if (!asset.Value().IsNull()) {
            auto flattened = FlattenParameterCollection(registry, access, collections[index], flat);
            if (!flattened && flattened.Error() == ErrorCode::OutOfMemory) {
                return flattened;
            }

            if (flattened) {
                collection.collection = asset.Value();
                collection.layout =
                    material::MaterialCollectionSignature(flat.entries.View(), flat.vectors.Size());
                if (auto copied = storage.collectionValues.TryAppend(flat.vectors.View());
                    !copied) {
                    return copied;
                }

                // 모두 쌓은 뒤에 자리를 잡는다. 지금은 수만 뜻이 있다.
                collection.values = flat.vectors.View();
            } else {
                Log::Error(LogMaterialRenderCache,
                           "Material {Asset} parameter collection {Collection} could not be "
                           "read: {Error}",
                           material, asset.Value(), ErrorCodeName(flattened.Error()));
            }
        }

        if (auto pushed = storage.collections.TryPushBack(collection); !pushed) {
            return pushed;
        }
    }

    usize first = 0;
    for (material::MaterialCollectionValues& collection : storage.collections) {
        const usize count = collection.values.Size();
        collection.values = storage.collectionValues.View().Slice(first, count);
        first += count;
    }

    storage.desc.parameterCollections = storage.collections.View();
    return Result<void>::Success();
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
        (void)storage.baseValues.TryPushBack(BaseValueOf(parameter, drafts_.View()));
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
void MaterialRenderCache::ForEachProfileTexture(Storage& storage, Visitor visit) noexcept {
    const auto visitTexture = [&visit](AssetId& asset,
                                       render::RenderProfileTexture& texture) noexcept {
        if (!asset.IsNull()) {
            visit(asset, texture);
        }
    };
    const auto visitToon = [&visitTexture](ToonProfileRenderData& profile) noexcept {
        for (uint32 pattern = 0; pattern < ToonProfileRenderData::PatternCount; ++pattern) {
            visitTexture(profile.patternAssets[pattern], profile.patterns[pattern]);
        }
    };
    MaterialProfileTable& profiles = storage.profiles;
    for (const SharedPtr<ToonProfileRenderData>& profile : profiles.toonProfiles) {
        visitToon(*profile);
    }

    if (profiles.toonOverrideProfile) {
        visitToon(*profiles.toonOverrideProfile);
    }

    for (const SharedPtr<SpecularProfileRenderData>& profile : profiles.specularProfiles) {
        visitTexture(profile->textureAsset, profile->texture);
    }

    if (profiles.specularOverrideProfile) {
        visitTexture(profiles.specularOverrideProfile->textureAsset,
                     profiles.specularOverrideProfile->texture);
    }
}

void MaterialRenderCache::AcquireProfileTextures(AssetId material, Storage& storage) noexcept {
    ForEachProfileTexture(
        storage, [this, &material](AssetId& asset, render::RenderProfileTexture&) noexcept {
            // 셰이더가 mip 수를 기술에서 읽으므로 모든 mip을 올려 둔다.
            if (auto acquired = textures_.Acquire(asset, TextureUserKind::Full); !acquired) {
                Log::Warning(LogMaterialRenderCache,
                             "Material {Asset} profile texture {Texture} could not be requested: "
                             "{Error}; it is drawn without that texture",
                             material, asset, ErrorCodeName(acquired.Error()));
                asset = AssetId{};
            }
        });
}

render::RenderProfileTexture MaterialRenderCache::ProfileTexture(AssetId material,
                                                                 AssetId texture) const noexcept {
    render::RenderProfileTexture out;
    TextureRenderInfo info;
    if (texture.IsNull() || !textures_.Find(texture, info, TextureUserKind::Full) ||
        info.handle.IsNull()) {
        return out;
    }

    if (info.dimension != graphics::TextureDimension::Texture2D || !ReadsAsFloat(info)) {
        Log::Warning(
            LogMaterialRenderCache,
            "Material {Asset} profile texture {Texture} is not a 2D texture that shaders read "
            "as float; it is drawn without that texture",
            material, texture);
        return out;
    }

    // GPU 텍스처의 크기와 mip 수다(건너뛴 선택 mip을 뺀다).
    out.texture = render::RenderTextureRef{info.handle.slot};
    out.width = math::Max(info.width >> info.baseMip, 1u);
    out.height = math::Max(info.height >> info.baseMip, 1u);
    out.mips = info.mips > info.baseMip ? info.mips - info.baseMip : 1u;
    return out;
}

bool MaterialRenderCache::ProfileTexturesSettled(AssetId material, Storage& storage) noexcept {
    bool settled = true;
    ForEachProfileTexture(
        storage, [this, &settled](const AssetId& asset, render::RenderProfileTexture&) noexcept {
            TextureRenderInfo info;
            settled = settled && (!textures_.Find(asset, info, TextureUserKind::Full) ||
                                  (info.state != TextureRenderState::Loading &&
                                   info.state != TextureRenderState::Uploading));
        });
    if (!settled) {
        return false;
    }

    // profile 텍스처는 늘 2D라 텍스처의 새 판을 기다리지 않는다(새 판이 오면 RefillTextures가
    // 바꾼다).
    ForEachProfileTexture(
        storage,
        [this, &material](const AssetId& asset, render::RenderProfileTexture& texture) noexcept {
            texture = ProfileTexture(material, asset);
        });
    return true;
}

bool MaterialRenderCache::FindTexture(const Storage& storage, usize index,
                                      TextureRenderInfo& out) const noexcept {
    return FindMaterialTexture(storage.textureUsers[index], out,
                               [&](TextureUserKind kind, TextureRenderInfo& info) noexcept {
                                   return textures_.Find(storage.textureAssets[index], info, kind);
                               });
}

bool MaterialRenderCache::TexturesSettled(AssetId material, Version& version,
                                          const Version* shown) noexcept {
    Storage& storage = *version.storage;
    if (!storage.textures.TryResize(storage.textureAssets.Size()) ||
        !storage.textureExtents.TryResize(storage.textureAssets.Size()) ||
        !storage.textureShapes.TryResize(storage.textureAssets.Size())) {
        return false;
    }

    for (usize index = 0; index < storage.textureAssets.Size(); ++index) {
        const AssetId texture = storage.textureAssets[index];
        storage.textures[index] = render::RenderTextureRef{};
        storage.textureExtents[index] = render::RenderTextureExtent{};
        storage.textureShapes[index] = TextureShape{};
        if (texture.IsNull()) {
            continue;
        }

        TextureRenderInfo info;
        if (!FindTexture(storage, index, info)) {
            continue;
        }

        // 그릴 만큼 올라올 때까지 기다린다. render target은 올릴 내용이 없어 만들기만 기다리므로
        // 바로 쓴다. 표에는 상주 mip과 상관없는 원래 크기를 적는다.
        if (info.state == TextureRenderState::Loading ||
            (info.state == TextureRenderState::Uploading && !info.isRenderTarget)) {
            return false;
        }

        if (info.refreshing) {
            // 이 판은 텍스처의 새 판에 맞춰 만들었을 수 있다(차원이 바뀌면 옛 텍스처를 읽지
            // 못한다). 새 판은 텍스처가 바뀔 때까지 기다리고, 처음 보이는 판은 빈 칸으로 시작해
            // RefillTextures가 채운다(연결이 첫 머티리얼을 기다리므로 여기서 막지 않는다).
            if (shown != nullptr) {
                return false;
            }

            storage.textureShapes[index].waiting = true;
            continue;
        }

        if (!ReadsAsFloat(info)) {
            // 빈 칸으로 둔다. 형식이 바뀌면 RefillTextures가 채운다.
            storage.textureShapes[index] = TextureShape{true, false, info.dimension};
            continue;
        }

        // Ready·Failed(장치 생성 실패)와 올리는 중인 render target은 handle이 있다.
        // CpuPlaceholder·로드 실패는 null이다.
        storage.textures[index] = render::RenderTextureRef{info.handle.slot};
        storage.textureExtents[index] = MaterialTextureExtentOf(info);
        storage.textureShapes[index] = TextureShape{!info.handle.IsNull(), false, info.dimension};
    }

    storage.desc.textures = storage.textures.View();
    storage.desc.textureExtents = storage.textureExtents.View();
    if (!ProfileTexturesSettled(material, storage)) {
        return false;
    }

    // 칸을 다 채운 때에 한 번만 알린다(위 loop는 다른 텍스처를 기다리는 동안 되풀이된다).
    // 새 판을 기다리는 칸은 RefillTextures가 그 새 판으로 정한다.
    for (usize index = 0; index < storage.textureAssets.Size(); ++index) {
        const AssetId texture = storage.textureAssets[index];
        TextureShape& shape = storage.textureShapes[index];
        TextureRenderInfo info;
        if (!shape.waiting && !texture.IsNull() && textures_.Find(texture, info) &&
            !ReadsAsFloat(info)) {
            shape.reportedInteger = true;
            if (!HasReportedInteger(shown, texture)) {
                ReportIntegerTexture(material, texture);
            }
        }
    }

    return true;
}

void MaterialRenderCache::ReportIntegerTexture(AssetId material, AssetId texture) const noexcept {
    Log::Error(LogMaterialRenderCache,
               "Material {Asset} cannot sample texture {Texture}: it is a render target with an "
               "integer format; the material is drawn without it",
               material, texture);
}

bool MaterialRenderCache::HasReportedInteger(const Version* shown, AssetId texture) noexcept {
    if (shown == nullptr || !shown->storage) {
        return false;
    }

    // 아직 Ready가 아닌 판은 칸의 상태를 채우지 않았다.
    const Storage& storage = *shown->storage;
    for (usize index = 0; index < storage.textureShapes.Size(); ++index) {
        if (storage.textureShapes[index].reportedInteger &&
            storage.textureAssets[index] == texture) {
            return true;
        }
    }

    return false;
}

bool MaterialRenderCache::RefillTextures(AssetId material, Version& version, const Version* shown,
                                         Span<const AssetId> changedTextures) noexcept {
    // Ready 전이면 표를 아직 채우지 않았다(TexturesSettled가 새 handle로 채운다).
    if (version.info.state != MaterialRenderState::Ready) {
        return false;
    }

    Storage& storage = *version.storage;
    bool refilled = false;
    const auto isChanged = [changedTextures](AssetId texture) noexcept {
        for (const AssetId changed : changedTextures) {
            if (changed == texture) {
                return true;
            }
        }

        return false;
    };
    ForEachProfileTexture(
        storage, [&](const AssetId& asset, render::RenderProfileTexture& texture) noexcept {
            if (isChanged(asset)) {
                texture = ProfileTexture(material, asset);
                refilled = true;
            }
        });
    for (usize index = 0; index < storage.textureAssets.Size(); ++index) {
        const AssetId texture = storage.textureAssets[index];
        const bool listed = isChanged(texture);

        TextureRenderInfo info;
        TextureShape& shape = storage.textureShapes[index];
        if (!(listed || shape.waiting) || texture.IsNull() || !FindTexture(storage, index, info)) {
            continue;
        }

        // 비워 둔 칸은 텍스처의 새 판이 실패해도(바뀐 목록에 없다) 옛 판으로 채운다.
        if (shape.waiting && info.refreshing && !listed) {
            continue;
        }

        shape.waiting = false;
        refilled = true;
        if (shape.known && !info.handle.IsNull() && shape.dimension != info.dimension) {
            // 지금 셰이더는 옛 차원으로 읽는다. 이 머티리얼의 새 판이 올 때까지 빈 칸으로 그린다.
            Log::Warning(LogMaterialRenderCache,
                         "Texture {Texture} changed its dimension; material {Asset} draws without "
                         "it until the material is refreshed",
                         texture, material);
            storage.textures[index] = render::RenderTextureRef{};
            storage.textureExtents[index] = render::RenderTextureExtent{};
            continue;
        }

        if (!ReadsAsFloat(info)) {
            if (!shape.reportedInteger && !HasReportedInteger(shown, texture)) {
                ReportIntegerTexture(material, texture);
            }

            storage.textures[index] = render::RenderTextureRef{};
            storage.textureExtents[index] = render::RenderTextureExtent{};
            shape = TextureShape{true, false, info.dimension, true};
            continue;
        }

        storage.textures[index] = render::RenderTextureRef{info.handle.slot};
        storage.textureExtents[index] = MaterialTextureExtentOf(info);
        if (!info.handle.IsNull()) {
            shape = TextureShape{true, false, info.dimension};
        }
    }

    return refilled;
}

void MaterialRenderCache::Fail(AssetId material, const Entry& entry, Version& version,
                               ErrorCode error) noexcept {
    version.info = MaterialRenderInfo{};
    version.info.state = MaterialRenderState::Failed;
    version.info.error = error;
    if (&version == entry.next.Get()) {
        Log::Error(LogMaterialRenderCache,
                   "The new version of material {Asset} could not be prepared for rendering: "
                   "{Error}; the current version stays",
                   material, ErrorCodeName(error));
        return;
    }

    Log::Warning(LogMaterialRenderCache,
                 "Material {Asset} could not be prepared for rendering: {Error}; the engine "
                 "default material is drawn instead",
                 material, ErrorCodeName(error));
}

void MaterialRenderCache::ReleaseTextures(Version& version) noexcept {
    if (!version.storage) {
        return;
    }

    RemoveUnmeasured(version);
    const Storage& storage = *version.storage;
    for (usize index = 0; index < storage.textureAssets.Size(); ++index) {
        if (!storage.textureAssets[index].IsNull()) {
            (void)textures_.Release(storage.textureAssets[index], storage.textureUsers[index]);
        }
    }

    ForEachProfileTexture(*version.storage,
                          [this](const AssetId& asset, render::RenderProfileTexture&) noexcept {
                              (void)textures_.Release(asset, TextureUserKind::Full);
                          });

    version.storage->textureAssets.Clear();
    version.storage->textureUsers.Clear();
    version.storage->textureErrors.Clear();
    version.storage->profiles.Clear();
}

void MaterialRenderCache::SyncUnmeasured(AssetId material, Entry& entry) noexcept {
    const bool wanted = entry.unmeasuredUsers != 0;
    SyncUnmeasured(material, wanted, entry.current);
    if (entry.next) {
        SyncUnmeasured(material, wanted, *entry.next);
    }
}

void MaterialRenderCache::SyncUnmeasured(AssetId material, bool wanted, Version& version) noexcept {
    // 풀기 전이거나 실패한 판에는 텍스처가 없다. 풀고 나면 Update가 다시 부른다.
    const MaterialRenderState state = version.info.state;
    const bool hasTextures =
        state == MaterialRenderState::WaitingTextures || state == MaterialRenderState::Ready;
    if (!hasTextures || version.unmeasuredCounted == wanted) {
        return;
    }

    if (!wanted) {
        RemoveUnmeasured(version);
        return;
    }

    TextureStreamer& streamer = textures_.Streamer();
    const Array<AssetId>& textures = version.storage->textureAssets;
    for (usize index = 0; index < textures.Size(); ++index) {
        if (textures[index].IsNull()) {
            continue;
        }

        auto added = streamer.AddUnmeasuredUser(textures[index]);
        if (added) {
            continue;
        }

        for (usize taken = 0; taken < index; ++taken) {
            if (!textures[taken].IsNull()) {
                streamer.RemoveUnmeasuredUser(textures[taken]);
            }
        }

        if (!unmeasuredFailureLogged_) {
            unmeasuredFailureLogged_ = true;
            Log::Warning(LogMaterialRenderCache,
                         "The textures of material {Asset} could not be kept at full resolution: "
                         "{Error}; this is tried again every frame",
                         material, ErrorCodeName(added.Error()));
        }

        return;
    }

    version.unmeasuredCounted = true;
    unmeasuredFailureLogged_ = false;
}

void MaterialRenderCache::RemoveUnmeasured(Version& version) noexcept {
    if (!version.unmeasuredCounted) {
        return;
    }

    version.unmeasuredCounted = false;
    for (const AssetId& texture : version.storage->textureAssets) {
        if (!texture.IsNull()) {
            textures_.Streamer().RemoveUnmeasuredUser(texture);
        }
    }
}

bool MaterialRenderCache::Find(AssetId material, MaterialRenderInfo& out) const noexcept {
    const Entry* entry = entries_.Find(material);
    if (entry == nullptr) {
        return false;
    }

    out = entry->current.info;
    out.version = entry->current.shown;
    out.refreshFailed = entry->refreshFailed;
    out.refreshPending = IsRefreshPending(material, *entry);
    out.revision = entry->revision;
    out.isRefreshing = static_cast<bool>(entry->next);
    return true;
}

void MaterialRenderCache::Shutdown() noexcept {
    if (shutDown_) {
        return;
    }

    shutDown_ = true;
    ReleaseRetired(RetiredCount());
    entries_.ForEach([this](const AssetId&, Entry& entry) noexcept {
        DropNext(entry);
        ReleaseTextures(entry.current);
    });
    entries_.Clear();
}

uint32 MaterialRenderCache::CountIn(MaterialRenderState state) const noexcept {
    uint32 count = 0;
    entries_.ForEach([state, &count](const AssetId&, const Entry& entry) noexcept {
        count += entry.current.info.state == state ? 1u : 0u;
    });
    return count;
}

uint32 MaterialRenderCache::UsersOf(AssetId material) const noexcept {
    const Entry* entry = entries_.Find(material);
    return entry != nullptr ? entry->users : 0u;
}

uint32 MaterialRenderCache::UnmeasuredUsersOf(AssetId material) const noexcept {
    const Entry* entry = entries_.Find(material);
    return entry != nullptr ? entry->unmeasuredUsers : 0u;
}

} // namespace rocks
