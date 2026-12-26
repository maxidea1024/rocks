// 낡은 grass map 찾기(Docs/Design/Terrain 6.8.2절 "에디터에서 만들기").
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"

#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainGrassMapKey.h>
#include <Terrain/Render/TerrainCombinationSource.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/Grass/TerrainGrassBuilder.h>
#include <TerrainEditor/Grass/TerrainGrassMaterialSource.h>
#include <TerrainMaterial/TerrainGrassMaterial.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/LevelTransform.h>
#include <World/World.h>

namespace rocks {

namespace {

// 그림의 입력을 바꾸는 병합이다. 충돌은 그림의 결과로 만들므로 기다리지 않는다.
constexpr TerrainMergeKind GrassInputMerges =
    TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;

// proxy root의 World 안 자리와 레벨 안 자리를 읽는다.
Result<void> ReadGrassRoot(World& world, ObjectHandle proxy, Transform& toWorld,
                           Transform& toLevel) noexcept {
    ObjectHandle root{};
    ObjectHandle level{};
    auto read = world.With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept {
        root = value.RootComponent();
        level = value.GetLevel();
    });
    if (!read) {
        return read;
    }

    // 지형의 root는 다른 Actor에 붙지 않으므로 상대 자리가 World의 자리다.
    read = world.With<SceneComponent>(
        root, [&](SceneComponent& value) noexcept { toWorld = value.RelativeTransform(); });
    if (!read) {
        return read;
    }

    auto levelTransform = world.GetLevelTransform(level);
    if (!levelTransform) {
        return Result<void>::Failure(levelTransform.Error());
    }

    toLevel = RemoveLevelTransformFrom(levelTransform.Value(), toWorld, LevelTransformParts::All());
    return Result<void>::Success();
}

// 이름마다의 grass가 저장돼 있거나 저장한 적이 있는지다.
bool HasStoredGrass(const TerrainComponent& component) noexcept {
    const TerrainStoredGrassMap& stored = component.EditData()->grass;
    return stored.map || !(stored.key == ContentHash{}) || !component.grassTypes.IsEmpty();
}

} // namespace

bool TerrainGrassBuilder::ScanIfChanged() noexcept {
    auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return true;
    }

    const uint64 materials = materials_.Refresh();
    const uint64 inputs = subsystem->GrassInputSerial();
    if (isScanned_ && inputs == scannedInputs_ && materials == scannedMaterials_) {
        if (isRebuildPending_) {
            ForceEntries();
        }

        return true;
    }

    if (auto scanned = Scan(*subsystem); !scanned) {
        Log::Error(LogTerrainEditor, "Terrain grass maps could not be checked: {Error}",
                   ErrorCodeName(scanned.Error()));
        isScanned_ = false;
        return false;
    }

    // 머티리얼을 처음 여는 동안 번호가 더 커졌으면 다음에 다시 훑는다.
    scannedInputs_ = inputs;
    scannedMaterials_ = materials;
    isScanned_ = true;
    if (isRebuildPending_) {
        ForceEntries();
    }

    return true;
}

