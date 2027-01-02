#include "RenderSceneLitTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <StaticLightingWorld/LightBakeInstanceQuery.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <StaticLightingWorld/LightingValidityTable.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

// 인스턴스 정적 메시의 구운 가림 표지 시험이다(Docs/Design/Ignis 14.8.12절): 깃발만 다시 보내기,
// 게임 중의 변경, 자리를 따로 쓰는 묶음, 편집 중의 판정.
using namespace rocks;
namespace render_scene_baked_instances_tests {

using namespace rocks::render_scene_lit_test;

constexpr uint32 CasterMask =
    render::RenderInstanceCastsStaticShadow | render::RenderInstanceBakedOccluder;
constexpr uint32 Unbaked = render::RenderInstanceCastsStaticShadow;
constexpr uint32 Baked = CasterMask;
constexpr uint32 Moving = 0;

Transform PlacedAt(double x) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0));
}

// 인스턴스 셋을 저장한 Static 인스턴스 메시 하나를 편입한 장면이다. 받아들인 packet의 행 깃발을
// 적어 둔다.
struct BakedRig {
    BakedRig() noexcept : lit(env) {
    }

    // hasGroup이면 구운 항목을 묶음의 키로 만든다(컴포넌트 자신의 항목은 없다).
    bool Begin(WorldKind kind, bool hasGroup = false,
               ComponentMobility mobility = ComponentMobility::Static) noexcept {
        lit.scene.worldKind = kind;
        if (!RegisterRegistryTypes(env) || !RegisterWorldIntegrationTypes(env.modules) ||
            !lit.Connect() || !lit.scene.MakeAuthor()) {
            return false;
        }

        const AuthoredLevel source = lit.scene.Author(true);
        const ObjectHandle authored = lit.scene.AuthorLight<InstancedStaticMeshComponent>(source);
        if (authored.IsNull() ||
            !SetTestMesh(*lit.scene.author, lit.allocator, authored, MaterialAsset) ||
            !Edit(*lit.scene.author, authored,
                  [](InstancedStaticMeshComponent& ism) noexcept {
                      const Transform placed[] = {PlacedAt(0.0), PlacedAt(100.0), PlacedAt(200.0)};
                      return ism.AddInstances(placed).IsOk();
                  }) ||
            !lit.scene.MakeMobility(authored, mobility)) {
            return false;
        }

        const LightBakeKey own = lit.scene.AuthoredKey(authored);
        group.asset = Guid{0x4749, 7};
        group.part = 1;
        LitSpec spec = SpecOf(LitAId, 1);
        spec.occluderOnly = true;
        spec.instanceKey = own;
        if (hasGroup) {
            auto ref = lit.scene.author->MakeEntityRef(env.allocator, authored);
            if (!ref) {
                return false;
            }

            spec.instanceKey =
                MakeLightBakeKey(ref.Value().entity, ref.Value().subPath.View(), group);
        }

        bakedKey = spec.instanceKey;
        lit.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        if (!lit.scene.Cook(Span<const LitSpec>(&spec, 1)) ||
            !lit.scene.MakeWorld(true, false, &lit.render)) {
            return false;
        }

        World& world = *lit.scene.world;
        lit.subsystem = world.GetSubsystem<RenderSceneSubsystem>();
        if (lit.subsystem == nullptr || !lit.subsystem->AttachConnection(lit.connection.Get())) {
            return false;
        }

        level = lit.scene.Adopt(source, LitAId, {}, true);
        component = level.IsNull() ? ObjectHandle{} : lit.scene.FindComponent(own);
        return !component.IsNull() && SetTestMesh(world, lit.allocator, component, MaterialAsset) &&
               (kind == WorldKind::Editor || world.BeginPlay().IsOk()) && lit.scene.rig.Settle() &&
               Step();
    }

    bool End() noexcept {
        return lit.subsystem->AttachConnection(nullptr).IsOk();
    }

    template <class Fn>
    static bool Edit(World& world, ObjectHandle target, Fn&& change) noexcept {
        auto edited = world.With<InstancedStaticMeshComponent>(target, change);
        return edited && edited.Value();
    }

