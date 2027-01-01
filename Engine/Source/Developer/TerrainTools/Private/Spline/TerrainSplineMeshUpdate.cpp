// spline 메시 컴포넌트를 지금 spline에 맞춘다(Docs/Design/Terrain 8.13.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSplineMeshKey.h"
#include "TerrainSplineMeshWriter.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Error.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.generated.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainActorSpawn.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainComponentAdd.h>
#include <TerrainTools/Edit/TerrainComponentPrepare.h>
#include <TerrainTools/Edit/TerrainSpawnPrepare.h>
#include <TerrainTools/Spline/TerrainSplineMeshPlacement.h>
#include <TerrainTools/Spline/TerrainSplineMeshPlan.h>
#include <TerrainTools/Spline/TerrainSplineMeshUpdate.h>
#include <TerrainTools/World/TerrainRegionGrid.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

namespace {

constexpr StringView SplineMeshesActorDomain = "Rocks.Terrain.SplineMeshesActor.v1";
constexpr usize SplineMeshNone = IndexNone;

// 메시를 담을 Actor 하나를 가리킨다: region 격자의 칸이거나, 늘 로드되는 하나다.
struct SplineMeshPlace {
    bool isCell = false;
    IntVec2 cell;

    friend bool operator==(const SplineMeshPlace&, const SplineMeshPlace&) noexcept = default;
};

// 놓을 메시 하나다.
struct SplineMeshWanted {
    const TerrainSplineMeshPlacement* placement = nullptr;
    Name source;
    ContentHash key;
    SplineMeshPlace place;
    // 이미 컴포넌트가 있어 만들지 않아도 된다.
    bool isPlaced = false;
};

// 지금 있는 Actor 하나다.
struct SplineMeshHolder {
    ObjectHandle actor;
    SplineMeshPlace place;
    // 끝까지 남길 기록들이다. 없앨 것은 빠져 있다.
    Array<TerrainSplineMeshRecord> records{TerrainAllocator()};
    // records 가운데 이번에 구하지 못해 그대로 둘 메시다.
    Array<ObjectHandle> unread{TerrainAllocator()};
    // 레벨의 기록과 다르다.
    bool hasNewRecords = false;
    // 같은 칸의 둘째이거나, 남을 메시가 없다.
    bool isDoomed = false;
    // 새로 만들 메시의 수다.
    usize additions = 0;
    bool isModified = false;
};

// 값을 다시 넣을 컴포넌트다.
struct SplineMeshRewrite {
    usize holder = 0;
    usize record = 0;
    usize wanted = 0;
};

// 메시 하나의 출처와 자리다. 놓을 것과 있는 것을 짝짓는 키다.
struct SplineMeshOrigin {
    SplineMeshPlace place;
    Name source;
    uint32 number = 0;

    friend bool operator==(const SplineMeshOrigin&, const SplineMeshOrigin&) noexcept = default;
};

struct SplineMeshOriginHash {
    uint64 operator()(const SplineMeshOrigin& origin) const noexcept {
        const uint64 cell = (static_cast<uint64>(static_cast<uint32>(origin.place.cell.x)) << 32) |
                            static_cast<uint32>(origin.place.cell.y);
        const uint64 place = HashCombine(MixHash(cell), MixHash(origin.place.isCell ? 1 : 0));
        return HashCombine(HashCombine(Hash<Name>{}(origin.source), MixHash(origin.number)), place);
    }
};

// 지형 주인에게서 읽은 값이다.
struct SplineMeshOwner {
    ObjectHandle actor;
    ObjectHandle level;
    TerrainRegionGrid grid;
    int32 componentSizeQuads = 0;
    bool isSpatiallyLoaded = false;
    Name runtimeGrid;
    Array<SoftObjectRef<Object>> worldLayers{TerrainAllocator()};
    bool includesInHlod = true;
    SoftObjectRef<Object> hlodLayer{TerrainAllocator()};
    // spline component의 World 자리다. 만든 Actor의 root가 같은 방향과 크기로 선다.
    Transform frame = Transform::Identity();
    // spline 좌표 → 지형 정점 좌표다.
    Mat4d toTerrain = Mat4d::Identity();
    // 지형 정점 좌표 → spline 좌표다.
    Mat4d fromTerrain = Mat4d::Identity();

    // place의 Actor가 root를 두는 자리다(spline 좌표). 칸이면 그 칸 땅의 가운데라, 메시를 읽기 전에
    // 저장해 크기를 몰라도 스트리밍 셀이 맞다(UE UActorPartitionSubsystem도 칸 가운데에 만든다).
    Vec3d OriginOf(const SplineMeshPlace& place) const noexcept {
        if (!place.isCell) {
            return Vec3d::Zero();
        }

        const IntVec2 base = grid.SectionBaseOf(place.cell, componentSizeQuads);
        const double half = static_cast<double>(grid.sizeInComponents) *
                            static_cast<double>(componentSizeQuads) * 0.5;
        return fromTerrain.TransformPoint(
            Vec3d(static_cast<double>(base.x) + half, static_cast<double>(base.y) + half, 0.0));
    }