Result<void> TerrainGrassBuilder::Scan(TerrainWorldSubsystem& subsystem) noexcept {
    HashMap<ObjectHandle, usize> known(TerrainAllocator());
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (auto added = known.Insert(entries_[index].component, index); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    // 자리를 먼저 잡아, 옮기기 시작한 뒤에는 실패하지 않게 한다.
    usize count = 0;
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        count += subsystem.InfoAt(index).ComponentCount();
    }

    Array<Entry> next(TerrainAllocator());
    Array<TerrainState> terrains(TerrainAllocator());
    Array<ObjectHandle> listed(TerrainAllocator());
    if (auto reserved = next.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const TerrainInfo& info = subsystem.InfoAt(index);
        if (auto added = terrains.TryPushBack(TerrainState{info.TerrainGuid(), false}); !added) {
            return added;
        }

        if (auto read = info.ComponentsInRowMajorOrder(listed); !read) {
            return read;
        }

        for (const ObjectHandle component : listed) {
            Entry entry;
            entry.component = component;
            entry.terrain = index;
            if (auto added = next.TryPushBack(Move(entry)); !added) {
                return added;
            }
        }
    }

    for (Entry& entry : next) {
        if (const usize* index = known.Find(entry.component)) {
            const usize terrain = entry.terrain;
            entry = Move(entries_[*index]);
            entry.terrain = terrain;
            entries_[*index].component = ObjectHandle{};
        }
    }

    // 남은 것은 World를 떠난 component다.
    for (Entry& entry : entries_) {
        if (!entry.component.IsNull()) {
            CancelRequest(entry);
        }
    }

    entries_ = Move(next);
    terrains_ = Move(terrains);
    usize first = 0;
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        usize end = first;
        while (end < entries_.Size() && entries_[end].terrain == index) {
            ++end;
        }

        if (auto scanned = ScanTerrain(subsystem.InfoAt(index), first, end); !scanned) {
            return scanned;
        }

        first = end;
    }

    return Result<void>::Success();
}

Result<void> TerrainGrassBuilder::ScanTerrain(const TerrainInfo& info, usize first,
                                              usize end) noexcept {
    ObjectHandle rootProxy{};
    GrassRoot root;
    bool hasRoot = false;
    for (usize index = first; index < end; ++index) {
        Entry& entry = entries_[index];
        const Optional<IntVec2> cell = info.ComponentKey(entry.component);
        const ObjectHandle proxy = cell.HasValue() ? info.ComponentProxy(*cell) : ObjectHandle{};
        entry.cell = cell.HasValue() ? *cell : IntVec2{};
        entry.proxy = proxy;
        if (proxy != rootProxy || !hasRoot) {
            auto read = ReadGrassRoot(world_, proxy, root.toWorld, root.toLevel);
            if (!read && !IsGone(read.Error())) {
                return read;
            }

            rootProxy = proxy;
            hasRoot = read.IsOk();
        }

        if (hasRoot) {
            ScanComponent(info, root, entry);
        } else {
            SetNothingToBuild(entry);
        }
    }

    return WarnUnknownOverrides(info, entries_.View().Mid(first, end - first));
}

void TerrainGrassBuilder::SetNothingToBuild(Entry& entry) noexcept {
    CancelRequest(entry);
    entry.state = State::Current;
    entry.isForced = false;
    entry.hasCurrentMap = false;
    entry.isKeyed = false;
    // 다시 만들 것이 생기면 바뀐 것으로 보이게 한다.
    entry.materialHash = ContentHash{};
}