    template <class Fn>
    bool Edit(Fn&& change) noexcept {
        return Edit(*lit.scene.world, component, change);
    }

    bool Add(double x) noexcept {
        return Edit([x](InstancedStaticMeshComponent& ism) noexcept {
            return ism.AddInstance(PlacedAt(x)).IsOk();
        });
    }

    bool Move(int32 index, double x) noexcept {
        return Edit([index, x](InstancedStaticMeshComponent& ism) noexcept {
            return ism.UpdateInstanceTransform(index, PlacedAt(x)).IsOk();
        });
    }

    bool Remove(int32 index) noexcept {
        return Edit([index](InstancedStaticMeshComponent& ism) noexcept {
            return ism.RemoveInstance(index).IsOk();
        });
    }

    // World와 연결을 한 프레임 돌린다.
    bool Step(bool accepted = true) noexcept {
        RenderSceneFrame frame;
        if (!lit.scene.world->Tick(1.0 / 60.0) || !lit.Frame(frame, accepted)) {
            return false;
        }

        const render::SceneChangeList& changes = frame.packets[0].changes;
        adds = static_cast<uint32>(changes.adds.Size());
        removes = static_cast<uint32>(changes.removes.Size());
        flagUpdates = static_cast<uint32>(changes.flagUpdates.Size());
        if (!accepted) {
            return true;
        }

        for (const render::RenderInstanceAdd& added : changes.adds) {
            row = added.id;
            flags = added.desc.flags;
        }

        for (const render::RenderInstanceFlagsUpdate& update : changes.flagUpdates) {
            if (!(update.id == row)) {
                return false;
            }

            flags = update.flags;
        }

        return true;
    }

    uint32 Casters() const noexcept {
        return flags & CasterMask;
    }

    // 행을 다시 만들지 않고 깃발만 보냈는가다.
    bool SentFlagsOnly() const noexcept {
        return adds == 0 && removes == 0 && flagUpdates == 1;
    }

    bool SentNothing() const noexcept {
        return adds == 0 && removes == 0 && flagUpdates == 0;
    }

    AssetEnv env;
    LitRenderRig lit;
    LightBakeInstanceGroup group;
    LightBakeKey bakedKey;
    ObjectHandle level;
    ObjectHandle component;
    render::RenderInstanceId row;
    uint32 flags = 0;
    uint32 adds = 0;
    uint32 removes = 0;
    uint32 flagUpdates = 0;
};

// 자료가 준비되면 행은 그대로 두고 깃발만 보낸다. 거부된 packet의 깃발은 다시 보낸다. 자료가
// 내려가면 표지만 꺼진다.
TEST(WorldIntegration_BakedInstancesSendFlagsOnly) {
    BakedRig rig;
    REQUIRE(rig.Begin(WorldKind::Game));
    REQUIRE((rig.adds == 1 && rig.Casters() == Unbaked));
    MakeTexturesReady(rig.lit.resources);
    REQUIRE(rig.Step(false));
    CHECK(rig.SentFlagsOnly());
    REQUIRE(rig.Step());
    CHECK((rig.SentFlagsOnly() && rig.Casters() == Baked));
    REQUIRE(rig.Step());
    CHECK(rig.SentNothing());

    REQUIRE(rig.lit.scene.world->SetLevelLightingData(rig.level, AssetId{}));
    REQUIRE(rig.Step());
    CHECK((rig.SentFlagsOnly() && rig.Casters() == Unbaked));
    REQUIRE(rig.End());
}

