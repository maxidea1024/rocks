#include <WorldIntegration/Materials/RuntimeMaterialRenderCache.h>

#include "FindMaterialTexture.h"
#include "MaterialTextureExtentOf.h"
#include "MaterialTextureScales.h"
#include "MaterialTextureUsers.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <GraphicsTypes/TextureDimension.h>
#include <MaterialRuntime/DynamicMaterialInstance.h>
#include <MaterialRuntime/MaterialParameterLookup.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/MaterialTextureFit.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <WorldIntegration/Rendering/RenderSceneResources.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogRuntimeMaterial{"WorldIntegration.Materials"};

// 파라미터에 이 차원의 텍스처를 넣을 수 있는가다. 쿠킹한 셰이더가 읽지 않는 파라미터(None — 접힌
// 분기, 다른 품질에서만 쓰는 텍스처)는 묶을 자리가 없으므로 무엇이든 받는다.
bool RuntimeTextureFits(material::MaterialTextureKind kind,
                        graphics::TextureDimension dimension) noexcept {
    return kind == material::MaterialTextureKind::None ||
           material::MaterialTextureFits(kind, dimension);
}

RuntimeMaterialParameter RuntimeParameterOf(const RuntimeMaterialValue& value) noexcept {
    return value.byKey ? RuntimeMaterialParameter(value.key) : RuntimeMaterialParameter(value.name);
}

// 부모 테이블에서 parameter의 번호다.
Result<uint32> FindRuntimeParameter(const MaterialRenderInfo& parent,
                                    const RuntimeMaterialParameter& parameter) noexcept {
    return parameter.key != nullptr
               ? material::FindMaterialParameter(parent.desc->parameters, *parameter.key)
               : material::FindMaterialParameter(parent.desc->parameters, parameter.name);
}

// 부모의 가상 텍스처 파라미터 가운데 parameter가 몇 번째인가다. 부모 테이블 뒤에 붙인 런타임 칸의
// 차례다.
uint32 VirtualTextureOrdinal(Span<const material::MaterialParameterInfo> parameters,
                             uint32 parameter) noexcept {
    uint32 ordinal = 0;
    for (uint32 index = 0; index < parameter; ++index) {
        ordinal += parameters[index].type == material::MaterialParameterType::RuntimeVirtualTexture
                       ? 1u
                       : 0u;
    }

    return ordinal;
}

// 이미 알린 문제(RuntimeMaterialStore::NoteReported) 가운데 텍스처의 것이다. 나머지는 값의
// 번호(32 bit)다. 1 << 62는 이 캐시를 쓰는 쪽의 것이다(NoteReported).
constexpr uint64 TextureProblemBit = 1ull << 63;

} // namespace

// 렌더러가 빌리는 값 사본 하나다. 만든 뒤 바뀌지 않는다.
struct RuntimeMaterialRenderCache::Snapshot {
    Snapshot(Allocator& allocator, material::DynamicMaterialInstance&& instance) noexcept
        : values(Move(instance)), textures(allocator), textureExtents(allocator),
          textureAssets(allocator), textureErrors(allocator), textureScales(allocator),
          renderTargets(allocator), virtualTextures(allocator), held(allocator) {
    }

    material::DynamicMaterialInstance values;
    Array<render::RenderTextureRef> textures;
    Array<render::RenderTextureExtent> textureExtents;
    Array<AssetId> textureAssets;
    Array<ErrorCode> textureErrors;
    Array<MaterialTextureScale> textureScales;
    Array<RuntimeRenderTargetId> renderTargets;
    // 부모 테이블과, 부모의 가상 텍스처 파라미터마다 하나씩 붙인 런타임 칸이다. 에셋의 id라 읽기를
    // 기다리지 않는다.
    Array<render::RenderVirtualTextureId> virtualTextures;
    struct HeldTexture {
        RuntimeMaterialTexture texture;
        TextureUserKind user = TextureUserKind::Streamed;
    };

    // 이 사본이 사용자를 잡은 텍스처다(부모 칸은 부모가 잡고 있다).
    Array<HeldTexture> held;
    render::RenderMaterialDesc desc;
    render::LaneMarker marker;
    bool markerSet = false;
    // 놓을 목록의 다음 사본이다.
    UniquePtr<Snapshot> next;
};

// 부모의 텍스처 파라미터 하나에 붙인 런타임 텍스처 칸이다.
struct RuntimeMaterialRenderCache::Cell {
    // 부모 파라미터 테이블의 번호다.
    uint32 parameter = 0;
    // 그 파라미터를 읽는 셰이더 텍스처의 종류다(어느 artifact도 읽지 않으면 None).
    material::MaterialTextureKind kind = material::MaterialTextureKind::None;
    // wanted를 잡는 사용자 종류다. 셰이더가 그 파라미터의 모든 mip을 필요로 하면 Full이다.
    TextureUserKind user = TextureUserKind::Streamed;
    // shown을 잡은 사용자 종류다. 부모가 바뀌어 user가 바뀐 뒤에도 새로 잡을 때까지 옛것이다.
    TextureUserKind shownUser = TextureUserKind::Streamed;
    // 저장소가 바라는 값과 지금 보이는 값이다. 둘 다 텍스처 사용자를 하나씩 잡는다.
    RuntimeMaterialTexture wanted;
    RuntimeMaterialTexture shown;
    render::RenderTextureRef shownRef;
    render::RenderTextureExtent shownExtent;
    bool hasWanted = false;
    bool hasShown = false;
    // wanted를 잡지 못했거나 쓸 수 없다(값이 바뀔 때까지 다시 보지 않는다).
    bool rejected = false;
    bool wantedHeld = false;
    // wanted가 정한 때에 바로 보이지 못했다. 다음에 보이면 늦게 바뀐 것이다(lateTextureRevision).
    bool late = false;
};

// 부모 한 판의 파라미터 테이블에 맞춘 배치다: 텍스처 칸과, 저장소의 값을 어디까지 옮겼는지.
struct RuntimeMaterialRenderCache::Layout {
    explicit Layout(Allocator& allocator) noexcept : cells(allocator) {
    }

    MaterialRenderInfo parentInfo;
    Array<Cell> cells;
    uint64 seenVersion = 0;
    uint64 seenTextureVersion = 0;
    bool seen = false;
    // 새 사본을 만들어야 한다.
    bool dirty = true;
    // 읽는 중인 칸이 있다.
    bool waiting = false;
    // 렌더러에 있는 옛 판이다(Entry::kept). 같은 문제를 두 번 알리지 않게 로그를 남기지 않는다.
    bool kept = false;
};

struct RuntimeMaterialRenderCache::Entry {
    Entry(Allocator& allocator, RuntimeMaterialId ownId, AssetId parentAsset) noexcept
        : id(ownId), parent(parentAsset), layout(allocator), unmeasuredTextures(allocator) {
    }