    // place의 Actor가 서는 World 자리다.
    Transform FrameOf(const SplineMeshPlace& place) const noexcept {
        Transform placed = frame;
        placed.translation = frame.TransformPoint(OriginOf(place));
        return placed;
    }
};

// 등록 전에 만든 컴포넌트를 채운다.
class SplineMeshComponentPrepare final : public TerrainComponentPrepare {
public:
    const TerrainSplineNetwork* network = nullptr;
    const TerrainSplineMeshPlacement* placement = nullptr;
    Vec3d origin;

    Result<void> Prepare(World& world, ObjectHandle component) noexcept override {
        return TerrainSplineMeshWriter(*network, *placement, origin).Apply(world, component);
    }
};

TypeId SplineMeshComponentType(const TerrainSplineMeshPlacement& placement) noexcept {
    return placement.isPoint ? ObjectTypeIdOf<StaticMeshComponent>()
                             : ObjectTypeIdOf<SplineMeshComponent>();
}

TerrainSplineMeshRecord SplineMeshMakeRecord(const SplineMeshWanted& wanted,
                                             ObjectHandle component) noexcept {
    TerrainSplineMeshRecord record;
    record.component = WeakObjectRef<StaticMeshComponent>(component);
    record.source = wanted.source;
    record.number = static_cast<int32>(wanted.placement->number);
    record.key = wanted.key;
    return record;
}

// 칸의 Actor는 region처럼 주인의 스트리밍 값을 따르고, 나머지 하나는 늘 로드된다. root는
// FrameOf의 자리에 선다. 바꾼 것이 있으면 참이다.
Result<bool> SplineMeshFollowOwner(World& world, const SplineMeshOwner& owner,
                                   const SplineMeshPlace& place, ObjectHandle actor) noexcept {
    using Out = Result<bool>;
    ObjectHandle root;
    auto followed = world.With<TerrainSplineMeshesActor>(
        actor, [&](TerrainSplineMeshesActor& value) noexcept -> Out {
            root = value.SceneRootHandle();
            const Vec3d origin = owner.OriginOf(place);
            bool isChanged = value.origin != origin;
            value.origin = origin;
            if (value.RuntimeGrid() != owner.runtimeGrid) {
                isChanged = true;
                if (auto set = value.SetRuntimeGrid(owner.runtimeGrid); !set) {
                    return Out::Failure(set.Error());
                }
            }

            const Span<const SoftObjectRef<Object>> layers = value.WorldLayers();
            bool isSame = layers.Size() == owner.worldLayers.Size();
            for (usize index = 0; isSame && index < layers.Size(); ++index) {
                isSame = layers[index] == owner.worldLayers[index];
            }

            if (!isSame) {
                isChanged = true;
                if (auto set = value.SetWorldLayers(owner.worldLayers.View()); !set) {
                    return Out::Failure(set.Error());
                }
            }

            if (value.IncludesInHlod() != owner.includesInHlod) {
                isChanged = true;
                if (auto set = value.SetIncludeInHlod(owner.includesInHlod); !set) {
                    return Out::Failure(set.Error());
                }
            }

            if (!(value.HlodLayer() == owner.hlodLayer)) {
                isChanged = true;
                if (auto set = value.SetHlodLayer(owner.hlodLayer); !set) {
                    return Out::Failure(set.Error());
                }
            }

            const bool isSpatial = place.isCell && owner.isSpatiallyLoaded;
            if (value.IsSpatiallyLoaded() != isSpatial) {
                isChanged = true;
                if (auto set = value.SetSpatiallyLoaded(isSpatial); !set) {
                    return Out::Failure(set.Error());
                }
            }

            return Out::Success(isChanged);
        });
    if (!followed) {
        return followed;
    }

    const Transform frame = owner.FrameOf(place);
    auto moved = world.With<SceneComponent>(root, [&](SceneComponent& scene) noexcept -> Out {
        const Transform& current = scene.RelativeTransform();
        if (current.translation == frame.translation && current.rotation == frame.rotation &&
            current.scale == frame.scale) {
            return Out::Success(false);
        }

        auto set = scene.SetRelativeTransform(frame);
        return set ? Out::Success(true) : Out::Failure(set.Error());
    });
    return moved ? Out::Success(followed.Value() || moved.Value()) : Move(moved);
}

// 등록 전의 새 Actor를 메시들로 채운다.
class SplineMeshActorPrepare final : public TerrainSpawnPrepare {
public:
    const SplineMeshOwner* owner = nullptr;
    const TerrainSplineNetwork* network = nullptr;
    Guid terrainGuid;
    SplineMeshPlace place;
    Array<const SplineMeshWanted*> meshes{TerrainAllocator()};