// 게임이 인스턴스를 없애면 표지를 두고, 더하거나 옮기면 정적 깃발까지 끈다. 그 뒤로는 되돌려도
// 켜지지 않는다.
TEST(WorldIntegration_BakedInstancesInPlay) {
    for (const bool isMoved : {false, true}) {
        BakedRig rig;
        REQUIRE(rig.Begin(WorldKind::Game));
        MakeTexturesReady(rig.lit.resources);
        REQUIRE((rig.Step() && rig.Casters() == Baked));
        REQUIRE((rig.Remove(2) && rig.Step()));
        CHECK((rig.SentNothing() && rig.Casters() == Baked));

        REQUIRE(((isMoved ? rig.Move(1, 150.0) : rig.Add(300.0)) && rig.Step()));
        CHECK((rig.SentFlagsOnly() && rig.Casters() == Moving));
        REQUIRE(((isMoved ? rig.Move(1, 100.0) : rig.Remove(2)) && rig.Step()));
        CHECK((rig.SentNothing() && rig.Casters() == Moving));
        REQUIRE(rig.End());
    }
}

// Stationary 인스턴스는 굽지 않으므로 정적 그림자가 아니다.
TEST(WorldIntegration_BakedInstancesNeedStaticMobility) {
    BakedRig rig;
    REQUIRE(rig.Begin(WorldKind::Game, false, ComponentMobility::Stationary));
    MakeTexturesReady(rig.lit.resources);
    REQUIRE(rig.Step());
    CHECK((rig.SentNothing() && rig.Casters() == Moving));
    REQUIRE(rig.End());
}

// 자리를 따로 쓰는 묶음은 구운 항목을 찾았을 때만 정적 그림자다. 인스턴스를 다시 넣고 자리를 쓰면
// 게임 중의 변경으로 세지 않는다.
TEST(WorldIntegration_BakedInstancesFollowOrigin) {
    BakedRig rig;
    REQUIRE(rig.Begin(WorldKind::Game, true));
    MakeTexturesReady(rig.lit.resources);
    REQUIRE(rig.Step());
    CHECK((rig.SentNothing() && rig.Casters() == Unbaked));

    const auto setOrigin = [&rig](uint32 part) noexcept {
        BakedInstanceOrigin origin;
        origin.component = rig.component;
        origin.group = rig.group;
        origin.group.part = part;
        return rig.Edit([&origin](InstancedStaticMeshComponent& ism) noexcept {
            ism.SetBakedOrigin(origin);
            return true;
        });
    };
    REQUIRE((setOrigin(rig.group.part) && rig.Step()));
    CHECK((rig.SentFlagsOnly() && rig.Casters() == Baked));
    REQUIRE((setOrigin(rig.group.part + 1) && rig.Step()));
    CHECK((rig.SentFlagsOnly() && rig.Casters() == Moving));
    REQUIRE((rig.Add(300.0) && setOrigin(rig.group.part) && rig.Step()));
    CHECK((rig.SentFlagsOnly() && rig.Casters() == Baked));
    REQUIRE(rig.End());
}

#if ROCKS_WITH_EDITOR_DATA

// 인스턴스의 해시가 구울 때와 같은지만 보는 유효성 hook이다.
class PlacementValidity final : public LightingValidityProvider {
public:
    explicit PlacementValidity(Allocator& allocator) noexcept
        : table(allocator), previous(SetLightingValidityProvider(this)) {
    }

    ~PlacementValidity() override {
        (void)SetLightingValidityProvider(previous);
    }