    RuntimeMaterialId id;
    AssetId parent;
    uint32 users = 1;
    // users 가운데 텍스처의 크기를 재지 않는 사용자다.
    uint32 unmeasuredUsers = 0;
    MaterialRenderInfo info;
    // 지금 부모 판의 배치다(부모 정보는 열린 뒤 부모 사용자를 놓을 때까지 유효하다).
    Layout layout;
    // 부모가 열렸다(layout이 찼다).
    bool opened = false;
    // 렌더러가 받은 사본의 배치다. 부모의 새 판을 연 뒤 새 사본이 받아들여질 때까지만 있다. 그동안
    // 연결이 옛 판을 놓지 않는다(refreshPending).
    UniquePtr<Layout> kept;
    // kept 배치로 만든, 아직 보내지 않은 사본이다.
    UniquePtr<Snapshot> held;
    // 보이는 삽입 텍스처의 내용이 바뀐 번호다(RenderMaterialDesc::textureContentRevision).
    uint64 textureContentRevision = 0;
    // 텍스처의 그림이 늦게 바뀐 번호다(RenderMaterialDesc::lateTextureRevision). 값을 바꾼 쪽은
    // Update가 새 텍스처를 언제 보일지 모른다.
    uint64 lateTextureRevision = 0;
    // 지금 사본의 번호다(ValuesRevision).
    uint64 valuesRevision = 0;
    // 지금 사본이 옛 판을 빌린다(새 판으로 다시 만들어야 한다).
    bool rebuildPending = false;
    // 렌더러가 옛 판을 빌린 사본을 쓸 수 있다(새 사본을 받을 때까지).
    bool refreshPending = false;
    bool failureReported = false;
    // 지금 사본, 렌더러가 받아들인 앞 사본(current를 아직 받지 않았을 때만), 놓을 사본들이다.
    UniquePtr<Snapshot> current;
    UniquePtr<Snapshot> accepted;
    UniquePtr<Snapshot> retired;
    bool currentSent = false;
    // 부모를 MaterialUserKind::Unmeasured로 하나 더 잡았다.
    bool parentUnmeasured = false;
    // 재지 않는 사용자를 다시 맞춰야 한다(사용자나 사본의 텍스처가 바뀌었다).
    bool unmeasuredDirty = false;
    bool unmeasuredFailureReported = false;
    // 쓰는 텍스처가 마지막으로 바뀐 때다(RuntimeMaterialRenderCache::textureChangeSerial_).
    uint64 textureChangeSerial = 0;
    // 재지 않는 사용자를 하나씩 더해 둔 자기 텍스처다(부모의 것은 부모가 센다).
    Array<AssetId> unmeasuredTextures;
};

RuntimeMaterialRenderCache::RuntimeMaterialRenderCache(Allocator& allocator,
                                                       RenderSceneResources& resources) noexcept
    : allocator_(allocator), resources_(resources), stores_(allocator), entries_(allocator),
      laneUsers_(allocator) {
}

RuntimeMaterialRenderCache::~RuntimeMaterialRenderCache() noexcept {
    entries_.ForEach([this](const RuntimeMaterialId&, UniquePtr<Entry>& entry) noexcept {
        ReleaseEntry(*entry);
    });
    entries_.Clear();
}

Result<void> RuntimeMaterialRenderCache::AttachStore(const RuntimeMaterialStore& store,
                                                     NamePool* names) noexcept {
    if (auto pushed = stores_.TryPushBack(AttachedStore{&store, names}); !pushed) {
        return Result<void>::Failure(pushed.Error());
    }

    return Result<void>::Success();
}

void RuntimeMaterialRenderCache::DetachStore(const RuntimeMaterialStore& store) noexcept {
    for (usize index = 0; index < stores_.Size(); ++index) {
        if (stores_[index].store == &store) {
            (void)stores_.TryRemoveAtSwap(index);
            return;
        }
    }
}

const RuntimeMaterialRenderCache::AttachedStore*
RuntimeMaterialRenderCache::StoreOf(RuntimeMaterialId id) const noexcept {
    for (const AttachedStore& attached : stores_) {
        if (attached.store->StoreId() == id.store) {
            return &attached;
        }
    }

    return nullptr;
}

RuntimeMaterialRenderCache::Entry*
RuntimeMaterialRenderCache::FindEntry(RuntimeMaterialId id) noexcept {
    UniquePtr<Entry>* found = entries_.Find(id);
    return found != nullptr ? found->Get() : nullptr;
}

const RuntimeMaterialRenderCache::Entry*
RuntimeMaterialRenderCache::FindEntry(RuntimeMaterialId id) const noexcept {
    const UniquePtr<Entry>* found = entries_.Find(id);
    return found != nullptr ? found->Get() : nullptr;
}

Result<void> RuntimeMaterialRenderCache::Acquire(RuntimeMaterialId id,
                                                 MaterialUserKind kind) noexcept {
    const uint32 unmeasured = kind == MaterialUserKind::Unmeasured ? 1u : 0u;
    if (Entry* existing = FindEntry(id)) {
        ++existing->users;
        existing->unmeasuredUsers += unmeasured;
        existing->unmeasuredDirty = existing->unmeasuredDirty || unmeasured != 0;
        SyncUnmeasured(*existing);
        return Result<void>::Success();
    }

    const AttachedStore* attached = StoreOf(id);
    const RuntimeMaterialStore::Record* record =
        attached != nullptr ? attached->store->Find(id) : nullptr;
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto entry = UniquePtr<Entry>::TryMake(allocator_, allocator_, id, record->parent);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    // 재지 않는 사용자가 있는 동안의 것은 SyncUnmeasured가 따로 잡는다.
    if (auto acquired = resources_.AcquireMaterial(record->parent, MaterialUserKind::Measured);
        !acquired) {
        return acquired;
    }

    Entry& made = *entry.Value();
    made.unmeasuredUsers = unmeasured;
    made.unmeasuredDirty = unmeasured != 0;
    if (auto inserted = entries_.Insert(id, Move(entry.Value())); !inserted) {
        resources_.ReleaseMaterial(record->parent, MaterialUserKind::Measured);
        return Result<void>::Failure(inserted.Error());
    }

    // 부모가 이미 준비됐으면 이번 프레임에 바로 그릴 수 있게 한다.
    UpdateEntry(made);
    SyncUnmeasured(made);
    return Result<void>::Success();
}

void RuntimeMaterialRenderCache::Release(RuntimeMaterialId id, MaterialUserKind kind) noexcept {
    Entry* entry = FindEntry(id);
    if (entry == nullptr) {
        return;
    }

    const bool unmeasured = kind == MaterialUserKind::Unmeasured;
    if ((unmeasured ? entry->unmeasuredUsers : entry->users - entry->unmeasuredUsers) == 0) {
        // 잡은 종류와 다른 종류로 놓았다. 사용자가 새어 머티리얼이 메모리에 남는다.
        Log::Error(LogRuntimeMaterial,
                   "Runtime material {Index} was released as a {Kind} user but has no such user",
                   id.slot.index, unmeasured ? "unmeasured" : "measured");
        return;
    }

    if (unmeasured) {
        --entry->unmeasuredUsers;
        entry->unmeasuredDirty = true;
    }

    if (--entry->users != 0) {
        SyncUnmeasured(*entry);
        return;
    }

    ReleaseEntry(*entry);
    (void)entries_.Erase(id);
}

void RuntimeMaterialRenderCache::ReleaseEntry(Entry& entry) noexcept {
    entry.unmeasuredUsers = 0;
    entry.unmeasuredDirty = true;
    SyncUnmeasured(entry);
    DropSnapshot(entry.current);
    DropSnapshot(entry.accepted);
    DropKept(entry);
    while (entry.retired) {
        unmarkedRetired_ -= entry.retired->markerSet ? 0u : 1u;
        --retiredCount_;
        UniquePtr<Snapshot> next = Move(entry.retired->next);
        DropSnapshot(entry.retired);
        entry.retired = Move(next);
    }

    DropCells(entry.layout.cells);
    resources_.ReleaseMaterial(entry.parent, MaterialUserKind::Measured);
}

void RuntimeMaterialRenderCache::SyncUnmeasured(Entry& entry) noexcept {
    if (!entry.unmeasuredDirty) {
        return;
    }

    if (auto counted = CountUnmeasured(entry); !counted) {
        if (!entry.unmeasuredFailureReported) {
            entry.unmeasuredFailureReported = true;
            Log::Warning(LogRuntimeMaterial,
                         "The textures of a runtime material of {Asset} could not be kept at full "
                         "resolution: {Error}; this is tried again every frame",
                         entry.parent, ErrorCodeName(counted.Error()));
        }

        return;
    }

    entry.unmeasuredDirty = false;
    entry.unmeasuredFailureReported = false;
}

