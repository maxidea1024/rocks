#pragma once

// 지형 Polyte 메시 시험의 공용 틀이다(Docs/Design/Terrain 16.7절): 편집 데이터와 렌더 자료가 있는
// 작은 지형, 저장 전 처리 대신 묶음을 적는 함수, 파생 메시가 있는지를 시험이 정하는 에셋 관리자.
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetPackagePreparer.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/AssetId.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Polyte/TerrainPolyteActor.generated.h>
#include <Terrain/Polyte/TerrainPolyteActor.h>
#include <Terrain/Polyte/TerrainPolyteComponent.generated.h>
#include <Terrain/Polyte/TerrainPolyteComponent.h>
#include <Terrain/Polyte/TerrainPolyteContent.h>
#include <Terrain/Polyte/TerrainPolyteGroups.h>
#include <Terrain/Polyte/TerrainPolyteRecipe.h>
#include <Terrain/Polyte/TerrainPolyteSettings.h>
#include <Terrain/Polyte/TerrainPolyteSource.h>
#include <TestSupport/Test.h>

#include "TerrainRenderSendTestSupport.h"

namespace rocks::test::terrain_polyte_system {

using namespace rocks::test::terrain_render_send;

inline constexpr double PolyteScale = 100.0;
inline constexpr AssetId PolyteLevelId{Guid{0x706f6c7974656c76ull, 1}};
inline constexpr AssetId PolyteGround{Guid{0x706f6c7974656d61ull, 1}};
// 묶음 한 변의 quad 수다(component 8개).
inline constexpr int32 PolyteGroupQuads = TerrainPolyteGroups::Side(SendQuads) * SendQuads;

// 색인에 있는 메시를 시험이 정하는 준비자다. 메시 읽기는 끝나지 않는다: 시험이
// StaticMeshComponent::ApplyLoadedMeshInfo로 읽은 것처럼 한다.
class PolytePreparer final : public AssetPackagePreparer {
public:
    Result<AssetPrepareHandle> Begin(AssetId, LoadPriority) noexcept override {
        ++begins;
        return Result<AssetPrepareHandle>::Success(AssetPrepareHandle{begins, 1});
    }

    AssetPrepareStatus Status(AssetPrepareHandle) const noexcept override {
        return {};
    }

    Result<void> SetPriority(AssetPrepareHandle, LoadPriority) noexcept override {
        return Result<void>::Success();
    }

    void Release(AssetPrepareHandle) noexcept override {
        ++releases;
    }

    Result<void> Pump(AssetEntrySink&, AssetPrepareWork) noexcept override {
        return Result<void>::Success();
    }