    Result<void> Prepare(World& world, ObjectHandle actor) noexcept override {
        if (auto followed = SplineMeshFollowOwner(world, *owner, place, actor); !followed) {
            return Result<void>::Failure(followed.Error());
        }

        Array<TerrainSplineMeshRecord> records(TerrainAllocator());
        if (auto reserved = records.TryReserve(meshes.Size()); !reserved) {
            return reserved;
        }

        const Vec3d origin = owner->OriginOf(place);
        for (const SplineMeshWanted* mesh : meshes) {
            auto component = world.AddComponent(actor, SplineMeshComponentType(*mesh->placement));
            if (!component) {
                return Result<void>::Failure(component.Error());
            }

            if (auto applied = TerrainSplineMeshWriter(*network, *mesh->placement, origin)
                                   .Apply(world, component.Value());
                !applied) {
                return applied;
            }

            (void)records.TryPushBack(SplineMeshMakeRecord(*mesh, component.Value()));
        }

        return world.With<TerrainSplineMeshesActor>(
            actor, [&](TerrainSplineMeshesActor& value) noexcept {
                value.terrainGuid = terrainGuid;
                value.cell = place.cell;
                value.isCell = place.isCell;
                return value.meshes.TryAppend(records.View());
            });
    }
};

// Actor의 GUID는 (지형, 칸)에서 정해져 다시 만들어도 같다.
Guid SplineMeshActorGuid(const Guid& terrainGuid, const SplineMeshPlace& place) noexcept {
    const GuidByteArray terrain = GuidBytes(terrainGuid);
    const uint32 words[] = {place.isCell ? 1u : 0u, static_cast<uint32>(place.cell.x),
                            static_cast<uint32>(place.cell.y)};
    constexpr usize WordBytes = sizeof(uint32);
    uint8 bytes[sizeof(words)] = {};
    for (usize index = 0; index < sizeof(words); ++index) {
        bytes[index] = static_cast<uint8>(words[index / WordBytes] >> (8 * (index % WordBytes)));
    }

    const Span<const uint8> parts[] = {terrain.View(), Span<const uint8>(bytes)};
    return DeriveGuid(SplineMeshesActorDomain, Span<const Span<const uint8>>(parts));
}

// 갱신 한 번이다.
class SplineMeshUpdater {
public:
    SplineMeshUpdater(World& world, const Guid& terrainGuid, TerrainSplineMeshBoxes& boxes,
                      TerrainChangeSink& sink, TerrainSplineMeshOutcome& outcome) noexcept
        : world_(world), terrainGuid_(terrainGuid), boxes_(boxes), sink_(sink), outcome_(outcome) {
    }