Result<void> RuntimeMaterialRenderCache::CountUnmeasured(Entry& entry) noexcept {
    const bool wanted = entry.unmeasuredUsers != 0;
    if (wanted && !entry.parentUnmeasured) {
        if (auto acquired = resources_.AcquireMaterial(entry.parent, MaterialUserKind::Unmeasured);
            !acquired) {
            return acquired;
        }

        entry.parentUnmeasured = true;
    } else if (!wanted && entry.parentUnmeasured) {
        entry.parentUnmeasured = false;
        resources_.ReleaseMaterial(entry.parent, MaterialUserKind::Unmeasured);
    }

    TextureUseRecorder* uses = resources_.TextureUses();
    if (uses == nullptr) {
        return Result<void>::Success();
    }

    // 렌더러가 그리는 사본과 곧 그릴 사본의 텍스처다. 새것을 먼저 더하고 옛것을 뺀다.
    Array<AssetId> next(allocator_);
    if (wanted) {
        const Snapshot* const shown[] = {entry.current.Get(), entry.accepted.Get(),
                                         entry.held.Get()};
        for (const Snapshot* snapshot : shown) {
            const usize count = snapshot != nullptr ? snapshot->held.Size() : 0;
            if (auto reserved = next.TryEnsureCapacity(next.Size() + count); !reserved) {
                return reserved;
            }

            for (usize index = 0; index < count; ++index) {
                if (!snapshot->held[index].texture.asset.IsNull()) {
                    (void)next.TryPushBack(snapshot->held[index].texture.asset);
                }
            }
        }
    }

    for (usize index = 0; index < next.Size(); ++index) {
        if (auto added = uses->AddUnmeasuredUser(next[index]); !added) {
            for (usize taken = 0; taken < index; ++taken) {
                uses->RemoveUnmeasuredUser(next[taken]);
            }

            return added;
        }
    }

    for (const AssetId& texture : entry.unmeasuredTextures) {
        uses->RemoveUnmeasuredUser(texture);
    }

    entry.unmeasuredTextures = Move(next);
    return Result<void>::Success();
}

void RuntimeMaterialRenderCache::NoteTextureChange(Entry& entry) noexcept {
    entry.textureChangeSerial = textureChangeSerial_;
    hasTextureChanges_ = true;
}

bool RuntimeMaterialRenderCache::HaveTexturesChanged(RuntimeMaterialId id) const noexcept {
    const UniquePtr<Entry>* entry = entries_.Find(id);
    return entry != nullptr && (*entry)->textureChangeSerial == textureChangeSerial_;
}

void RuntimeMaterialRenderCache::ClearTextureChanges() noexcept {
    if (hasTextureChanges_) {
        ++textureChangeSerial_;
        hasTextureChanges_ = false;
    }
}

void RuntimeMaterialRenderCache::DropKept(Entry& entry) noexcept {
    entry.unmeasuredDirty = true;
    DropSnapshot(entry.held);
    if (entry.kept) {
        DropCells(entry.kept->cells);
        entry.kept.Reset();
    }
}

void RuntimeMaterialRenderCache::DropCells(Array<Cell>& cells) noexcept {
    for (Cell& cell : cells) {
        if (cell.wantedHeld) {
            Drop(cell.wanted, cell.user);
        }

        if (cell.hasShown) {
            Drop(cell.shown, cell.shownUser);
        }
    }

    cells.Clear();
}

Result<void> RuntimeMaterialRenderCache::Hold(const RuntimeMaterialTexture& texture,
                                              TextureUserKind user) noexcept {
    if (const RenderTargetRef cached = texture.Cached(); !cached.IsNull()) {
        return resources_.AcquireTexture(cached, user);
    }

    if (!texture.lane.IsNull()) {
        auto users = laneUsers_.FindOrAdd(texture.lane.slot, LaneTexture{});
        if (!users) {
            return Result<void>::Failure(users.Error());
        }

        ++users.Value().value->users;
    }

    return Result<void>::Success();
}

void RuntimeMaterialRenderCache::Drop(const RuntimeMaterialTexture& texture,
                                      TextureUserKind user) noexcept {
    if (const RenderTargetRef cached = texture.Cached(); !cached.IsNull()) {
        resources_.ReleaseTexture(cached, user);
        return;
    }

    if (texture.lane.IsNull()) {
        return;
    }

    if (LaneTexture* lane = laneUsers_.Find(texture.lane.slot);
        lane != nullptr && --lane->users == 0) {
        (void)laneUsers_.Erase(texture.lane.slot);
    }
}

void RuntimeMaterialRenderCache::DropSnapshot(UniquePtr<Snapshot>& snapshot) noexcept {
    if (!snapshot) {
        return;
    }

    for (const Snapshot::HeldTexture& held : snapshot->held) {
        Drop(held.texture, held.user);
    }

    snapshot.Reset();
}

void RuntimeMaterialRenderCache::NoteLaneTextureContent(render::RenderHandle texture) noexcept {
    LaneTexture* lane = texture.IsNull() ? nullptr : laneUsers_.Find(texture.slot);
    if (lane != nullptr) {
        lane->contentChanged = true;
        laneContentChanged_ = true;
    }
}

void RuntimeMaterialRenderCache::ApplyLaneContentChanges() noexcept {
    if (!laneContentChanged_) {
        return;
    }

    laneContentChanged_ = false;
    const auto note = [this](Layout& layout) noexcept {
        for (const Cell& cell : layout.cells) {
            if (!cell.hasShown || cell.shown.lane.IsNull()) {
                continue;
            }

            const LaneTexture* lane = laneUsers_.Find(cell.shown.lane.slot);
            if (lane != nullptr && lane->contentChanged) {
                layout.dirty = true;
                return true;
            }
        }

        return false;
    };
    entries_.ForEach([&note](const RuntimeMaterialId&, UniquePtr<Entry>& entry) noexcept {
        const bool changed = note(entry->layout);
        const bool keptChanged = entry->kept && note(*entry->kept);
        entry->textureContentRevision += changed || keptChanged ? 1u : 0u;
    });
    laneUsers_.ForEach(
        [](const SlotHandle&, LaneTexture& lane) noexcept { lane.contentChanged = false; });
}

void RuntimeMaterialRenderCache::NoteRefreshed(const RenderResourceSwap& swap) noexcept {
    const auto listed = [](const Array<AssetId>& assets, AssetId asset) noexcept {
        for (const AssetId changed : assets) {
            if (changed == asset) {
                return true;
            }
        }

        return false;
    };
    const auto replaced = [&swap, &listed](const RuntimeMaterialTexture& texture) noexcept {
        if (texture.renderTarget.IsNull()) {
            return listed(swap.textures, texture.asset);
        }

        for (const RuntimeRenderTargetId changed : swap.renderTargets) {
            if (changed == texture.renderTarget) {
                return true;
            }
        }

        return false;
    };
    entries_.ForEach([&](const RuntimeMaterialId&, UniquePtr<Entry>& held) noexcept {
        Entry& entry = *held;
        const bool parentChanged =
            listed(swap.materials, entry.parent) || listed(swap.refilledMaterials, entry.parent);
        const auto refresh = [&](Layout& layout) noexcept {
            bool shownChanged = false;
            for (Cell& cell : layout.cells) {
                if (cell.rejected && replaced(cell.wanted)) {
                    // 쓸 수 없던 텍스처를 고쳤을 수 있다.
                    cell.rejected = false;
                    cell.late = true;
                    layout.waiting = true;
                }

                if (cell.hasShown && replaced(cell.shown)) {
                    entry.lateTextureRevision += RefreshShown(entry, layout, cell) ? 1u : 0u;
                    shownChanged = true;
                }
            }

            layout.dirty = layout.dirty || shownChanged;
            return shownChanged;
        };
        const bool texturesChanged = refresh(entry.layout);
        if (entry.kept) {
            (void)refresh(*entry.kept);
        }

        if (!parentChanged && !texturesChanged) {
            return;
        }

        if (entry.current && (entry.currentSent || entry.accepted)) {
            entry.rebuildPending = true;
            entry.refreshPending = true;
        } else if (entry.current) {
            // 렌더러가 빌리지 않는 사본이 옛 판을 붙잡게 두지 않는다. 저장소에서 지워진 머티리얼은
            // 다시 만들지 못하므로 끝나지 않는다.
            DropCurrent(entry);
        }

        if (!parentChanged) {
            return;
        }

        // 부모 테이블을 다시 연다. 옛 판은 사본이 있을 때만 남아 있으므로, 없으면 칸도 버린다.
        entry.opened = false;
        if (!entry.current) {
            DropCells(entry.layout.cells);
            entry.info = MaterialRenderInfo{};
        } else if (entry.info.state == MaterialRenderState::Failed) {
            entry.info = MaterialRenderInfo{};
        }
    });
}