    Result<AssetId> FindByPath(StringView) const noexcept override {
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    Result<TypeId> AssetType(AssetId asset) const noexcept override {
        for (const AssetId known : meshes) {
            if (known == asset) {
                return Result<TypeId>::Success(GeneratedType<StaticMesh>::Id());
            }
        }

        return Result<TypeId>::Failure(ErrorCode::NotFound);
    }

    Result<void> PrimaryInfo(AssetId, AssetPrimaryInfo&) const noexcept override {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> ListPrimaryAssets(TypeId, Array<AssetId>&) const noexcept override {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    DerivedAssetRecipes* DerivedRecipes() noexcept override {
        return &recipes;
    }

    Array<AssetId> meshes{TerrainAllocator()};
    SendFakeRecipes recipes;
    uint32 begins = 0;
    uint32 releases = 0;
};

// World에 있는 Polyte 메시 하나다.
struct PolyteShown {
    ObjectHandle actor{};
    ObjectHandle component{};
    AssetId asset{};
    Vec3d location{};
    usize sections = 0;
    bool castsShadow = false;
    ComponentMobility mobility = ComponentMobility::Static;
};

// Polyte를 켠 지형 하나다. component마다 heightmap의 자리와, 에디터 데이터 빌드에서는 높이가 서로
// 다른 편집 소스를 갖는다. World가 에셋 관리자보다 먼저 사라진다.
struct PolyteRig {
    explicit PolyteRig(WorldKind kind = WorldKind::Editor) noexcept
        : manager(env), loaderType(ComponentAssetLoader::Type()), rig(&loaderType, nullptr, kind) {
        place.material = PolyteGround;
        place.root = Transform(Quatd::Identity(), Vec3d::Zero(),
                               Vec3d(PolyteScale, PolyteScale, PolyteScale));
    }

    // 닫힌 World의 요청은 에셋 관리자가 다음 Pump에 놓는다. 그 callback이 World 할당기의 메모리를
    // 쥐고 있으므로 할당기보다 먼저 비운다.
    ~PolyteRig() {
        rig.fixture.world.Reset();
        if (manager.manager) {
            CHECK(manager.Pump());
        }
    }

    // proxy를 빌려 부른다. 추론한 반환형이라 쓰는 함수보다 앞에 둔다.
    template <class Function>
    auto OnProxy(ObjectHandle proxy, Function&& function) noexcept {
        return GetWorld().With<TerrainProxy>(proxy, Forward<Function>(function));
    }

    // World, 에셋 관리자, 렌더 연결을 갖추고 bases의 지형을 만든다. 저장된 묶음은 아직 없다.
    bool Start(Span<const IntVec2> bases) noexcept {
        constexpr uint64 EmptyPackage = 1;
        manager.scene.Add(EmptyPackage);
        if (!env.Ready() || !manager.Cook()) {
            return false;
        }

        manager.config.preparer = &preparer;
        if (!manager.Start() || !rig.Ready()) {
            return false;
        }

        auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
        if (loader == nullptr || !loader->BindManager(*manager.manager)) {
            return false;
        }

        rig.scene.Connect();
        terrain = rig.Spawn(place, bases, components);
        return Fill(terrain, components.View());
    }

    // proxy의 component들에 렌더 자료와 편집 소스를 넣고 Polyte를 켠다.
    bool Fill(ObjectHandle proxy, Span<const ObjectHandle> list) noexcept {
        const SharedPtr<TerrainRenderTexture> heightmap =
            SendHeightmap(static_cast<int32>(list.Size()));
        Array<TerrainRenderDataAssignment> slots(TerrainAllocator());
        for (usize index = 0; index < list.Size(); ++index) {
            TerrainRenderDataAssignment slot;
            slot.component = list[index];
            slot.slot = SendSlot(heightmap, static_cast<int32>(index));
            if (!slots.TryPushBack(Move(slot)) || !SetHeights(list[index], nextSeed)) {
                return false;
            }

            nextSeed = static_cast<uint16>(nextSeed + SeedStep);
        }

        return OnProxy(proxy,
                       [&](TerrainProxy& value) noexcept {
                           value.enablePolyte = true;
                           return value.SetRenderData(slots.View());
                       })
            .IsOk();
    }

    // 편집 소스를 seed로 정한 높이로 바꾼다. 같은 seed는 같은 높이다.
    bool SetHeights(ObjectHandle component, uint16 seed) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        auto made = TerrainComponentEditData::TryCreate(SendQuads);
        if (!made) {
            return false;
        }

        for (usize index = 0; index < made.Value().VertexCount(); ++index) {
            made.Value().merged.heights[index] = static_cast<uint16>(seed + index);
        }

        return rig
            .On(component,
                [&](TerrainComponent& value) noexcept {
                    return value.SetEditData(Move(made.Value()));
                })
            .IsOk();
#else
        (void)component;
        (void)seed;
        return true;
#endif
    }

    // 저장 전 처리처럼 proxy의 지금 묶음을 적고, 저장이 끝난 것처럼 그 메시를 색인에 넣는다.
    bool Save(ObjectHandle proxy) noexcept {
        return Write(proxy) && Index(proxy);
    }

    bool Save() noexcept {
        return Save(terrain);
    }

    // proxy의 지금 묶음을 polyteGroups에 적는다.
    bool Write(ObjectHandle proxy) noexcept {
        Array<TerrainPolyteGroup> saved(TerrainAllocator());
        const bool isRead = OnProxy(proxy, [&](TerrainProxy& value) noexcept -> Result<void> {
                                Array<ObjectHandle> list(TerrainAllocator());
                                if (auto listed = value.TerrainComponents(list); !listed) {
                                    return listed;
                                }

                                return Groups(value, list.View(), saved);
                            }).IsOk();
        if (!isRead || !OnProxy(proxy, [&](TerrainProxy& value) noexcept {
                value.polyteGroups = Move(saved);
            })) {
            return false;
        }

        Subsystem().PolyteGroupsChanged();
        return true;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 병합이 component의 높이를 바꾼 것처럼 한다. 같은 seed는 같은 높이다.
    bool Sculpt(ObjectHandle component, uint16 seed) noexcept {
        return SetHeights(component, seed) &&
               Subsystem()
                   .NotifyMergedDataChanged(TerrainId(), component, TerrainMergeKind::Heightmap)
                   .IsOk();
    }
#endif

    // Tick 두 번이면 가만히 있는 묶음 넷까지의 해시를 구해 메시를 만들고, 그것을 읽은 것처럼 한다.
    bool MakeReady() noexcept {
        if (!Tick(2)) {
            return false;
        }

        for (const PolyteShown& shown : Meshes()) {
            if (!FinishLoading(shown, true)) {
                return false;
            }
        }

        return CountOf(TerrainPolyteGroupState::Ready) == Meshes().Size();
    }

    Guid TerrainId() const noexcept {
        return Guid{SendGuidHigh, place.guidLow};
    }

    // proxy에 적힌 묶음의 메시를 색인에 넣는다.
    bool Index(ObjectHandle proxy) noexcept {
        Array<AssetId> added(TerrainAllocator());
        return ListMeshes(proxy, added) && preparer.meshes.TryAppend(added.View()).IsOk();
    }

    // proxy에 적힌 묶음마다의 메시 id다.
    bool ListMeshes(ObjectHandle proxy, Array<AssetId>& out) noexcept {
        return OnProxy(
                   proxy,
                   [&](TerrainProxy& value) noexcept -> Result<void> {
                       for (const TerrainPolyteGroup& group : value.polyteGroups) {
                           const auto recipe = TerrainPolyteRecipe::Of(value.terrainGuid, group);
                           String text(TerrainAllocator());
                           if (auto encoded = recipe.Encode(TerrainAllocator(), text); !encoded) {
                               return encoded;
                           }

                           auto id = DerivedAssetId(DerivedAssetRecipeView{
                               TerrainPolyteGeneratorName, group.level.asset, text.View()});
                           if (!id) {
                               return Result<void>::Failure(id.Error());
                           }

                           if (auto added = out.TryPushBack(id.Value()); !added) {
                               return added;
                           }
                       }

                       return Result<void>::Success();
                   })
            .IsOk();
    }

    bool Tick(int32 count = 1) noexcept {
        for (int32 index = 0; index < count; ++index) {
            rig.scene.callCount = 0;
            if (!rig.Tick()) {
                return false;
            }
        }

        return true;
    }

    World& GetWorld() noexcept {
        return rig.GetWorld();
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return *rig.fixture.Subsystem();
    }

    // proxy(null이면 모든 지형)의 묶음이 모두 state이고 수가 count인지다.
    bool AllAre(TerrainPolyteGroupState state, uint32 count = 1, ObjectHandle proxy = {}) noexcept {
        const TerrainPolyteGroupCounts counts = Subsystem().Polyte().Counts(GetWorld(), proxy);
        return counts.Total() == count && counts.Of(state) == count;
    }

    uint32 CountOf(TerrainPolyteGroupState state) noexcept {
        return Subsystem().Polyte().Counts(GetWorld()).Of(state);
    }

    // World의 메시들이다. 같은 Actor의 것은 더한 차례다.
    Array<PolyteShown> Meshes() noexcept {
        static constexpr usize MaxComponents = 32;
        Array<PolyteShown> shown(TerrainAllocator());
        World& world = GetWorld();
        Array<ObjectHandle> actors(TerrainAllocator());
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (!world.IsPendingDestroy(actor) &&
                world.With<TerrainPolyteActor>(actor, [](TerrainPolyteActor&) noexcept {})) {
                SendMust(actors.TryPushBack(actor));
            }
        });
        for (const ObjectHandle actor : actors) {
            ObjectHandle listed[MaxComponents];
            auto count = world.GetComponents(actor, Span<ObjectHandle>(listed));
            SendMust(count);
            for (uint32 index = 0; index < count.Value() && index < MaxComponents; ++index) {
                if (world.IsPendingDestroy(listed[index])) {
                    continue;
                }

                PolyteShown item;
                item.actor = actor;
                item.component = listed[index];
                const auto read = world.With<TerrainPolyteComponent>(
                    listed[index], [&](TerrainPolyteComponent& mesh) noexcept {
                        item.asset = mesh.GetStaticMesh().asset;
                        item.location = mesh.WorldLocation();
                        item.sections = mesh.Sections().Size();
                        item.castsShadow = mesh.CastsShadow();
                        item.mobility = mesh.Mobility();
                    });
                if (read) {
                    SendMust(shown.TryPushBack(item));
                }
            }
        }

        return shown;
    }

    // component가 잇고 있는 메시다. 렌더 장면이 받은 것과 다르면 시험 실패다.
    ObjectHandle Linked(ObjectHandle component) noexcept {
        ObjectHandle mesh;
        IntVec2 base{};
        SendMust(rig.On(component, [&](TerrainComponent& value) noexcept {
            mesh = value.PolyteMesh();
            base = value.sectionBase;
        }));
        const SendFakeScene::Item* item = rig.scene.Find(base);
        CHECK(item == nullptr || item->polyteMesh == mesh);
        return mesh;
    }

    // 모든 component가 메시에 이어졌는지(또는 하나도 이어지지 않았는지)다.
    bool AllLinked(bool linked) noexcept {
        for (const ObjectHandle component : components) {
            if (Linked(component).IsNull() == linked) {
                return false;
            }
        }

        return true;
    }

    // 메시를 다 읽은 것처럼 한다.
    bool FinishLoading(const PolyteShown& shown, bool hasPolyte) noexcept {
        // 읽기가 끝나면 기다리는 요청이 없다.
        GetWorld().GetSubsystem<ComponentAssetLoader>()->ReleaseAll(shown.component);
        StaticMeshLoadInfo info(TerrainAllocator());
        info.hasPolyte = hasPolyte;
        return GetWorld()
            .With<TerrainPolyteComponent>(shown.component,
                                          [&](TerrainPolyteComponent& mesh) noexcept {
                                              return mesh.ApplyLoadedMeshInfo(shown.asset, info);
                                          })
            .IsOk();
    }

    static constexpr uint16 SeedStep = 500;

    asset_test::AssetEnv env;
    PolytePreparer preparer;
    asset_test::ManagerRig manager;
    WorldSubsystemType loaderType;
    SendRig rig;
    // Start가 만들 지형이다.
    SendTerrain place;
    Array<ObjectHandle> components{TerrainAllocator()};
    ObjectHandle terrain{};
    uint16 nextSeed = SeedStep;

private:
    // list를 묶음으로 나눠 out에 적는다.
    Result<void> Groups(const TerrainProxy& proxy, Span<const ObjectHandle> list,
                        Array<TerrainPolyteGroup>& out) noexcept {
        Array<IntVec2> bases(TerrainAllocator());
        for (const ObjectHandle component : list) {
            auto base = rig.On(component,
                               [](TerrainComponent& value) noexcept { return value.sectionBase; });
            SendMust(base);
            SendMust(bases.TryPushBack(base.Value()));
        }

        auto groups = TerrainPolyteGroups::Create(SendQuads, bases.View());
        SendMust(groups);
        TerrainPolyteSettings settings;
#if ROCKS_WITH_EDITOR_DATA
        auto decided = TerrainPolyteSettings::Decide(proxy, place.root.scale);
        SendMust(decided);
        settings = decided.Value();
#else
        (void)proxy;
#endif
        for (usize index = 0; index < groups.Value().Count(); ++index) {
            TerrainPolyteGroup group(TerrainAllocator());
            const Span<const int32> members = groups.Value().Components(index);
            const IntVec2 first = bases[static_cast<usize>(members[0])];
            SendMust(group.level.TryAssign(PolyteLevelId, StringView()));
            group.firstCell = IntVec2(first.x / SendQuads, first.y / SendQuads);
            group.settings = settings;
            group.contentHash = HashOf(settings, list, members);
            if (auto added = out.TryPushBack(Move(group)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    ContentHash HashOf(const TerrainPolyteSettings& settings, Span<const ObjectHandle> list,
                       Span<const int32> members) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        Array<TerrainPolyteSource> sources(TerrainAllocator());
        for (const int32 member : members) {
            SendMust(
                rig.On(list[static_cast<usize>(member)], [&](TerrainComponent& value) noexcept {
                    return sources.TryPushBack(TerrainPolyteSource{
                        IntVec2(value.sectionBase.x / SendQuads, value.sectionBase.y / SendQuads),
                        value.EditData()});
                }));
        }

        auto hash = TerrainPolyteContentHash(settings, sources.View());
        SendMust(hash);
        return hash.Value();
#else
        (void)settings;
        (void)list;
        ContentHash hash;
        hash.bytes[0] = static_cast<uint8>(1 + members[0]);
        return hash;
#endif
    }
};

} // namespace rocks::test::terrain_polyte_system