    Result<void> Run() noexcept {
        auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
        const TerrainInfo* const info =
            subsystem != nullptr ? subsystem->FindInfo(terrainGuid_) : nullptr;
        if (info == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 읽기와 계산이다. 여기까지는 World를 바꾸지 않는다.
        if (auto listed = ListHolders(*subsystem); !listed) {
            return listed;
        }

        if (auto read = ReadSplines(*subsystem, *info); !read) {
            return read;
        }

        if (auto planned = PlanTerrainSplineMeshes(network_, boxes_, plan_); !planned) {
            return planned;
        }

        outcome_.isWaiting = plan_.isWaiting;
        if (auto listed = ListWanted(); !listed) {
            return listed;
        }

        if (auto matched = Match(); !matched) {
            return matched;
        }

        auto written = Write();
        // 쓰다가 실패해도 그때까지 바뀐 Actor는 알린다.
        auto noted = NoteModified();
        outcome_.issues = Move(plan_.issues);
        return written ? Move(noted) : Move(written);
    }

private:
    Result<void> ListHolders(const TerrainWorldSubsystem& subsystem) noexcept {
        for (const ObjectHandle actor : subsystem.SplineMeshActors()) {
            if (world_.IsPendingDestroy(actor)) {
                continue;
            }

            SplineMeshHolder holder;
            holder.actor = actor;
            bool isMine = false;
            auto read = world_.With<TerrainSplineMeshesActor>(
                actor, [&](TerrainSplineMeshesActor& value) noexcept {
                    isMine = value.terrainGuid == terrainGuid_;
                    holder.place = {value.isCell, value.isCell ? value.cell : IntVec2()};
                    return isMine ? holder.records.TryAppend(value.meshes.View())
                                  : Result<void>::Success();
                });
            if (!read) {
                return read;
            }

            if (!isMine) {
                continue;
            }

            holder.isDoomed = FindHolder(holder.place) != SplineMeshNone;
            if (auto added = holders_.TryPushBack(Move(holder)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    usize FindHolder(const SplineMeshPlace& place) const noexcept {
        for (usize index = 0; index < holders_.Size(); ++index) {
            if (!holders_[index].isDoomed && holders_[index].place == place) {
                return index;
            }
        }

        return SplineMeshNone;
    }

    // 주인과 spline의 값을 읽는다. 주인이나 spline이 없으면 놓을 것이 없는 채로 성공한다.
    Result<void> ReadSplines(TerrainWorldSubsystem& subsystem, const TerrainInfo& info) noexcept {
        owner_.actor = info.Owner();
        const ObjectHandle component = owner_.actor.IsNull()
                                           ? ObjectHandle{}
                                           : TerrainSplinesComponent::Find(world_, owner_.actor);
        if (component.IsNull()) {
            return Result<void>::Success();
        }

        auto level = world_.GetActorLevel(owner_.actor);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        owner_.level = level.Value();
        owner_.componentSizeQuads = info.ComponentSizeQuads();
        auto owned =
            world_.With<Terrain>(owner_.actor, [&](Terrain& terrain) noexcept -> Result<void> {
                owner_.grid.sizeInComponents = terrain.gridSizeInComponents;
                owner_.isSpatiallyLoaded = terrain.newRegionsSpatiallyLoaded;
                owner_.runtimeGrid = terrain.RuntimeGrid();
                owner_.includesInHlod = terrain.IncludesInHlod();
                if (auto copied = owner_.hlodLayer.TryAssign(terrain.HlodLayer()); !copied) {
                    return copied;
                }

                return CopyLayers(terrain.WorldLayers());
            });
        if (!owned) {
            return owned;
        }

        const Optional<Transform> terrain = subsystem.TerrainToWorld(terrainGuid_);
        if (!terrain) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto toTerrain = terrain->ToMatrix().TryInverse();
        if (!toTerrain) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return world_.With<TerrainSplinesComponent>(
            component, [&](TerrainSplinesComponent& splines) noexcept -> Result<void> {
                const Mat4d toWorld = splines.WorldMatrix();
                owner_.frame =
                    Transform(splines.WorldQuaternion(), toWorld.TransformPoint(Vec3d::Zero()),
                              splines.WorldScale3D());
                owner_.toTerrain = toWorld * toTerrain.Value();
                auto fromTerrain = owner_.toTerrain.TryInverse();
                if (!fromTerrain) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                owner_.fromTerrain = fromTerrain.Value();
                if (auto copied = splines.CopyNetwork(network_); !copied) {
                    return copied;
                }

                if (auto named = CopyNames(splines.points, points_); !named) {
                    return named;
                }

                return CopyNames(splines.segments, segments_);
            });
    }

    Result<void> CopyLayers(Span<const SoftObjectRef<Object>> layers) noexcept {
        if (auto reserved = owner_.worldLayers.TryReserve(layers.Size()); !reserved) {
            return reserved;
        }

        for (const SoftObjectRef<Object>& layer : layers) {
            SoftObjectRef<Object> copy(TerrainAllocator());
            if (auto assigned = copy.TryAssign(layer); !assigned) {
                return assigned;
            }

            (void)owner_.worldLayers.TryPushBack(Move(copy));
        }

        return Result<void>::Success();
    }

    // objects의 이름을 같은 번호에 담는다. 없어진 객체는 None이다.
    template <class T>
    Result<void> CopyNames(const ObjectRefArray<T>& objects, Array<Name>& out) noexcept {
        ObjectRegistry& registry = world_.Objects();
        if (auto sized = out.TryResize(objects.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < objects.Size(); ++index) {
            out[index] = Name();
            const ObjectHandle object = objects[index];
            StringBuilder<MaxNameComponentBytes + 1> text(TerrainAllocator());
            if (object.IsNull() || !registry.GetName(world_.Access(), object, text)) {
                continue;
            }

            auto name = registry.Names()->TryIntern(text.View());
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            out[index] = name.Value();
        }

        return Result<void>::Success();
    }

    // 계산한 것마다 이름, 값의 해시와 담을 Actor를 정한다.
    Result<void> ListWanted() noexcept {
        if (auto reserved = wanted_.TryReserve(plan_.placements.Size()); !reserved) {
            return reserved;
        }

        for (const TerrainSplineMeshPlacement& placement : plan_.placements) {
            SplineMeshWanted wanted;
            wanted.placement = &placement;
            wanted.source =
                placement.isPoint ? points_[placement.source] : segments_[placement.source];
            if (wanted.source.IsNone()) {
                continue;
            }

            wanted.place = PlaceOf(placement);
            wanted.key =
                TerrainSplineMeshWriter(network_, placement, owner_.OriginOf(wanted.place)).Key();
            (void)wanted_.TryPushBack(wanted);
        }

        return Result<void>::Success();
    }

    SplineMeshPlace PlaceOf(const TerrainSplineMeshPlacement& placement) const noexcept {
        const TerrainSplineMeshSettings& settings =
            placement.isPoint ? network_.points[placement.source].mesh->rendering
                              : network_.segments[placement.source].meshes->rendering;
        if (!owner_.grid.HasRegions() || !settings.placesInRegions) {
            return {};
        }

        const Vec3d vertex = owner_.toTerrain.TransformPoint(placement.transform.translation);
        const double size = static_cast<double>(owner_.componentSizeQuads);
        // 지형에서 아주 먼 메시도 정수로 옮길 수 있게 자른다.
        constexpr double FarthestComponent = 1.0e6;
        const auto component = [size](double value) noexcept {
            return static_cast<int32>(
                math::Clamp(math::Floor(value / size), -FarthestComponent, FarthestComponent));
        };
        return {true, owner_.grid.CellOf(IntVec2(component(vertex.x), component(vertex.y)))};
    }

    // 놓을 것과 있는 것을 짝지어 다시 넣을 것과 없앨 것을 정한다.
    Result<void> Match() noexcept {
        HashMap<SplineMeshOrigin, usize, SplineMeshOriginHash> origins(TerrainAllocator());
        if (auto reserved = origins.Reserve(wanted_.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < wanted_.Size(); ++index) {
            const SplineMeshWanted& wanted = wanted_[index];
            const SplineMeshOrigin origin{wanted.place, wanted.source, wanted.placement->number};
            if (auto added = origins.Insert(origin, index); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        for (usize index = 0; index < holders_.Size(); ++index) {
            if (auto matched = MatchHolder(index, origins); !matched) {
                return matched;
            }
        }

        return Result<void>::Success();
    }

    Result<void>
    MatchHolder(usize index,
                const HashMap<SplineMeshOrigin, usize, SplineMeshOriginHash>& origins) noexcept {
        SplineMeshHolder& holder = holders_[index];
        if (holder.isDoomed) {
            outcome_.removed += static_cast<uint32>(holder.records.Size());
            return Result<void>::Success();
        }

        Array<TerrainSplineMeshRecord> kept(TerrainAllocator());
        if (auto reserved = kept.TryReserve(holder.records.Size()); !reserved) {
            return reserved;
        }

        for (const TerrainSplineMeshRecord& record : holder.records) {
            const ObjectHandle component = record.component.Handle();
            const bool isAlive = IsAlive(component);
            const SplineMeshOrigin origin{holder.place, record.source,
                                          static_cast<uint32>(record.number)};
            const usize* const found = origins.Find(origin);
            SplineMeshWanted* const wanted = found != nullptr ? &wanted_[*found] : nullptr;
            if (wanted != nullptr && !wanted->isPlaced && isAlive &&
                IsSplineMesh(component) != wanted->placement->isPoint) {
                wanted->isPlaced = true;
                if (record.key != wanted->key) {
                    if (auto added = rewrites_.TryPushBack({index, kept.Size(), *found}); !added) {
                        return added;
                    }
                }

                (void)kept.TryPushBack(record);
                continue;
            }

            if (wanted == nullptr && isAlive && IsKept(record.source)) {
                (void)kept.TryPushBack(record);
                if (auto added = holder.unread.TryPushBack(component); !added) {
                    return added;
                }

                continue;
            }

            holder.hasNewRecords = true;
            if (!isAlive) {
                continue;
            }

            if (auto added = doomed_.TryPushBack(component); !added) {
                return added;
            }
        }

        holder.records = Move(kept);
        return Result<void>::Success();
    }

    bool IsAlive(ObjectHandle component) const noexcept {
        return !component.IsNull() && world_.GetComponentState(component).IsOk() &&
               !world_.IsPendingDestroy(component);
    }

    bool IsSplineMesh(ObjectHandle component) const noexcept {
        auto type = world_.Objects().AcquireType(world_.Access(), component);
        return type && type.Value().IsA(ObjectTypeIdOf<SplineMeshComponent>());
    }

    // 이번에 계산하지 못해 만든 것을 그대로 둘 segment인지다.
    bool IsKept(Name source) const noexcept {
        for (const uint32 segment : plan_.keptSegments) {
            if (segments_[segment] == source) {
                return true;
            }
        }

        return false;
    }

    Result<void> Write() noexcept {
        if (auto removed = Remove(); !removed) {
            return removed;
        }

        for (const SplineMeshRewrite& rewrite : rewrites_) {
            SplineMeshHolder& holder = holders_[rewrite.holder];
            const SplineMeshWanted& wanted = wanted_[rewrite.wanted];
            TerrainSplineMeshRecord& record = holder.records[rewrite.record];
            holder.isModified = true;
            if (auto applied = TerrainSplineMeshWriter(network_, *wanted.placement,
                                                       owner_.OriginOf(wanted.place))
                                   .Apply(world_, record.component.Handle());
                !applied) {
                return applied;
            }

            record.key = wanted.key;
            holder.hasNewRecords = true;
            ++outcome_.changed;
        }

        if (auto added = AddToHolders(); !added) {
            return added;
        }

        for (SplineMeshHolder& holder : holders_) {
            if (holder.isDoomed) {
                continue;
            }

            if (auto shifted = ShiftUnread(holder); !shifted) {
                return shifted;
            }

            auto followed = SplineMeshFollowOwner(world_, owner_, holder.place, holder.actor);
            if (!followed) {
                return Result<void>::Failure(followed.Error());
            }

            holder.isModified = holder.isModified || followed.Value();
        }

        return SpawnHolders();
    }

    // root가 옮겨 갈 만큼 거꾸로 옮겨, 구하지 못한 메시를 spline 위의 제자리에 둔다.
    Result<void> ShiftUnread(const SplineMeshHolder& holder) noexcept {
        if (holder.unread.IsEmpty()) {
            return Result<void>::Success();
        }

        const Vec3d origin = owner_.OriginOf(holder.place);
        auto shift = world_.With<TerrainSplineMeshesActor>(
            holder.actor,
            [&](TerrainSplineMeshesActor& value) noexcept { return value.origin - origin; });
        if (!shift) {
            return Result<void>::Failure(shift.Error());
        }

        if (shift.Value() == Vec3d::Zero()) {
            return Result<void>::Success();
        }

        for (const ObjectHandle component : holder.unread) {
            if (auto moved = world_.With<SceneComponent>(
                    component,
                    [&](SceneComponent& mesh) noexcept {
                        return mesh.SetRelativeLocation(mesh.RelativeTransform().translation +
                                                        shift.Value());
                    });
                !moved) {
                return moved;
            }
        }

        return Result<void>::Success();
    }

    // 남는 메시가 없는 Actor와, 남는 Actor의 남는 메시를 없앤다.
    Result<void> Remove() noexcept {
        for (const SplineMeshWanted& wanted : wanted_) {
            const usize holder = wanted.isPlaced ? SplineMeshNone : FindHolder(wanted.place);
            if (holder != SplineMeshNone) {
                ++holders_[holder].additions;
            }
        }

        Array<ObjectHandle> actors(TerrainAllocator());
        for (SplineMeshHolder& holder : holders_) {
            holder.isDoomed =
                holder.isDoomed || (holder.records.IsEmpty() && holder.additions == 0);
            if (!holder.isDoomed) {
                continue;
            }

            if (auto added = actors.TryPushBack(holder.actor); !added) {
                return added;
            }
        }

        // Actor와 함께 없어지는 컴포넌트는 따로 없애지 않는다.
        Array<ObjectHandle> components(TerrainAllocator());
        for (const ObjectHandle component : doomed_) {
            auto owner = world_.With<Component>(
                component, [](Component& value) noexcept { return value.GetOwner(); });
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            if (actors.Contains(owner.Value())) {
                continue;
            }

            if (auto added = components.TryPushBack(component); !added) {
                return added;
            }
        }

        if (!components.IsEmpty()) {
            if (auto destroyed = sink_.DestroyComponents(world_, components.View()); !destroyed) {
                return destroyed;
            }
        }

        if (!actors.IsEmpty()) {
            if (auto destroyed = sink_.DestroyActors(world_, actors.View()); !destroyed) {
                return destroyed;
            }
        }

        outcome_.removed += static_cast<uint32>(doomed_.Size());
        for (SplineMeshHolder& holder : holders_) {
            if (holder.isDoomed || !holder.hasNewRecords) {
                continue;
            }

            holder.isModified = true;
            if (auto stored = StoreRecords(holder); !stored) {
                return stored;
            }
        }

        return Result<void>::Success();
    }

    // 레벨의 기록을 holder의 것으로 바꾼다.
    Result<void> StoreRecords(SplineMeshHolder& holder) noexcept {
        auto stored = world_.With<TerrainSplineMeshesActor>(
            holder.actor, [&](TerrainSplineMeshesActor& value) noexcept -> Result<void> {
                // 자리를 먼저 잡아 비운 채 실패하지 않게 한다.
                if (auto reserved = value.meshes.TryReserve(holder.records.Size()); !reserved) {
                    return reserved;
                }

                value.meshes.Clear();
                return value.meshes.TryAppend(holder.records.View());
            });
        holder.hasNewRecords = holder.hasNewRecords && !stored;
        return stored;
    }

    // 이미 있는 Actor에 메시를 더하고, 바뀐 기록을 적는다.
    Result<void> AddToHolders() noexcept {
        usize count = 0;
        for (SplineMeshHolder& holder : holders_) {
            count += holder.isDoomed ? 0 : holder.additions;
            if (auto reserved = holder.records.TryReserve(holder.records.Size() + holder.additions);
                !reserved) {
                return reserved;
            }

            // 만든 뒤에 기록하지 못하면 출처 없는 메시가 남으므로 Actor의 자리도 먼저 잡는다.
            if (holder.isDoomed || holder.additions == 0) {
                continue;
            }

            if (auto reserved = world_.With<TerrainSplineMeshesActor>(
                    holder.actor,
                    [&](TerrainSplineMeshesActor& value) noexcept {
                        return value.meshes.TryReserve(holder.records.Size() + holder.additions);
                    });
                !reserved) {
                return reserved;
            }
        }

        if (count > 0) {
            if (auto added = AddComponents(count); !added) {
                return added;
            }
        }

        for (SplineMeshHolder& holder : holders_) {
            if (holder.isDoomed || !holder.hasNewRecords) {
                continue;
            }

            if (auto stored = StoreRecords(holder); !stored) {
                return stored;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddComponents(usize count) noexcept {
        Array<SplineMeshComponentPrepare> prepares(TerrainAllocator());
        Array<TerrainComponentAdd> adds(TerrainAllocator());
        Array<usize> sources(TerrainAllocator());
        Array<ObjectHandle> added(TerrainAllocator());
        if (auto reserved = prepares.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = adds.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = sources.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto resized = added.TryResize(count); !resized) {
            return resized;
        }

        // 자리를 미리 잡았으므로 준비 단계의 주소는 바뀌지 않는다.
        for (usize index = 0; index < wanted_.Size(); ++index) {
            const SplineMeshWanted& wanted = wanted_[index];
            const usize holder = wanted.isPlaced ? SplineMeshNone : FindHolder(wanted.place);
            if (holder == SplineMeshNone) {
                continue;
            }

            SplineMeshComponentPrepare prepare;
            prepare.network = &network_;
            prepare.placement = wanted.placement;
            prepare.origin = owner_.OriginOf(wanted.place);
            (void)prepares.TryPushBack(prepare);
            (void)sources.TryPushBack(index);
            (void)adds.TryPushBack(TerrainComponentAdd{holders_[holder].actor,
                                                       SplineMeshComponentType(*wanted.placement),
                                                       &prepares.Last()});
        }

        if (auto made = sink_.AddComponents(world_, adds.View(), added.View()); !made) {
            return made;
        }

        for (usize index = 0; index < sources.Size(); ++index) {
            SplineMeshWanted& wanted = wanted_[sources[index]];
            SplineMeshHolder& holder = holders_[FindHolder(wanted.place)];
            wanted.isPlaced = true;
            holder.isModified = true;
            holder.hasNewRecords = true;
            (void)holder.records.TryPushBack(SplineMeshMakeRecord(wanted, added[index]));
        }

        outcome_.added += static_cast<uint32>(count);
        return Result<void>::Success();
    }

    // 담을 Actor가 없는 메시들을 새 Actor와 함께 만든다.
    Result<void> SpawnHolders() noexcept {
        Array<SplineMeshActorPrepare> prepares(TerrainAllocator());
        usize count = 0;
        for (const SplineMeshWanted& wanted : wanted_) {
            if (wanted.isPlaced) {
                continue;
            }

            SplineMeshActorPrepare* prepare = nullptr;
            for (SplineMeshActorPrepare& candidate : prepares) {
                prepare = candidate.place == wanted.place ? &candidate : prepare;
            }

            if (prepare == nullptr) {
                SplineMeshActorPrepare made;
                made.owner = &owner_;
                made.network = &network_;
                made.terrainGuid = terrainGuid_;
                made.place = wanted.place;
                if (auto added = prepares.TryPushBack(Move(made)); !added) {
                    return added;
                }

                prepare = &prepares.Last();
            }

            if (auto added = prepare->meshes.TryPushBack(&wanted); !added) {
                return added;
            }

            ++count;
        }

        if (prepares.IsEmpty()) {
            return Result<void>::Success();
        }

        Array<SpawnParams> params(TerrainAllocator());
        Array<TerrainActorSpawn> spawns(TerrainAllocator());
        if (auto reserved = params.TryReserve(prepares.Size()); !reserved) {
            return reserved;
        }

        if (auto reserved = spawns.TryReserve(prepares.Size()); !reserved) {
            return reserved;
        }

        if (auto resized = spawned_.TryResize(prepares.Size()); !resized) {
            return resized;
        }

        // 자리를 미리 잡았으므로 인자의 주소는 바뀌지 않는다.
        for (SplineMeshActorPrepare& prepare : prepares) {
            SpawnParams spawn = SpawnParams::At(owner_.FrameOf(prepare.place), owner_.level);
            spawn.replacesRootTransform = true;
            spawn.entityGuid = SplineMeshActorGuid(terrainGuid_, prepare.place);
            (void)params.TryPushBack(spawn);
            (void)spawns.TryPushBack(TerrainActorSpawn{ObjectTypeIdOf<TerrainSplineMeshesActor>(),
                                                       &params.Last(), &prepare});
        }

        if (auto made = sink_.SpawnActors(world_, spawns.View(), spawned_.View()); !made) {
            spawned_.Clear();
            return made;
        }

        outcome_.added += static_cast<uint32>(count);
        return Result<void>::Success();
    }

    Result<void> NoteModified() noexcept {
        for (const SplineMeshHolder& holder : holders_) {
            if (holder.isDoomed || !holder.isModified) {
                continue;
            }

            if (auto added = outcome_.modifiedActors.TryPushBack(holder.actor); !added) {
                return added;
            }
        }

        return outcome_.modifiedActors.TryAppend(spawned_.View());
    }

    World& world_;
    const Guid terrainGuid_;
    TerrainSplineMeshBoxes& boxes_;
    TerrainChangeSink& sink_;
    TerrainSplineMeshOutcome& outcome_;
    SplineMeshOwner owner_;
    TerrainSplineNetwork network_;
    // network의 점과 segment 객체의 이름이다.
    Array<Name> points_{TerrainAllocator()};
    Array<Name> segments_{TerrainAllocator()};
    TerrainSplineMeshPlan plan_;
    Array<SplineMeshHolder> holders_{TerrainAllocator()};
    Array<SplineMeshWanted> wanted_{TerrainAllocator()};
    Array<SplineMeshRewrite> rewrites_{TerrainAllocator()};
    // 없앨 컴포넌트다.
    Array<ObjectHandle> doomed_{TerrainAllocator()};
    Array<ObjectHandle> spawned_{TerrainAllocator()};
};

bool SplineMeshIsOrphan(World& world, const TerrainWorldSubsystem& subsystem,
                        ObjectHandle actor) noexcept {
    if (world.IsPendingDestroy(actor)) {
        return false;
    }

    auto guid = world.With<TerrainSplineMeshesActor>(
        actor, [](TerrainSplineMeshesActor& value) noexcept { return value.terrainGuid; });
    if (!guid) {
        return false;
    }

    const TerrainInfo* const info = subsystem.FindInfo(guid.Value());
    return info == nullptr || info->Owner().IsNull() || world.IsPendingDestroy(info->Owner());
}

} // namespace

Result<void> TerrainSplineMeshUpdate::Process(World& world, const Guid& terrainGuid,
                                              TerrainSplineMeshBoxes& boxes,
                                              TerrainChangeSink& sink,
                                              TerrainSplineMeshOutcome& outcome) noexcept {
    outcome = TerrainSplineMeshOutcome();
    SplineMeshUpdater updater(world, terrainGuid, boxes, sink, outcome);
    return updater.Run();
}

Result<ContentHash> TerrainSplineMeshUpdate::OwnerKey(World& world,
                                                      const Guid& terrainGuid) noexcept {
    using Out = Result<ContentHash>;
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr) {
        return Out::Failure(ErrorCode::NotFound);
    }

    const ObjectHandle owner = info->Owner();
    const ObjectHandle splines =
        owner.IsNull() ? ObjectHandle{} : TerrainSplinesComponent::Find(world, owner);
    const Optional<Transform> frame = subsystem->TerrainToWorld(terrainGuid);
    if (splines.IsNull() || !frame) {
        return Out::Success(ContentHash());
    }

    TerrainSplineMeshKey key;
    key.Add(*frame);
    auto read = world.With<Terrain>(owner, [&key](Terrain& terrain) noexcept {
        key.Add(terrain.gridSizeInComponents);
        key.Add(terrain.newRegionsSpatiallyLoaded);
        key.Add(Hash<Name>{}(terrain.RuntimeGrid()));
        for (const SoftObjectRef<Object>& layer : terrain.WorldLayers()) {
            key.Add(layer);
        }

        // 기본값이면 넣지 않아, 이 값이 없던 때에 저장한 열쇠와 같다.
        if (!terrain.IncludesInHlod() || !terrain.HlodLayer().IsNull()) {
            key.Add(StringView("Hlod"));
            key.Add(terrain.IncludesInHlod());
            key.Add(terrain.HlodLayer());
        }
    });
    if (!read) {
        return Out::Failure(read.Error());
    }

    read = world.With<TerrainSplinesComponent>(
        splines, [&key](TerrainSplinesComponent& component) noexcept {
            key.Add(component.WorldMatrix().TransformPoint(Vec3d::Zero()));
            key.Add(component.WorldQuaternion());
            key.Add(component.WorldScale3D());
        });
    return read ? Out::Success(key.Finish()) : Out::Failure(read.Error());
}

bool TerrainSplineMeshUpdate::HasWork(World& world, const Guid& terrainGuid) noexcept {
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr) {
        return false;
    }

    if (!info->Owner().IsNull() && !TerrainSplinesComponent::Find(world, info->Owner()).IsNull()) {
        return true;
    }

    for (const ObjectHandle actor : subsystem->SplineMeshActors()) {
        // 읽지 못한 것은 갱신이 까닭을 남긴다.
        auto isMine = world.With<TerrainSplineMeshesActor>(
            actor, [&terrainGuid](TerrainSplineMeshesActor& value) noexcept {
                return value.terrainGuid == terrainGuid;
            });
        if (!isMine || isMine.Value()) {
            return true;
        }
    }

    return false;
}

bool TerrainSplineMeshUpdate::HasOrphans(World& world) noexcept {
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return false;
    }

    for (const ObjectHandle actor : subsystem->SplineMeshActors()) {
        if (SplineMeshIsOrphan(world, *subsystem, actor)) {
            return true;
        }
    }

    return false;
}

Result<uint32> TerrainSplineMeshUpdate::RemoveOrphans(World& world,
                                                      TerrainChangeSink& sink) noexcept {
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<uint32>::Success(0);
    }

    Array<ObjectHandle> orphans(TerrainAllocator());
    for (const ObjectHandle actor : subsystem->SplineMeshActors()) {
        if (!SplineMeshIsOrphan(world, *subsystem, actor)) {
            continue;
        }

        if (auto added = orphans.TryPushBack(actor); !added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    if (orphans.IsEmpty()) {
        return Result<uint32>::Success(0);
    }

    if (auto destroyed = sink.DestroyActors(world, orphans.View()); !destroyed) {
        return Result<uint32>::Failure(destroyed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(orphans.Size()));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