void TerrainGrassBuilder::ScanComponent(const TerrainInfo& info, const GrassRoot& root,
                                        Entry& entry) noexcept {
    AssetId material{};
    bool bakesHeight = false;
    Transform local;
    bool hasEditData = false;
    auto read = world_.With<TerrainComponent>(
        entry.component, [&](TerrainComponent& value) noexcept -> Result<void> {
            hasEditData = value.EditData() != nullptr;
            return world_.With<TerrainProxy>(
                value.GetOwner(), [&](const TerrainProxy& proxy) noexcept {
                    material = TerrainCombinationSource::Of(value, proxy).SurfaceMaterial();
                    bakesHeight = proxy.bakeMaterialPositionOffsetIntoCollision;
                    local.translation = TerrainComponent::ExpectedRelativeLocation(
                        value.sectionBase, proxy.sectionBase);
                });
        });
    if (!read || !hasEditData) {
        SetNothingToBuild(entry);
        return;
    }

    const double half = static_cast<double>(info.ComponentSizeQuads()) * 0.5;
    entry.center = root.toWorld.TransformPoint(local.translation + Vec3d(half, half, 0.0));
    // component의 상대 자리에는 회전과 scale이 없어, root의 scale이 축마다 달라도 합칠 수 있다.
    Transform placed = root.toLevel;
    placed.translation = root.toLevel.TransformPoint(local.translation);
    const ContentHash placement = TerrainGrassMapPlacementKey(placed);
    const uint64 revision = info.MergedRevision(entry.component);
    const bool isMerged = entry.mergedRevision != revision;
    bool isChanged = isMerged || !(entry.placement == placement);
    entry.placement = placement;
    entry.mergedRevision = revision;
    entry.isKeyed = entry.isKeyed && !isMerged;
    if (entry.material != material) {
        entry.material = material;
        isChanged = true;
    }

    if (entry.bakesHeight != bakesHeight) {
        entry.bakesHeight = bakesHeight;
        entry.isKeyed = false;
        isChanged = true;
    }

    const bool wasWaiting = entry.state == State::Waiting;
    const ContentHash materialHash = entry.materialHash;
    if (!ApplyMaterial(entry)) {
        entry.hasCurrentMap = false;
        return;
    }

    // 그리는 중이면 그 결과를 받은 뒤에 다시 견준다.
    isChanged = isChanged || wasWaiting || !(entry.materialHash == materialHash);
    entry.hasCurrentMap = entry.hasCurrentMap && !isChanged;
    if (entry.state != State::Rendering && isChanged) {
        entry.state = State::Unchecked;
        entry.triedTick = 0;
    }
}

bool TerrainGrassBuilder::NeedsMap(const TerrainGrassMaterial* material,
                                   bool bakesHeight) noexcept {
    return material != nullptr &&
           (!material->outputs.IsEmpty() || !material->physicalMaterials.IsEmpty() || bakesHeight);
}

bool TerrainGrassBuilder::ApplyMaterial(Entry& entry) noexcept {
    auto grass = materials_.Find(entry.material);
    if (!grass) {
        CancelRequest(entry);
        entry.state = State::Waiting;
        return false;
    }

    if (!NeedsMap(grass.Value(), entry.bakesHeight)) {
        SetNothingToBuild(entry);
        bool hadGrass = false;
        auto cleared = world_.With<TerrainComponent>(
            entry.component, [&](TerrainComponent& value) noexcept -> Result<void> {
                hadGrass = HasStoredGrass(value);
                return hadGrass ? value.StoreGrassMap(
                                      {}, Array<TerrainNamedGrassType>(TerrainAllocator()))
                                : Result<void>::Success();
            });
        if (!cleared) {
            Fail(entry, cleared.Error());
        } else if (hadGrass) {
            NoteMapChanged(entry);
        }

        return false;
    }

    if (!entry.isKeyed || !(entry.materialHash == grass.Value()->hash)) {
        entry.materialHash = grass.Value()->hash;
        entry.isKeyed = false;
    }

    return true;
}