    // key의 항목 하나를 가진 판정 테이블을 만든다.
    bool Fill(AssetEnv& env, const LightBakeKey& key) noexcept {
        constexpr uint64 TablePackageId = 5811;
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), FixedId(TablePackageId),
                               PackageKind::Cooked);
        if (!made) {
            return false;
        }

        const ObjectHandle handle = asset_test::Make<LevelLightingData>(
            registry, GeneratedType<LevelLightingData>::Id(), made.Value().Handle(), "");
        return !handle.IsNull() && asset_test::WithBorrow<LevelLightingData>(
                                       registry, handle, [&](LevelLightingData& value) noexcept {
                                           value.publishId = LitPublishId(LitAId);
                                           auto entry =
                                               value.instances.TryEmplaceBack(env.allocator);
                                           if (!entry) {
                                               return false;
                                           }

                                           entry.Value()->key = key;
                                           return table.Assign(value).IsOk();
                                       });
    }

    uint32 FingerprintVersion() const noexcept override {
        return table.FingerprintVersion();
    }

    uint64 Revision() const noexcept override {
        return 1;
    }

    const LightingValidityTable* FindTable(AssetId lightingData) noexcept override {
        // 채우기 전의 빈 테이블은 올린 자료를 지난 것으로 만든다.
        const bool isFilled = !(table.PublishId() == Guid{});
        return isFilled && lightingData == FixedId(LitAId) ? &table : nullptr;
    }

    bool IsInstanceValid(World&, ObjectHandle, const LightmapInstanceEntry&) noexcept override {
        return true;
    }

    bool AreInstancesValid(World&, const LightBakeInstanceQuery& query,
                           const LightmapInstanceEntry&) noexcept override {
        ++asked;
        baked = baked == ContentHash{} ? query.placedHash : baked;
        return query.mesh == MeshAsset && query.placedHash == baked;
    }

    bool IsLightValid(World&, ObjectHandle, const LightBakeLightEntry&) noexcept override {
        return true;
    }

    LightingValidityTable table;
    LightingValidityProvider* previous;
    // 처음 물은 해시를 구운 것으로 본다.
    ContentHash baked;
    uint32 asked = 0;
};

// 편집 World에서는 판이 프레임마다 바뀌는 동안 묻지 않고 굽지 않은 것으로 그리며, 멎은 다음
// 프레임에 한 번 묻는다. 되돌리면 다시 켜진다.
TEST(WorldIntegration_BakedInstancesWaitForEdits) {
    BakedRig rig;
    PlacementValidity validity(rig.lit.allocator);
    REQUIRE(rig.Begin(WorldKind::Editor));
    REQUIRE(validity.Fill(rig.env, rig.bakedKey));
    REQUIRE(rig.lit.scene.registry->UpdateValidity());
    MakeTexturesReady(rig.lit.resources);
    REQUIRE(rig.Step());
    CHECK((rig.SentFlagsOnly() && rig.Casters() == Baked));

    const uint32 before = validity.asked;
    for (const double x : {110.0, 120.0, 130.0}) {
        REQUIRE((rig.Move(1, x) && rig.Step()));
        CHECK((validity.asked == before && rig.Casters() == Unbaked));
    }

    REQUIRE(rig.Step());
    CHECK((validity.asked == before + 1 && rig.Casters() == Unbaked));
    REQUIRE(rig.Step());
    CHECK((validity.asked == before + 1 && rig.SentNothing()));

    REQUIRE((rig.Move(1, 100.0) && rig.Step()));
    CHECK((validity.asked == before + 1 && rig.Casters() == Unbaked));
    REQUIRE(rig.Step());
    CHECK((validity.asked == before + 2 && rig.SentFlagsOnly() && rig.Casters() == Baked));

    // 편집 중에는 더한 것도 지문으로만 가린다.
    REQUIRE((rig.Add(300.0) && rig.Step() && rig.Step()));
    CHECK(rig.Casters() == Unbaked);
    REQUIRE((rig.Remove(3) && rig.Step() && rig.Step()));
    CHECK(rig.Casters() == Baked);
    REQUIRE(rig.End());
}

// Tryout은 지문을 견주지만, 없앤 뒤에도 없애기 전의 해시로 답해 표지가 남는다.
TEST(WorldIntegration_BakedInstancesKeepMarkInTryout) {
    BakedRig rig;
    PlacementValidity validity(rig.lit.allocator);
    REQUIRE(rig.Begin(WorldKind::Tryout));
    REQUIRE(validity.Fill(rig.env, rig.bakedKey));
    REQUIRE(rig.lit.scene.registry->UpdateValidity());
    MakeTexturesReady(rig.lit.resources);
    REQUIRE((rig.Step() && rig.Casters() == Baked));
    for (const int32 index : {2, 1}) {
        REQUIRE((rig.Remove(index) && rig.Step()));
        CHECK((rig.SentNothing() && rig.Casters() == Baked));
    }

    REQUIRE((rig.Add(300.0) && rig.Step()));
    CHECK(rig.Casters() == Moving);
    REQUIRE(rig.End());
}

#endif

} // namespace render_scene_baked_instances_tests