void RuntimeMaterialRenderCache::DropCurrent(Entry& entry) noexcept {
    DropSnapshot(entry.current);
    entry.unmeasuredDirty = true;
    entry.rebuildPending = false;
    entry.layout.dirty = true;
    if (entry.info.state != MaterialRenderState::Failed) {
        entry.info = MaterialRenderInfo{};
    }
}

bool RuntimeMaterialRenderCache::RefreshShown(const Entry& entry, const Layout& layout,
                                              Cell& cell) noexcept {
    TextureRenderInfo info;
    if (FindTexture(cell.shown.Cached(), cell.shownUser, info) && !info.handle.IsNull() &&
        info.state != TextureRenderState::Failed && ReadsAsFloat(info) &&
        RuntimeTextureFits(cell.kind, info.dimension)) {
        cell.shownRef = render::RenderTextureRef{info.handle.slot};
        cell.shownExtent = MaterialTextureExtentOf(info);
        // 모양이 바뀐 render target은 지워진 채로 온다. 그것으로 페이지를 다시 그리면 있던 그림을
        // 잃는다. 그 내용이 바뀐 것도 페이지에 알리지 않는다.
        return !info.isRenderTarget;
    }

    if (!layout.kept) {
        Log::Warning(
            LogRuntimeMaterial,
            "Runtime material of {Asset} cannot use the new version of texture {Texture} "
            "({State}, dimension {Dimension}, format {Format}); the texture of the parent is "
            "drawn instead",
            entry.parent, cell.shown.Cached(), TextureRenderStateName(info.state),
            static_cast<uint32>(info.dimension), graphics::PixelFormatName(info.format));
    }

    cell.rejected = cell.rejected || (cell.hasWanted && cell.wanted == cell.shown);
    Drop(cell.shown, cell.shownUser);
    cell.hasShown = false;
    return true;
}

bool RuntimeMaterialRenderCache::FindTexture(const RenderTargetRef& texture, TextureUserKind user,
                                             TextureRenderInfo& out) const noexcept {
    return FindMaterialTexture(user, out,
                               [&](TextureUserKind kind, TextureRenderInfo& info) noexcept {
                                   return resources_.FindTexture(texture, kind, info);
                               });
}

bool RuntimeMaterialRenderCache::IsRebuildPending(RuntimeMaterialId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr && entry->rebuildPending;
}