Result<void> TerrainGrassBuilder::WarnUnknownOverrides(const TerrainInfo& info,
                                                       Span<const Entry> entries) noexcept {
    // 이 지형의 머티리얼을 모두 읽을 수 있을 때만 "없는 이름"이라고 할 수 있다.
    NamePool& names = *world_.Objects().Names();
    Array<AssetId> materials(TerrainAllocator());
    Array<Name> known(TerrainAllocator());
    Array<ObjectHandle> proxies(TerrainAllocator());
    for (const Entry& entry : entries) {
        if (entry.state == State::Waiting) {
            return Result<void>::Success();
        }

        const Optional<IntVec2> cell = info.ComponentKey(entry.component);
        const ObjectHandle proxy = cell.HasValue() ? info.ComponentProxy(*cell) : ObjectHandle{};
        if (!proxy.IsNull() && !proxies.Contains(proxy)) {
            if (auto added = proxies.TryPushBack(proxy); !added) {
                return added;
            }
        }

        if (materials.Contains(entry.material)) {
            continue;
        }

        if (auto added = materials.TryPushBack(entry.material); !added) {
            return added;
        }

        auto grass = materials_.Find(entry.material);
        if (!grass || grass.Value() == nullptr) {
            continue;
        }

        for (const TerrainGrassMaterialOutput& output : grass.Value()->outputs) {
            // pool에 없는 이름은 필드에도 없다.
            if (auto name = names.TryFind(output.name.View())) {
                if (auto added = known.TryPushBack(name.Value()); !added) {
                    return added;
                }
            }
        }
    }

    Array<UnknownOverride> found(TerrainAllocator());
    for (const ObjectHandle proxy : proxies) {
        if (auto collected = CollectOverrides(proxy, known.View(), found); !collected) {
            return collected;
        }
    }

    for (const UnknownOverride& unknown : found) {
        bool isWarned = false;
        for (const UnknownOverride& warned : unknownOverrides_) {
            isWarned = isWarned || (warned.proxy == unknown.proxy && warned.name == unknown.name);
        }

        if (isWarned) {
            continue;
        }

        auto text = names.Acquire(unknown.name);
        Log::Warning(
            LogTerrainEditor,
            "Terrain {Terrain} overrides the grass type of \"{Grass}\", but no material of "
            "the terrain has a grass output with that name",
            info.TerrainGuid(), text ? text.Value().View() : StringView());
        if (auto added = unknownOverrides_.TryPushBack(unknown); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainGrassBuilder::CollectOverrides(ObjectHandle proxy, Span<const Name> known,
                                                   Array<UnknownOverride>& found) noexcept {
    auto read = world_.With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept -> Result<void> {
        for (const TerrainGrassTypeOverride& entry : value.grassTypeOverrides) {
            bool isKnown = entry.name.IsNone();
            for (const Name name : known) {
                isKnown = isKnown || name == entry.name;
            }

            if (isKnown) {
                continue;
            }

            if (auto added = found.TryPushBack(UnknownOverride{proxy, entry.name}); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    });
    if (!read && IsGone(read.Error())) {
        return Result<void>::Success();
    }

    return read;
}

void TerrainGrassBuilder::RefreshBusy() noexcept {
    const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    for (TerrainState& terrain : terrains_) {
        terrain.isBusy = subsystem->HasMergeRequests(terrain.guid, GrassInputMerges) ||
                         subsystem->HasRenderRequests(terrain.guid);
    }
}

void TerrainGrassBuilder::CheckEntries(usize limit) noexcept {
    usize computed = 0;
    for (Entry& entry : entries_) {
        if (entry.state != State::Unchecked || terrains_[entry.terrain].isBusy) {
            continue;
        }

        if (!entry.isKeyed) {
            if (computed == limit) {
                return;
            }

            ++computed;
            if (!ComputeKey(entry)) {
                continue;
            }
        }

        CompareStored(entry);
    }
}

bool TerrainGrassBuilder::ComputeKey(Entry& entry) noexcept {
    auto computed = world_.With<TerrainComponent>(
        entry.component, [&](TerrainComponent& value) noexcept -> Result<void> {
            if (value.EditData() == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            auto key =
                TerrainGrassMapKey({*value.EditData(), entry.materialHash, entry.bakesHeight});
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            entry.key = key.Value();
            return Result<void>::Success();
        });
    entry.isKeyed = computed.IsOk();
    if (!computed) {
        Fail(entry, computed.Error());
    }

    return entry.isKeyed;
}

void TerrainGrassBuilder::CompareStored(Entry& entry) noexcept {
    bool isSame = false;
    auto read =
        world_.With<TerrainComponent>(entry.component, [&](const TerrainComponent& value) noexcept {
            const TerrainComponentEditData* data = value.EditData();
            isSame = data != nullptr && data->grass.map && data->grass.key == entry.key &&
                     data->grass.placement == entry.placement;
        });
    if (!read) {
        Fail(entry, read.Error());
        return;
    }

    entry.hasCurrentMap = isSame;
    entry.state = isSame && !entry.isForced ? State::Current : State::Outdated;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
