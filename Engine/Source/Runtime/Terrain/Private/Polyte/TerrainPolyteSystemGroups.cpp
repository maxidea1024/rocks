// 지형 Polyte 묶음의 상태와 메시(Docs/Design/Terrain 16.7절).
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/DerivedAsset.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Polyte/TerrainPolyteActor.generated.h>
#include <Terrain/Polyte/TerrainPolyteActor.h>
#include <Terrain/Polyte/TerrainPolyteComponent.generated.h>
#include <Terrain/Polyte/TerrainPolyteComponent.h>
#include <Terrain/Polyte/TerrainPolyteContent.h>
#include <Terrain/Polyte/TerrainPolyteGroups.h>
#include <Terrain/Polyte/TerrainPolyteRecipe.h>
#include <Terrain/Polyte/TerrainPolyteSource.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/SceneComponent.generated.h>

#include "../TerrainLog.h"
#include "../World/TerrainObjectGone.h"
#include "TerrainPolyteSystemState.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <World/World.h>

namespace rocks {

namespace {

bool SamePolyteMembers(Span<const ObjectHandle> left, Span<const ObjectHandle> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 입력이 그대로여도 다음 Tick에 나아질 수 있는 실패인지다. 나머지(어긋난 값, 상한)는 다시 해도
// 같으므로 입력이 바뀔 때까지 heightmap으로 둔다.
bool IsPassingPolyteFailure(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::NotReady ||
           error == ErrorCode::Busy || error == ErrorCode::StaleHandle ||
           error == ErrorCode::Destroyed;
}

// 이 시스템 모르게 파괴된(또는 파괴를 기다리는) 객체인지다. 파괴는 프레임 끝에 끝나므로 기다리는
// 동안 끊지 않으면 다음에 훑을 때까지 죽은 메시를 가리킨다.
bool IsPolyteObjectGone(World& world, ObjectHandle object) noexcept {
    return world.IsPendingDestroy(object) || terrain::IsObjectGone(world, object);
}

bool SamePolytePlace(const Transform& left, const Transform& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

// 저장된 묶음의 메시 id다. 오류: 레벨이나 설정이 어긋난 묶음 InvalidArgument, 할당 실패.
Result<AssetId> PolyteMeshAsset(const Guid& terrain,
                                const TerrainPolyteSavedGroup& saved) noexcept {
    const TerrainPolyteRecipe recipe{terrain, saved.firstCell, saved.settings, saved.contentHash};
    String value(TerrainAllocator());
    if (auto encoded = recipe.Encode(TerrainAllocator(), value); !encoded) {
        return Result<AssetId>::Failure(encoded.Error());
    }

    return DerivedAssetId(
        DerivedAssetRecipeView{TerrainPolyteGeneratorName, saved.level, value.View()});
}

// 에디터는 색인이, 게임은 매니페스트가 답한다.
bool HasPolyteMeshAsset(World& world, AssetId asset) noexcept {
    const auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    const AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    return manager != nullptr && manager->AssetType(asset).IsOk();
}

#if ROCKS_WITH_EDITOR_DATA
// 묶음의 지금 데이터의 해시다. 편집 소스가 없거나 어긋났으면 비어 있다. 오류: 할당 실패.
Result<Optional<ContentHash>> HashPolyteGroup(World& world,
                                              const TerrainPolyteEntry& entry) noexcept {
    using Hashed = Result<Optional<ContentHash>>;
    Array<TerrainPolyteSource> sources(TerrainAllocator());
    for (const ObjectHandle member : entry.members) {
        TerrainPolyteSource source;
        // 편집 소스는 component가 바꿀 때까지 살아 있다. 여기서는 읽기만 한다.
        (void)world.With<TerrainComponent>(member, [&](TerrainComponent& value) noexcept {
            const int32 quads = value.componentSizeQuads;
            source.cell = IntVec2(value.sectionBase.x / quads, value.sectionBase.y / quads);
            source.data = value.EditData();
        });
        if (source.data == nullptr) {
            return Hashed::Success(Optional<ContentHash>());
        }

        if (auto added = sources.TryPushBack(source); !added) {
            return Hashed::Failure(added.Error());
        }
    }

    auto hash = TerrainPolyteContentHash(*entry.settings, sources.View());
    if (!hash) {
        return hash.Error() == ErrorCode::OutOfMemory ? Hashed::Failure(hash.Error())
                                                      : Hashed::Success(Optional<ContentHash>());
    }

    return Hashed::Success(Optional<ContentHash>(hash.Value()));
}
#endif

} // namespace

void TerrainPolyteSystem::State::RefreshHolder(World& world,
                                               const TerrainPolyteProxyInput& input) noexcept {
    TerrainPolyteHolder* holder = holders.Find(input.proxy);
    if (holder == nullptr) {
        TerrainPolyteHolder fresh;
        fresh.placed = input.frame;
        fresh.isMovable = input.isMovable;
        fresh.visited = visit;
        // 넣지 못하면 메시를 만들 때 실패하고 다음 Tick에 다시 한다.
        (void)holders.Insert(input.proxy, fresh);
        return;
    }

    holder->visited = visit;
    const bool isGone = !holder->actor.IsNull() && IsPolyteObjectGone(world, holder->actor);
    bool keeps = !isGone && holder->isMovable == input.isMovable;
    if (keeps && !holder->actor.IsNull() && !SamePolytePlace(holder->placed, input.frame)) {
        auto root =
            world.With<TerrainPolyteActor>(holder->actor, [](TerrainPolyteActor& actor) noexcept {
                return actor.SceneRootHandle();
            });
        auto moved = world.With<SceneComponent>(root ? root.Value() : ObjectHandle{},
                                                [&](SceneComponent& value) noexcept {
                                                    return value.SetRelativeTransform(input.frame);
                                                });
        keeps = static_cast<bool>(moved);
    }

    if (!keeps) {
        DropHolderActor(world, input.proxy, *holder);
    }

    holder->placed = input.frame;
    holder->isMovable = input.isMovable;
}

void TerrainPolyteSystem::State::DropHolderActor(World& world, ObjectHandle proxy,
                                                 TerrainPolyteHolder& holder) noexcept {
    for (const UniquePtr<TerrainPolyteEntry>& entry : entries) {
        if (entry->proxy == proxy) {
            DropMesh(world, *entry);
            // 다시 정하게 한다.
            entry->connectionSerial = 0;
        }
    }

    if (!holder.actor.IsNull()) {
        (void)world.DestroyActor(holder.actor);
        holder.actor = ObjectHandle{};
    }
}

Result<ObjectHandle> TerrainPolyteSystem::State::EnsureHolderRoot(World& world,
                                                                  ObjectHandle proxy) noexcept {
    TerrainPolyteHolder* holder = holders.Find(proxy);
    if (holder == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotReady);
    }

    const auto rootOf = [&world](ObjectHandle actor) noexcept {
        return world.With<TerrainPolyteActor>(
            actor, [](TerrainPolyteActor& value) noexcept { return value.SceneRootHandle(); });
    };
    if (!holder->actor.IsNull()) {
        return rootOf(holder->actor);
    }

    auto level = world.GetActorLevel(proxy);
    if (!level) {
        return level;
    }

    SpawnParams params = SpawnParams::At(holder->placed, level.Value());
    params.replacesRootTransform = true;
    params.transient = true;
    auto spawned = world.SpawnActorDeferred<TerrainPolyteActor>(params);
    if (!spawned) {
        return spawned;
    }

    if (holder->isMovable) {
        auto root = rootOf(spawned.Value());
        (void)world.With<SceneComponent>(
            root ? root.Value() : ObjectHandle{},
            [](SceneComponent& value) noexcept { value.SetMobility(ComponentMobility::Movable); });
    }

    if (auto finished = world.FinishSpawning(spawned.Value()); !finished) {
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    holder->actor = spawned.Value();
    return rootOf(holder->actor);
}

Result<void> TerrainPolyteSystem::State::RefreshEntry(World& world, const TerrainInfo& info,
                                                      const TerrainPolyteProxyInput& input,
                                                      Span<const ObjectHandle> members,
                                                      IntVec2 firstCell,
                                                      TerrainPolyteEntry& entry) noexcept {
    uint64 renderRevision = 0;
    for (const ObjectHandle member : members) {
        const uint64 revision = info.RenderRevision(member);
        renderRevision = revision > renderRevision ? revision : renderRevision;
    }

    Optional<TerrainPolyteSavedGroup> saved;
    const int32 side = TerrainPolyteGroups::Side(info.ComponentSizeQuads());
    for (const TerrainPolyteSavedGroup& group : input.saved) {
        if (TerrainPolyteGroups::GroupCell(group.firstCell, side) == entry.cell) {
            saved = group;
            break;
        }
    }

    const bool isMeshGone = ForgetGoneMesh(world, entry);
    const bool isSameMembers = SamePolyteMembers(entry.members.View(), members);
    bool isSame = !isMeshGone && isSameMembers && entry.renderRevision == renderRevision &&
                  entry.materialRevision == input.materialRevision &&
                  entry.connectionSerial == connectionSerial && entry.saved == saved &&
                  entry.settings == input.settings &&
                  entry.hasInvalidSettings == input.hasInvalidSettings &&
                  entry.state != TerrainPolyteGroupState::Missing;
#if ROCKS_WITH_EDITOR_DATA
    uint64 mergedRevision = 0;
    for (const ObjectHandle member : members) {
        const uint64 revision = info.MergedRevision(member);
        mergedRevision = revision > mergedRevision ? revision : mergedRevision;
    }

    const bool isSameData = isSameMembers && entry.mergedRevision == mergedRevision;
    isSame = isSame && isSameData;
#endif

    if (isSame) {
        return Result<void>::Success();
    }

    // 끝까지 고치지 못하면 다음에도 바뀐 것으로 보이게 한다.
    entry.connectionSerial = 0;
    if (!isSameMembers) {
        Unlink(world, entry);
        entry.members.Clear();
        if (auto copied = entry.members.TryAppend(members); !copied) {
            entry.members.Clear();
            return copied;
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    if (!isSameData) {
        entry.mergedRevision = mergedRevision;
        entry.isHashed = false;
        entry.isSettled = false;
        entry.hash.Reset();
    }
#endif

    entry.actorLocation = input.actorLocation;
    entry.firstCell = firstCell;
    entry.renderRevision = renderRevision;
    entry.materialRevision = input.materialRevision;
    entry.saved = saved;
    entry.settings = input.settings;
    entry.hasInvalidSettings = input.hasInvalidSettings;
    if (auto resolved = ResolveEntry(world, entry); !resolved) {
        return resolved;
    }

    entry.connectionSerial = connectionSerial;
    return Result<void>::Success();
}

Result<void> TerrainPolyteSystem::State::ResolveEntry(World& world,
                                                      TerrainPolyteEntry& entry) noexcept {
    const TerrainPolyteGroupState before = entry.state;
    (void)ForgetGoneMesh(world, entry);
    auto resolved = TryResolveEntry(world, entry);
    if (!resolved && !IsPassingPolyteFailure(resolved.Error())) {
        if (before != TerrainPolyteGroupState::Missing) {
            Log::Warning(terrain::LogTerrain,
                         "The Polyte mesh of the terrain components from ({X}, {Y}) could not be "
                         "drawn, so they stay a heightmap: {Error}",
                         entry.firstCell.x, entry.firstCell.y, ErrorCodeName(resolved.Error()));
        }

        entry.state = TerrainPolyteGroupState::Missing;
        resolved = Result<void>::Success();
    }

    hasMissing = hasMissing || entry.state == TerrainPolyteGroupState::Missing;
    return resolved;
}

Result<void> TerrainPolyteSystem::State::TryResolveEntry(World& world,
                                                         TerrainPolyteEntry& entry) noexcept {
    TerrainPolyteDrawSettings drawing;
    AssetId asset;
    auto judged = Judge(world, entry, drawing, asset);
    if (!judged) {
        Unlink(world, entry);
        return Result<void>::Failure(judged.Error());
    }

    if (!judged.Value().HasValue()) {
        return ShowMesh(world, entry, drawing, asset);
    }

    entry.state = *judged.Value();
    if (entry.state == TerrainPolyteGroupState::Checking) {
        // 붓질이 모양을 바꾸지 않았으면(칠하기, undo) 곧 같은 메시를 다시 쓴다. 그때까지 끊어만
        // 둔다.
        Unlink(world, entry);
    } else {
        DropMesh(world, entry);
    }

    return Result<void>::Success();
}

Result<Optional<TerrainPolyteGroupState>>
TerrainPolyteSystem::State::Judge(World& world, TerrainPolyteEntry& entry,
                                  TerrainPolyteDrawSettings& drawing, AssetId& asset) noexcept {
    using Judged = Result<Optional<TerrainPolyteGroupState>>;
    const auto is = [](TerrainPolyteGroupState state) noexcept {
        return Judged::Success(Optional<TerrainPolyteGroupState>(state));
    };
#if ROCKS_WITH_EDITOR_DATA
    entry.needsHash = false;
#endif

    bool isMixed = false;
    bool hasRenderData = true;
    for (usize index = 0; index < entry.members.Size(); ++index) {
        TerrainPolyteDrawSettings member;
        auto read = world.With<TerrainComponent>(
            entry.members[index], [&](TerrainComponent& value) noexcept {
                member = TerrainPolyteDrawSettings::Of(value);
                hasRenderData = hasRenderData && value.HeightmapSlot().heightmap;
            });
        if (!read) {
            return Judged::Failure(read.Error());
        }

        if (index == 0) {
            drawing = member;
        }

        isMixed = isMixed || !(member == drawing);
    }

    if (isMixed) {
        return is(TerrainPolyteGroupState::Mixed);
    }

    if (drawing.maxDrawDistance > 0.0f) {
        return is(TerrainPolyteGroupState::DrawDistance);
    }

    if (!drawing.isVisible) {
        return is(TerrainPolyteGroupState::Hidden);
    }

    // 해시를 보지 않아도 낡은 것은 먼저 가른다.
    const bool isStale = !entry.saved.HasValue() || entry.saved->level.IsNull() ||
                         entry.saved->firstCell != entry.firstCell || entry.hasInvalidSettings ||
                         (entry.settings.HasValue() && !(*entry.settings == entry.saved->settings));
    if (isStale) {
        return is(TerrainPolyteGroupState::Stale);
    }

    if (!hasRenderData) {
        return is(TerrainPolyteGroupState::Checking);
    }

#if ROCKS_WITH_EDITOR_DATA
    if (!entry.isHashed || !(entry.hashedSettings == *entry.settings)) {
        entry.isHashed = false;
        entry.needsHash = true;
        hasPendingHashes = true;
        return is(TerrainPolyteGroupState::Checking);
    }

    if (!entry.hash.HasValue() || !(*entry.hash == entry.saved->contentHash)) {
        return is(TerrainPolyteGroupState::Stale);
    }
#endif

    if (entry.saved->isEmpty) {
        return is(TerrainPolyteGroupState::Empty);
    }

    auto id = PolyteMeshAsset(entry.terrain, *entry.saved);
    if (!id) {
        return id.Error() == ErrorCode::OutOfMemory ? Judged::Failure(id.Error())
                                                    : is(TerrainPolyteGroupState::Stale);
    }

    asset = id.Value();
    const bool isShown = !entry.mesh.IsNull() && entry.meshAsset == asset;
    if (!isShown && !HasPolyteMeshAsset(world, asset)) {
        ReportMissingMesh(world, entry.terrain);
        return is(TerrainPolyteGroupState::Missing);
    }

    return Judged::Success(Optional<TerrainPolyteGroupState>());
}

Result<void> TerrainPolyteSystem::State::ShowMesh(World& world, TerrainPolyteEntry& entry,
                                                  const TerrainPolyteDrawSettings& drawing,
                                                  AssetId asset) noexcept {
    if (!entry.mesh.IsNull() && entry.meshAsset != asset) {
        DropMesh(world, entry);
    }

    Result<void> shown = Result<void>::Success();
    if (entry.mesh.IsNull()) {
        shown = AddMesh(world, entry, asset);
    }

    bool isComplete = false;
    if (shown) {
        shown = world.With<TerrainPolyteComponent>(
            entry.mesh, [&](TerrainPolyteComponent& mesh) noexcept -> Result<void> {
                if (auto applied = drawing.ApplyTo(mesh); !applied) {
                    return applied;
                }

                mesh.SetTerrainActorLocation(entry.actorLocation);
                auto updated = mesh.UpdateSections(entry.members.View());
                isComplete = updated && updated.Value();
                return updated ? Result<void>::Success() : Result<void>::Failure(updated.Error());
            });
    }

    if (shown && isComplete) {
        shown = SyncCustomPrimitiveData(world, entry);
    }

    if (!shown || !isComplete) {
        // 머티리얼이 어긋난 메시를 보이지 않는다.
        Unlink(world, entry);
        entry.state = shown ? TerrainPolyteGroupState::Missing : TerrainPolyteGroupState::Checking;
        return shown;
    }

    entry.state = TerrainPolyteGroupState::Loading;
    return Link(world, entry);
}

Result<void> TerrainPolyteSystem::State::AddMesh(World& world, TerrainPolyteEntry& entry,
                                                 AssetId asset) noexcept {
    auto root = EnsureHolderRoot(world, entry.proxy);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    const TerrainPolyteHolder& holder = *holders.Find(entry.proxy);
    int32 quads = 0;
    auto first =
        world.With<TerrainComponent>(entry.members[0], [&](TerrainComponent& value) noexcept {
            quads = value.componentSizeQuads;
        });
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    auto added = world.AddComponentDeferred<TerrainPolyteComponent>(holder.actor);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    const ObjectHandle component = added.Value();
    const IntVec2 origin = TerrainPolyteGroups::OriginQuads(entry.firstCell, quads);
    Result<void> ready = world.With<TerrainPolyteComponent>(
        component, [&](TerrainPolyteComponent& mesh) noexcept -> Result<void> {
            mesh.SetMobility(holder.isMovable ? ComponentMobility::Movable
                                              : ComponentMobility::Static);
            SoftObjectRef<StaticMesh> reference(TerrainAllocator());
            reference.asset = asset;
            if (auto set = mesh.SetStaticMesh(reference); !set) {
                return set;
            }

            if (auto set = mesh.SetRelativeLocation(Vec3d(origin.x, origin.y, 0.0)); !set) {
                return set;
            }

            return mesh.AttachTo(root.Value());
        });
    if (ready) {
        ready = world.FinishAddingComponent(component);
    }

    if (!ready) {
        (void)world.DestroyComponent(component);
        return ready;
    }

    entry.mesh = component;
    entry.meshAsset = asset;
    return Result<void>::Success();
}

Result<void> TerrainPolyteSystem::State::Link(World& world, TerrainPolyteEntry& entry) noexcept {
    for (const ObjectHandle member : entry.members) {
        Result<void> linked =
            world.With<TerrainComponent>(member, [&](TerrainComponent& value) noexcept {
                return value.SetPolyteMesh(entry.mesh);
            });
        if (!linked) {
            entry.isLinked = true;
            Unlink(world, entry);
            return linked;
        }
    }

    entry.isLinked = true;
    return Result<void>::Success();
}

void TerrainPolyteSystem::State::Unlink(World& world, TerrainPolyteEntry& entry) noexcept {
    if (!entry.isLinked) {
        return;
    }

    entry.isLinked = false;
    for (const ObjectHandle member : entry.members) {
        // 그새 다른 묶음으로 옮겨 간 component는 그 묶음의 메시를 가리킨다.
        (void)world.With<TerrainComponent>(member, [&](TerrainComponent& value) noexcept {
            if (value.PolyteMesh() == entry.mesh) {
                (void)value.SetPolyteMesh(ObjectHandle{});
            }
        });
    }
}

void TerrainPolyteSystem::State::DropMesh(World& world, TerrainPolyteEntry& entry) noexcept {
    Unlink(world, entry);
    if (!entry.mesh.IsNull()) {
        // Level과 함께 이미 사라졌으면 할 일이 없다.
        (void)world.DestroyComponent(entry.mesh);
        entry.mesh = ObjectHandle{};
        entry.meshAsset = AssetId{};
    }
}

bool TerrainPolyteSystem::State::ForgetGoneMesh(World& world, TerrainPolyteEntry& entry) noexcept {
    if (entry.mesh.IsNull() || !IsPolyteObjectGone(world, entry.mesh)) {
        return false;
    }

    DropMesh(world, entry);
    return true;
}

void TerrainPolyteSystem::State::ReportMissingMesh(const World& world,
                                                   const Guid& terrain) noexcept {
    // 에디터와 Tryout에서는 저장하면 생기고, 상세 패널이 보인다.
    if (world.Kind() != WorldKind::Game) {
        return;
    }

    for (const Guid& reported : reportedTerrains) {
        if (reported == terrain) {
            return;
        }
    }

    Log::Info(terrain::LogTerrain,
              "Terrain {Terrain} is drawn as a heightmap where its Polyte meshes were not cooked",
              terrain);
    // 적지 못하면 다음에 한 번 더 알린다.
    (void)reportedTerrains.TryPushBack(terrain);
}

#if ROCKS_WITH_EDITOR_DATA
void TerrainPolyteSystem::State::CheckHashes(World& world,
                                             const TerrainWorldSubsystem& terrains) noexcept {
    if (!hasPendingHashes && !hasWaitingHashes) {
        return;
    }

    hasPendingHashes = false;
    hasWaitingHashes = false;
    uint32 hashes = 0;
    for (const UniquePtr<TerrainPolyteEntry>& item : entries) {
        TerrainPolyteEntry& entry = *item;
        if (!entry.needsHash) {
            continue;
        }

        if (terrains.HasMergeRequests(entry.terrain,
                                      TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap)) {
            hasWaitingHashes = true;
            continue;
        }

        // 이번 Tick에 바뀐 묶음은 다음 Tick에 본다. 붓질하는 동안에는 구하지 않는다.
        if (!entry.isSettled || hashes == MaxHashesPerTick) {
            entry.isSettled = true;
            hasPendingHashes = true;
            continue;
        }

        ++hashes;
        auto hash = HashPolyteGroup(world, entry);
        if (!hash) {
            hasPendingHashes = true;
            ReportFailure(hash.Error());
            continue;
        }

        entry.hash = Move(hash.Value());
        entry.hashedSettings = *entry.settings;
        entry.isHashed = true;
        if (auto resolved = ResolveEntry(world, entry); !resolved) {
            entry.connectionSerial = 0;
            needsVisit = true;
            ReportFailure(resolved.Error());
        }
    }
}
#endif

} // namespace rocks