Result<void> RuntimeMaterialRenderCache::CheckLatest(RuntimeMaterialId id) const noexcept {
    const Entry* entry = FindEntry(id);
    const AttachedStore* attached = StoreOf(id);
    const RuntimeMaterialStore::Record* record =
        attached != nullptr ? attached->store->Find(id) : nullptr;
    if (entry == nullptr || record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 부모의 새 판을 기다리는 동안 옛 배치(kept)로 보내는 사본은 최신이 아니다.
    const Layout& layout = entry->layout;
    if (!entry->current || !entry->opened || !layout.seen ||
        layout.seenVersion != record->version || layout.dirty || layout.waiting ||
        entry->rebuildPending) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (const Cell& cell : layout.cells) {
        if (cell.hasWanted && cell.rejected) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
    }

    return Result<void>::Success();
}

bool RuntimeMaterialRenderCache::HasPendingRefresh() const noexcept {
    bool pending = false;
    entries_.ForEach([&pending](const RuntimeMaterialId&, const UniquePtr<Entry>& entry) noexcept {
        pending = pending || entry->refreshPending;
    });
    return pending;
}

void RuntimeMaterialRenderCache::Update() noexcept {
    ApplyLaneContentChanges();
    entries_.ForEach([this](const RuntimeMaterialId&, UniquePtr<Entry>& entry) noexcept {
        UpdateEntry(*entry);
        SyncUnmeasured(*entry);
    });
}

void RuntimeMaterialRenderCache::UpdateEntry(Entry& entry) noexcept {
    if (entry.info.state == MaterialRenderState::Failed) {
        return;
    }

    if (!entry.opened) {
        MaterialRenderInfo parent;
        if (!resources_.FindMaterial(entry.parent, parent)) {
            return;
        }

        if (parent.state == MaterialRenderState::Failed) {
            Fail(entry, parent.error);
            return;
        }

        if (parent.desc == nullptr) {
            return;
        }

        if (auto opened = Open(entry, parent); !opened) {
            // 할당 실패다. 다음 Update에서 다시 한다.
            ReportRetry(entry, opened.Error());
            return;
        }
    }

    const AttachedStore* attached = StoreOf(entry.id);
    const RuntimeMaterialStore::Record* record =
        attached != nullptr ? attached->store->Find(entry.id) : nullptr;
    SyncLayout(entry, entry.layout, record);

    // 처음에는 정한 텍스처를 모두 읽을 때까지 기다린다(그 뒤에는 칸마다 앞 텍스처를 쓴다).
    if (!entry.current && entry.layout.waiting) {
        entry.info.state = MaterialRenderState::WaitingTextures;
        return;
    }

    // 저장소에서 지워졌으면 마지막 사본으로 남는다(장면이 곧 놓는다). 사본을 만들기 전이면 부모
    // 값으로 그리지 않고 읽는 중으로 둔다.
    if (!entry.layout.dirty || record == nullptr) {
        return;
    }

    if (auto built = BuildCurrent(entry, *record); !built) {
        // 부모 테이블이 손상됐으면 첫 사본부터 만들지 못한다.
        if (built.Error() == ErrorCode::CorruptData) {
            Fail(entry, built.Error());
            return;
        }

        // 할당 실패다. 앞 사본으로 그리고 다음 Update에서 다시 만든다.
        ReportRetry(entry, built.Error());
        return;
    }

    entry.failureReported = false;
    entry.layout.dirty = false;
}

void RuntimeMaterialRenderCache::SyncLayout(Entry& entry, Layout& layout,
                                            const RuntimeMaterialStore::Record* record) noexcept {
    if (record != nullptr && (!layout.seen || record->version != layout.seenVersion)) {
        if (!layout.seen || record->textureVersion != layout.seenTextureVersion) {
            SyncCells(layout, *record);
            layout.seenTextureVersion = record->textureVersion;
            layout.waiting = true;
        }

        layout.seen = true;
        layout.seenVersion = record->version;
        layout.dirty = true;
    }

    if (layout.waiting) {
        layout.waiting = false;
        for (Cell& cell : layout.cells) {
            const bool loading = ResolveCell(entry, layout, cell);
            layout.waiting = layout.waiting || loading;
            // 첫 사본은 텍스처를 모두 기다리므로 늦지 않는다. 다 정해지면 다음 변화는 처음부터
            // 센다.
            cell.late = loading && (cell.late || static_cast<bool>(entry.current));
        }
    }
}

void RuntimeMaterialRenderCache::ReportRetry(Entry& entry, ErrorCode error) noexcept {
    if (entry.failureReported) {
        return;
    }

    entry.failureReported = true;
    Log::Error(LogRuntimeMaterial,
               "Runtime material values of {Asset} could not be prepared ({Error}); they are "
               "retried every frame",
               entry.parent, ErrorCodeName(error));
}

Result<void> RuntimeMaterialRenderCache::Open(Entry& entry,
                                              const MaterialRenderInfo& parent) noexcept {
    const render::RenderMaterialDesc& desc = *parent.desc;
    Array<Cell> cells(allocator_);
    for (usize index = 0; index < desc.parameters.Size(); ++index) {
        if (desc.parameters[index].type != material::MaterialParameterType::Texture) {
            continue;
        }

        Cell cell;
        cell.parameter = static_cast<uint32>(index);
        for (const material::MaterialArtifact& artifact : desc.artifacts) {
            for (const material::MaterialTextureSlot& slot : artifact.textures) {
                if (slot.parameter == cell.parameter &&
                    cell.kind == material::MaterialTextureKind::None) {
                    cell.kind = slot.kind;
                }
            }
        }

        cell.user = MaterialTextureParameterUser(desc, cell.parameter);
        if (auto pushed = cells.TryPushBack(cell); !pushed) {
            return Result<void>::Failure(pushed.Error());
        }
    }

    // 렌더러가 앞 판의 사본을 가졌으면 그 배치를 남긴다. 교체가 기다리는 동안 바뀐 값은 그 배치로
    // 보낸다. 이미 남겼으면 지금 배치는 렌더러에 간 적이 없다.
    UniquePtr<Layout> kept;
    if (!entry.kept && (entry.currentSent || entry.accepted)) {
        auto made = UniquePtr<Layout>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        kept = Move(made.Value());
    }

    if (auto carried = CarryCells(entry, parent, cells, static_cast<bool>(kept)); !carried) {
        DropCells(cells);
        return carried;
    }

    if (kept) {
        *kept = Move(entry.layout);
        kept->kept = true;
        // 받아들여지지 않은 사본의 값은 렌더러에 없다.
        kept->dirty = kept->dirty || !entry.currentSent;
        entry.kept = Move(kept);
    } else {
        DropCells(entry.layout.cells);
    }

    entry.layout = Layout(allocator_);
    entry.layout.cells = Move(cells);
    entry.layout.parentInfo = parent;
    entry.opened = true;
    return Result<void>::Success();
}

Result<void> RuntimeMaterialRenderCache::CarryCells(Entry& entry, const MaterialRenderInfo& parent,
                                                    Array<Cell>& cells, bool copies) noexcept {
    if (entry.layout.cells.IsEmpty()) {
        return Result<void>::Success();
    }

    // 칸이 남아 있으면 앞 부모 판(parentInfo)도 살아 있다(NoteRefreshed).
    for (Cell& cell : cells) {
        const RuntimeMaterialParameter parameter(parent.desc->parameters[cell.parameter].key);
        auto before = FindRuntimeParameter(entry.layout.parentInfo, parameter);
        if (!before) {
            continue;
        }

        for (Cell& old : entry.layout.cells) {
            if (old.parameter != before.Value()) {
                continue;
            }

            // 새 셰이더가 다른 종류의 텍스처를 읽으면 보이던 것을 쓰지 않는다. SyncCells 뒤 다시
            // 정한다.
            const bool shows = old.hasShown && cell.kind == old.kind;
            if (copies && shows) {
                if (auto held = Hold(old.shown, old.shownUser); !held) {
                    return held;
                }
            }

            const uint32 index = cell.parameter;
            const material::MaterialTextureKind kind = cell.kind;
            const TextureUserKind user = cell.user;
            // 새 셰이더가 다른 종류의 사용자를 바라면 wanted를 새로 잡는다. 보이던 것은 옛 종류로
            // 쥔 채 새것이 준비될 때까지 그린다.
            const bool keepsWanted = !copies && old.wantedHeld && user == old.user;
            cell = old;
            cell.parameter = index;
            cell.kind = kind;
            cell.user = user;
            cell.rejected = false;
            cell.hasShown = shows;
            // 옮기지 않은 사용자는 ResolveCell이 다시 잡고, 옛 칸이 놓는다.
            cell.wantedHeld = keepsWanted;
            if (!copies) {
                old.wantedHeld = old.wantedHeld && !keepsWanted;
                old.hasShown = old.hasShown && !shows;
            }
        }
    }

    return Result<void>::Success();
}

void RuntimeMaterialRenderCache::Fail(Entry& entry, ErrorCode error) noexcept {
    entry.info = MaterialRenderInfo{};
    entry.info.state = MaterialRenderState::Failed;
    entry.info.error = error;
    Log::Warning(LogRuntimeMaterial,
                 "Runtime material of {Asset} could not be prepared for rendering: {Error}; the "
                 "engine default material is drawn instead",
                 entry.parent, ErrorCodeName(error));
}

bool RuntimeMaterialRenderCache::FindParent(RuntimeMaterialId id,
                                            MaterialRenderInfo& out) const noexcept {
    if (const Entry* entry = FindEntry(id); entry != nullptr && entry->opened) {
        out = entry->layout.parentInfo;
        return true;
    }

    // 장면이 아직 쓰지 않는 머티리얼이다(만든 직후 등). 부모 에셋이 이미 준비됐으면 그 테이블을
    // 본다.
    const AttachedStore* attached = StoreOf(id);
    const RuntimeMaterialStore::Record* record =
        attached != nullptr ? attached->store->Find(id) : nullptr;
    return record != nullptr && resources_.FindMaterial(record->parent, out) && out.desc != nullptr;
}

Result<void>
RuntimeMaterialRenderCache::Check(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
                                  material::MaterialParameterType type) const noexcept {
    auto found = ParentParameter(id, parameter, type);
    return found || found.Error() == ErrorCode::NotReady ? Result<void>::Success()
                                                         : Result<void>::Failure(found.Error());
}

Result<const material::MaterialParameterInfo*>
RuntimeMaterialRenderCache::ParentParameter(RuntimeMaterialId id,
                                            const RuntimeMaterialParameter& parameter,
                                            material::MaterialParameterType type) const noexcept {
    using Found = Result<const material::MaterialParameterInfo*>;
    MaterialRenderInfo parent;
    if (!FindParent(id, parent)) {
        return Found::Failure(ErrorCode::NotReady);
    }

    auto slot = FindRuntimeParameter(parent, parameter);
    if (!slot) {
        return Found::Failure(slot.Error());
    }

    const material::MaterialParameterInfo& info = parent.desc->parameters[slot.Value()];
    return info.type == type ? Found::Success(&info) : Found::Failure(ErrorCode::TypeMismatch);
}

Result<AssetId> RuntimeMaterialRenderCache::ParentTextureAsset(
    RuntimeMaterialId id, const RuntimeMaterialParameter& parameter) const noexcept {
    auto found = ParentParameter(id, parameter, material::MaterialParameterType::Texture);
    if (!found) {
        return Result<AssetId>::Failure(found.Error());
    }

    // 텍스처 없음(NoMaterialReference)은 테이블 밖이다.
    MaterialRenderInfo parent;
    (void)FindParent(id, parent);
    const uint32 texture = found.Value()->texture;
    return Result<AssetId>::Success(
        texture < parent.textureAssets.Size() ? parent.textureAssets[texture] : AssetId{});
}

Result<AssetId> RuntimeMaterialRenderCache::ParentVirtualTexture(
    RuntimeMaterialId id, const RuntimeMaterialParameter& parameter) const noexcept {
    auto found =
        ParentParameter(id, parameter, material::MaterialParameterType::RuntimeVirtualTexture);
    if (!found) {
        return Result<AssetId>::Failure(found.Error());
    }

    MaterialRenderInfo parent;
    (void)FindParent(id, parent);
    const uint32 texture = found.Value()->texture;
    return Result<AssetId>::Success(texture < parent.desc->virtualTextures.Size()
                                        ? parent.desc->virtualTextures[texture].asset
                                        : AssetId{});
}

Result<const RuntimeMaterialValue*>
RuntimeMaterialRenderCache::AppliedValue(RuntimeMaterialId id,
                                         const RuntimeMaterialParameter& parameter,
                                         material::MaterialParameterType type) const noexcept {
    using Applied = Result<const RuntimeMaterialValue*>;
    auto wanted = ParentParameter(id, parameter, type);
    if (!wanted) {
        return Applied::Failure(wanted.Error());
    }

    const AttachedStore* attached = StoreOf(id);
    const RuntimeMaterialStore::Record* record =
        attached != nullptr ? attached->store->Find(id) : nullptr;
    MaterialRenderInfo parent;
    if (record == nullptr || !FindParent(id, parent)) {
        return Applied::Success(nullptr);
    }

    const RuntimeMaterialValue* applied = nullptr;
    for (const RuntimeMaterialValue& value : record->values) {
        if (value.type != type) {
            continue;
        }

        auto slot = FindRuntimeParameter(parent, RuntimeParameterOf(value));
        if (slot && &parent.desc->parameters[slot.Value()] == wanted.Value()) {
            applied = &value;
        }
    }

    // 이름이나 키로 짚은 텍스처가 없는 글꼴 파라미터는 글꼴 페이지로 그려진다(SyncCells).
    if (applied == nullptr && wanted.Value()->isFont && record->hasFontPage) {
        applied = &record->fontPage;
    }

    return Applied::Success(applied);
}

void RuntimeMaterialRenderCache::ReportIgnored(Entry& entry, const RuntimeMaterialValue& value,
                                               ErrorCode error) noexcept {
    const AttachedStore* attached = StoreOf(entry.id);
    if (attached != nullptr && !attached->store->NoteReported(entry.id, value.serial)) {
        return;
    }

    const Name name = value.name;
    if (attached != nullptr && attached->names != nullptr && !value.byKey) {
        if (auto lease = attached->names->Acquire(name)) {
            Log::Warning(LogRuntimeMaterial,
                         "Runtime material of {Asset} ignores its value for parameter "
                         "'{Parameter}': {Error}",
                         entry.parent, lease.Value().View(), ErrorCodeName(error));
            return;
        }
    }

    Log::Warning(LogRuntimeMaterial,
                 "Runtime material of {Asset} ignores one of its parameter values (parameter id "
                 "{High}:{Low}, {Kind}): {Error}",
                 entry.parent, value.byKey ? value.key.parameterId.high : name.domain,
                 value.byKey ? value.key.parameterId.low : name.id, value.byKey ? "key" : "name",
                 ErrorCodeName(error));
}

bool RuntimeMaterialRenderCache::ReportsTexture(const Entry& entry, const Layout& layout,
                                                const Cell& cell) const noexcept {
    if (layout.kept) {
        return false;
    }

    // 그릴 때마다 값을 다시 담는 사본은 같은 텍스처를 되풀이해 거절한다. 원본의 것으로 한 번만
    // 알린다.
    const AttachedStore* attached = StoreOf(entry.id);
    const RuntimeMaterialStore::Record* record =
        attached != nullptr ? attached->store->Find(entry.id) : nullptr;
    if (record == nullptr || record->source.IsNull()) {
        return true;
    }

    return attached->store->NoteReported(
        entry.id, TextureProblemBit | Hash<RenderTargetRef>{}(cell.wanted.Cached()));
}

void RuntimeMaterialRenderCache::SyncCells(Layout& layout,
                                           const RuntimeMaterialStore::Record& record) noexcept {
    for (Cell& cell : layout.cells) {
        const RuntimeMaterialValue* found = nullptr;
        for (const RuntimeMaterialValue& value : record.values) {
            if (value.type != material::MaterialParameterType::Texture) {
                continue;
            }

            auto parameter = FindRuntimeParameter(layout.parentInfo, RuntimeParameterOf(value));
            if (parameter && parameter.Value() == cell.parameter) {
                found = &value;
            }
        }

        // 글꼴 페이지는 이름이나 키로 짚은 텍스처가 없는 글꼴 파라미터 모두에 들어간다
        // (Docs/Design/Font 18.5절).
        if (found == nullptr && record.hasFontPage &&
            layout.parentInfo.desc->parameters[cell.parameter].isFont) {
            found = &record.fontPage;
        }

        if (found != nullptr && cell.hasWanted && cell.wanted == found->texture) {
            continue;
        }

        if (cell.wantedHeld) {
            Drop(cell.wanted, cell.user);
        }

        cell.wantedHeld = false;
        cell.rejected = false;
        cell.late = false;
        cell.hasWanted = found != nullptr;
        cell.wanted = found != nullptr ? found->texture : RuntimeMaterialTexture{};
        // 값을 지웠으면 부모 텍스처로 되돌린다. 삽입 텍스처는 주인이 값을 바꾸고 바로 놓을 수
        // 있으므로 새 텍스처를 읽는 동안에도 그리지 않는다.
        if (cell.hasShown && (found == nullptr || !cell.shown.lane.IsNull())) {
            Drop(cell.shown, cell.shownUser);
            cell.hasShown = false;
        }
    }
}

bool RuntimeMaterialRenderCache::ResolveCell(Entry& entry, Layout& layout, Cell& cell) noexcept {
    const bool shows = cell.hasShown && cell.shown == cell.wanted && cell.shownUser == cell.user;
    if (!cell.hasWanted || cell.rejected || shows) {
        return false;
    }

    if (!cell.wantedHeld) {
        if (auto held = Hold(cell.wanted, cell.user); !held) {
            // 할당 실패는 다음 Update에서 다시 한다.
            if (held.Error() == ErrorCode::OutOfMemory) {
                return true;
            }

            cell.rejected = true;
            if (ReportsTexture(entry, layout, cell)) {
                Log::Warning(LogRuntimeMaterial,
                             "Runtime material of {Asset} could not request texture {Texture}: "
                             "{Error}; it is not drawn",
                             entry.parent, cell.wanted.Cached(), ErrorCodeName(held.Error()));
            }

            return false;
        }

        cell.wantedHeld = true;
    }

    render::RenderTextureRef reference;
    render::RenderTextureExtent extent;
    graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D;
    if (const RenderTargetRef cached = cell.wanted.Cached(); !cached.IsNull()) {
        TextureRenderInfo info;
        const bool found = FindTexture(cached, cell.user, info);
        // 올라올 때까지 기다린다. 이미 그리고 있으면 앞 텍스처를 쓴다. 올리는 중에 바꿨다가 장치가
        // 만들지 못하면 렌더러가 머티리얼 전체를 그리지 않는다. render target은 올릴 내용이
        // 없으므로 앞 텍스처가 없으면 바로 쓴다.
        if (found && (info.state == TextureRenderState::Loading ||
                      (info.state == TextureRenderState::Uploading &&
                       (static_cast<bool>(entry.current) || !info.isRenderTarget)))) {
            return true;
        }

        if (!found || info.handle.IsNull() || info.state == TextureRenderState::Failed) {
            cell.rejected = true;
            if (ReportsTexture(entry, layout, cell)) {
                Log::Warning(LogRuntimeMaterial,
                             "Runtime material of {Asset} cannot use texture {Texture} ({State}, "
                             "{Error}); it is not drawn",
                             entry.parent, cell.wanted.Cached(),
                             found ? TextureRenderStateName(info.state) : "missing",
                             ErrorCodeName(info.error));
            }

            return false;
        }

        if (!ReadsAsFloat(info)) {
            cell.rejected = true;
            if (ReportsTexture(entry, layout, cell)) {
                Log::Error(LogRuntimeMaterial,
                           "Runtime material of {Asset} cannot sample texture {Texture}: it is a "
                           "render target with the integer format {Format}; the previous texture "
                           "stays",
                           entry.parent, cached, graphics::PixelFormatName(info.format));
            }

            return false;
        }

        reference = render::RenderTextureRef{info.handle.slot};
        extent = MaterialTextureExtentOf(info);
        dimension = info.dimension;
    } else {
        reference = render::RenderTextureRef{cell.wanted.lane.slot};
        extent = cell.wanted.laneExtent;
    }

    // 없음(null)은 렌더러의 기본 텍스처라 차원을 보지 않는다.
    if (!cell.wanted.IsNull() && !RuntimeTextureFits(cell.kind, dimension)) {
        cell.rejected = true;
        if (ReportsTexture(entry, layout, cell)) {
            Log::Error(LogRuntimeMaterial,
                       "Runtime material of {Asset} cannot use texture {Texture}: its dimension "
                       "{Dimension} does not match the shader texture kind {Kind}; it is not drawn",
                       entry.parent, cell.wanted.Cached(), static_cast<uint32>(dimension),
                       static_cast<uint32>(cell.kind));
        }

        return false;
    }

    if (auto held = Hold(cell.wanted, cell.user); !held) {
        // 다음 Update에서 다시 한다.
        return true;
    }

    if (cell.hasShown) {
        Drop(cell.shown, cell.shownUser);
    }

    cell.shown = cell.wanted;
    cell.shownUser = cell.user;
    cell.shownRef = reference;
    cell.shownExtent = extent;
    cell.hasShown = true;
    layout.dirty = true;
    entry.lateTextureRevision += cell.late ? 1u : 0u;
    return false;
}

Result<UniquePtr<RuntimeMaterialRenderCache::Snapshot>>
RuntimeMaterialRenderCache::MakeSnapshot(Entry& entry, const Layout& layout,
                                         const RuntimeMaterialStore::Record& record) noexcept {
    using Made = Result<UniquePtr<Snapshot>>;
    const render::RenderMaterialDesc& parent = *layout.parentInfo.desc;
    material::DynamicMaterialReferenceCounts counts;
    counts.textures = parent.referencedTextureCount;
    counts.sparseVolumeTextures = parent.referencedSparseVolumeTextureCount;
    counts.virtualTextures = static_cast<uint32>(parent.virtualTextures.Size());
    auto created =
        material::DynamicMaterialInstance::TryCreate(parent.parameters, counts, allocator_);
    if (!created) {
        return Made::Failure(created.Error());
    }

    auto made = UniquePtr<Snapshot>::TryMake(allocator_, allocator_, Move(created.Value()));
    if (!made) {
        return Made::Failure(made.Error());
    }

    Snapshot& snapshot = *made.Value();
    const usize base = parent.referencedTextureCount;
    const usize total = base + layout.cells.Size();
    if (!snapshot.textures.TryResize(total) || !snapshot.textureExtents.TryResize(total) ||
        !snapshot.textureAssets.TryResize(total) || !snapshot.textureErrors.TryResize(total) ||
        !snapshot.renderTargets.TryResize(total) ||
        !snapshot.held.TryEnsureCapacity(layout.cells.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < total; ++index) {
        snapshot.textures[index] =
            index < parent.textures.Size() ? parent.textures[index] : render::RenderTextureRef{};
        snapshot.textureExtents[index] = index < parent.textureExtents.Size()
                                             ? parent.textureExtents[index]
                                             : render::RenderTextureExtent{};
        snapshot.textureAssets[index] = index < layout.parentInfo.textureAssets.Size()
                                            ? layout.parentInfo.textureAssets[index]
                                            : AssetId{};
        snapshot.textureErrors[index] = index < layout.parentInfo.textureErrors.Size()
                                            ? layout.parentInfo.textureErrors[index]
                                            : ErrorCode::None;
    }

    const uint32 virtualTotal =
        counts.virtualTextures +
        VirtualTextureOrdinal(parent.parameters, static_cast<uint32>(parent.parameters.Size()));
    if (!snapshot.virtualTextures.TryResize(virtualTotal)) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < virtualTotal; ++index) {
        snapshot.virtualTextures[index] = index < counts.virtualTextures
                                              ? parent.virtualTextures[index]
                                              : render::RenderVirtualTextureId{};
    }

    material::DynamicMaterialInstance& values = snapshot.values;
    if (auto counted = values.SetTextureCount(static_cast<uint32>(total)); !counted) {
        return Made::Failure(counted.Error());
    }

    if (auto counted = values.SetVirtualTextureCount(virtualTotal); !counted) {
        return Made::Failure(counted.Error());
    }

    for (const RuntimeMaterialValue& value : record.values) {
        auto parameter = FindRuntimeParameter(layout.parentInfo, RuntimeParameterOf(value));
        Result<void> applied = Result<void>::Success();
        if (!parameter) {
            applied = Result<void>::Failure(parameter.Error());
        } else if (value.type == material::MaterialParameterType::Scalar) {
            applied = values.SetScalar(parameter.Value(), static_cast<float>(value.numbers[0]));
        } else if (value.type == material::MaterialParameterType::Vector) {
            applied = values.SetVector(parameter.Value(),
                                       LinearColor(static_cast<float>(value.numbers[0]),
                                                   static_cast<float>(value.numbers[1]),
                                                   static_cast<float>(value.numbers[2]),
                                                   static_cast<float>(value.numbers[3])));
        } else if (value.type == material::MaterialParameterType::DoubleVector) {
            applied = values.SetDoubleVector(parameter.Value(), value.numbers);
        } else if (value.type == material::MaterialParameterType::DynamicBool) {
            applied = values.SetBool(parameter.Value(), value.numbers[0] != 0.0);
        } else if (value.type == material::MaterialParameterType::RuntimeVirtualTexture) {
            const uint32 slot = counts.virtualTextures +
                                VirtualTextureOrdinal(parent.parameters, parameter.Value());
            const bool isNull = value.texture.asset.IsNull();
            applied = values.SetVirtualTexture(parameter.Value(),
                                               isNull ? material::NoMaterialReference : slot);
            if (applied && !isNull) {
                snapshot.virtualTextures[slot] =
                    render::RenderVirtualTextureId{value.texture.asset};
            }
        } else if (values.Parameters()[parameter.Value()].type != value.type) {
            // 텍스처 값은 아래에서 칸으로 넣는다 — 여기서는 종류만 본다.
            applied = Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (!applied && !value.optional && !layout.kept) {
            ReportIgnored(entry, value, applied.Error());
        }
    }

    Result<void> held = Result<void>::Success();
    for (usize index = 0; index < layout.cells.Size() && held; ++index) {
        const Cell& cell = layout.cells[index];
        if (!cell.hasShown) {
            continue;
        }

        const uint32 slot = static_cast<uint32>(base + index);
        held = values.SetTexture(cell.parameter,
                                 cell.shown.IsNull() ? material::NoMaterialReference : slot);
        if (held && !cell.shown.IsNull()) {
            snapshot.textures[slot] = cell.shownRef;
            snapshot.textureExtents[slot] = cell.shownExtent;
            snapshot.textureAssets[slot] = cell.shown.asset;
            snapshot.renderTargets[slot] = cell.shown.renderTarget;
            held = Hold(cell.shown, cell.shownUser);
            if (held) {
                (void)snapshot.held.TryPushBack({cell.shown, cell.shownUser});
            }
        }
    }

    if (!held) {
        DropSnapshot(made.Value());
        return Made::Failure(held.Error());
    }

    snapshot.desc = parent;
    snapshot.desc.parameters = values.Parameters();
    snapshot.desc.textures = snapshot.textures.View();
    snapshot.desc.textureExtents = snapshot.textureExtents.View();
    snapshot.desc.referencedTextureCount = static_cast<uint32>(total);
    snapshot.desc.virtualTextures = snapshot.virtualTextures.View();
    snapshot.desc.textureContentRevision = entry.textureContentRevision;
    snapshot.desc.lateTextureRevision = entry.lateTextureRevision;
    if (auto scales = BuildMaterialTextureScales(snapshot.desc, snapshot.textureScales); !scales) {
        DropSnapshot(made.Value());
        return Made::Failure(scales.Error());
    }

    return made;
}

Result<void>
RuntimeMaterialRenderCache::BuildCurrent(Entry& entry,
                                         const RuntimeMaterialStore::Record& record) noexcept {
    auto made = MakeSnapshot(entry, entry.layout, record);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const Array<AssetId>& textures = made.Value()->textureAssets;
    bool changed = !entry.current || entry.current->textureAssets.Size() != textures.Size();
    for (usize index = 0; !changed && index < textures.Size(); ++index) {
        changed = !(entry.current->textureAssets[index] == textures[index]);
    }

    if (changed) {
        entry.unmeasuredDirty = true;
    }

    // 텍스처가 그대로여도 배율이 바뀌면 필요한 크기가 달라진다.
    const Array<MaterialTextureScale>& scales = made.Value()->textureScales;
    changed = changed || entry.current->textureScales.Size() != scales.Size();
    for (usize index = 0; !changed && index < scales.Size(); ++index) {
        changed = !(entry.current->textureScales[index] == scales[index]);
    }

    // 부모가 표면을 미는 거리가 바뀌면 보임을 판단하는 여유가 달라진다. 가상 텍스처에 그리는 출력이
    // 생기거나 없어지면 페이지에 필요한 텍스처가 달라진다. Polyte 대체가 바뀌면 그 텍스처도 쓴다.
    const MaterialRenderInfo& parent = entry.layout.parentInfo;
    changed = changed || entry.info.worldOffsetReach != parent.worldOffsetReach ||
              entry.info.displacementReach != parent.displacementReach ||
              entry.info.drawsVirtualTextures != parent.drawsVirtualTextures ||
              entry.info.polyteOverride != parent.polyteOverride;
    if (changed) {
        NoteTextureChange(entry);
    }

    // 받아들여진 사본은 새 것이 받아들여질 때까지 렌더러가 빌린다. 보낸 적 없는 사본은 바로 놓는다.
    if (entry.currentSent) {
        entry.accepted = Move(entry.current);
    } else {
        DropSnapshot(entry.current);
    }

    entry.current = Move(made.Value());
    entry.valuesRevision = ++valuesRevision_;
    entry.currentSent = false;
    entry.rebuildPending = false;
    // 렌더러가 받은 앞 사본이 없으면 옛 판을 빌린 것도 없다.
    entry.refreshPending = entry.refreshPending && entry.accepted;
    entry.info = entry.layout.parentInfo;
    entry.info.state = MaterialRenderState::Ready;
    entry.info.desc = &entry.current->desc;
    entry.info.textureAssets = entry.current->textureAssets.View();
    entry.info.textureErrors = entry.current->textureErrors.View();
    entry.info.textureScales = entry.current->textureScales.View();
    entry.info.renderTargets = entry.current->renderTargets.View();
    return Result<void>::Success();
}

bool RuntimeMaterialRenderCache::Find(RuntimeMaterialId id,
                                      MaterialRenderInfo& out) const noexcept {
    const Entry* entry = FindEntry(id);
    if (entry == nullptr) {
        return false;
    }

    out = entry->info;
    return true;
}

uint64 RuntimeMaterialRenderCache::ValuesRevision(RuntimeMaterialId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->valuesRevision : 0;
}

AssetId RuntimeMaterialRenderCache::ParentOf(RuntimeMaterialId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->parent : AssetId{};
}

bool RuntimeMaterialRenderCache::NoteReported(RuntimeMaterialId id, uint64 problem) const noexcept {
    const AttachedStore* attached = StoreOf(id);
    return attached == nullptr || attached->store->NoteReported(id, problem);
}

bool RuntimeMaterialRenderCache::HasUnsentValues(RuntimeMaterialId id) const noexcept {
    const Entry* entry = FindEntry(id);
    return entry != nullptr && entry->current && !entry->currentSent && !entry->rebuildPending;
}

void RuntimeMaterialRenderCache::MarkSent(RuntimeMaterialId id) noexcept {
    Entry* entry = FindEntry(id);
    if (entry == nullptr || !entry->current || entry->currentSent) {
        return;
    }

    entry->currentSent = true;
    entry->refreshPending = entry->rebuildPending;
    RetireAccepted(*entry);
    DropKept(*entry);
}

void RuntimeMaterialRenderCache::MarkRemoved(RuntimeMaterialId id) noexcept {
    Entry* entry = FindEntry(id);
    if (entry == nullptr) {
        return;
    }

    if (entry->accepted) {
        entry->unmeasuredDirty = true;
        DropSnapshot(entry->accepted);
    }

    DropKept(*entry);
    entry->currentSent = false;
    entry->refreshPending = false;
    if (entry->rebuildPending) {
        DropCurrent(*entry); // 이제 놓일 옛 판을 빌린다
    }
}

void RuntimeMaterialRenderCache::RetireAccepted(Entry& entry) noexcept {
    if (entry.accepted) {
        entry.unmeasuredDirty = true;
        entry.accepted->next = Move(entry.retired);
        entry.retired = Move(entry.accepted);
        ++unmarkedRetired_;
        ++retiredCount_;
    }
}

const render::RenderMaterialDesc*
RuntimeMaterialRenderCache::PrepareHeldValues(RuntimeMaterialId id) noexcept {
    Entry* entry = FindEntry(id);
    // 새 판의 사본을 아직 만들지 못했으면(할당 실패) current가 렌더러의 사본이다. 다음 Update를
    // 기다린다.
    if (entry == nullptr || entry->rebuildPending) {
        return nullptr;
    }

    if (!entry->kept) {
        return HeldValues(id);
    }

    Layout& layout = *entry->kept;
    const AttachedStore* attached = StoreOf(id);
    const RuntimeMaterialStore::Record* record =
        attached != nullptr ? attached->store->Find(id) : nullptr;
    SyncLayout(*entry, layout, record);
    if (layout.dirty && record != nullptr) {
        auto made = MakeSnapshot(*entry, layout, *record);
        if (!made) {
            // 다음 프레임에 다시 만든다.
            ReportRetry(*entry, made.Error());
            return nullptr;
        }

        DropSnapshot(entry->held);
        entry->held = Move(made.Value());
        entry->unmeasuredDirty = true;
        layout.dirty = false;
    }

    return HeldValues(id);
}

const render::RenderMaterialDesc*
RuntimeMaterialRenderCache::HeldValues(RuntimeMaterialId id) const noexcept {
    const Entry* entry = FindEntry(id);
    if (entry == nullptr || entry->rebuildPending) {
        return nullptr;
    }

    if (!entry->kept) {
        return HasUnsentValues(id) ? &entry->current->desc : nullptr;
    }

    return entry->held ? &entry->held->desc : nullptr;
}

void RuntimeMaterialRenderCache::MarkHeldValuesSent(RuntimeMaterialId id) noexcept {
    Entry* entry = FindEntry(id);
    if (entry == nullptr || !entry->kept) {
        MarkSent(id);
        return;
    }

    if (entry->held) {
        RetireAccepted(*entry);
        entry->accepted = Move(entry->held);
    }
}

void RuntimeMaterialRenderCache::MarkRetired(render::LaneMarker marker) noexcept {
    if (unmarkedRetired_ == 0) {
        return;
    }

    entries_.ForEach([marker](const RuntimeMaterialId&, UniquePtr<Entry>& entry) noexcept {
        for (Snapshot* snapshot = entry->retired.Get(); snapshot != nullptr;
             snapshot = snapshot->next.Get()) {
            if (!snapshot->markerSet) {
                snapshot->marker = marker;
                snapshot->markerSet = true;
            }
        }
    });
    unmarkedRetired_ = 0;
}

void RuntimeMaterialRenderCache::DropUnmarkedRetired() noexcept {
    if (unmarkedRetired_ == 0) {
        return;
    }

    // 놓을 목록은 새것이 앞이다 — 마커 없는 것은 모두 앞쪽에 있다.
    entries_.ForEach([this](const RuntimeMaterialId&, UniquePtr<Entry>& entry) noexcept {
        while (entry->retired && !entry->retired->markerSet) {
            UniquePtr<Snapshot> next = Move(entry->retired->next);
            DropSnapshot(entry->retired);
            entry->retired = Move(next);
            --retiredCount_;
        }
    });
    unmarkedRetired_ = 0;
}

void RuntimeMaterialRenderCache::ReleaseReached(const render::RenderLane& lane) noexcept {
    if (retiredCount_ == 0) {
        return;
    }

    entries_.ForEach([this, &lane](const RuntimeMaterialId&, UniquePtr<Entry>& entry) noexcept {
        UniquePtr<Snapshot>* link = &entry->retired;
        while (*link) {
            Snapshot& snapshot = **link;
            if (!snapshot.markerSet || !lane.IsReached(snapshot.marker)) {
                link = &snapshot.next;
                continue;
            }

            UniquePtr<Snapshot> next = Move(snapshot.next);
            DropSnapshot(*link);
            *link = Move(next);
            --retiredCount_;
        }
    });
}

} // namespace rocks
