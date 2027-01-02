// 저장한 식생을 메시의 인스턴스로 내는 소스의 시험이다(Docs/Design/Foliage 8.9절): 묶음의 값,
// 번호와 자리, 게임에서 줄거나 버려지는 타입의 깃발, 읽지 못하는 타입, Actor의 메시만 그리는 타입.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageCellCookTestSupport.h"

#include <FoliageTools/Actors/FoliageActorPieces.h>
#include <FoliageTools/Cells/FoliageInstanceSource.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>

namespace rocks::test::foliage_instance_source_tests_file {

namespace {

using namespace foliage_cell_cook;

constexpr uint64 TrunkMeshId = 5670;
constexpr uint64 LeafMeshId = 5671;
constexpr uint64 BarkId = 5672;
constexpr double Tolerance = 1.0e-3;

// 열린 패키지의 대표 에셋을 준다.
class SetOpener final : public FoliageAssetOpener {
public:
    explicit SetOpener(EditorPackageSet& set) noexcept : set_(set) {
    }

    Result<ObjectHandle> Open(const AssetId& asset, StringView) noexcept override {
        auto package = set_.Open(asset);
        if (!package) {
            return package;
        }

        return set_.Registry().FindChild(set_.Access(), package.Value(), StringView());
    }

private:
    EditorPackageSet& set_;
};

// 칸 하나와 메시 둘, 재질 하나다. 나무 타입에만 메시와 재질이 있다.
struct SourceScene : CellCookScene {
    explicit SourceScene(const char* tag) noexcept : CellCookScene(tag), groups(env.allocator) {
        ready = ready &&
                AddAsset(TrunkMeshId, "/Game/Foliage/Trunk", GeneratedType<StaticMesh>::Id()) &&
                AddAsset(LeafMeshId, "/Game/Foliage/Leaf", GeneratedType<StaticMesh>::Id()) &&
                AddAsset(BarkId, "/Game/Foliage/Bark", GeneratedType<MaterialInstance>::Id()) &&
                UseMesh(TreeId, TrunkMeshId) &&
                Change<FoliageTypeStaticMesh>(TreeId, [this](FoliageTypeStaticMesh& type,
                                                             ObjectHandle asset) noexcept {
                    // 첫 칸은 메시의 재질을 쓴다.
                    ObjectRegistry& registry = set->Registry();
                    CHECK(registry.InsertReferenceAt(set->Access(), asset, type.overrideMaterials,
                                                     0, {}));
                    CHECK(registry.InsertReferenceAt(set->Access(), asset, type.overrideMaterials,
                                                     1, RepresentativeOf(*set, BarkId)));
                });
    }

    bool AddAsset(uint64 id, const char* path, TypeId type) noexcept {
        auto logical = ParseLogicalPath(env.allocator, path);
        return logical && set->Create(logical.Value(), type, FixedId(id)).IsOk();
    }

    // 타입을 fn(type, 그 handle)로 고친다. 저장하지 않는다.
    template <class Type, class Fn>
    bool Change(uint64 id, Fn&& fn) noexcept {
        const ObjectHandle asset = RepresentativeOf(*set, id);
        return !asset.IsNull() &&
               WithBorrow<Type>(set->Registry(), asset, [&](Type& type) noexcept {
                   fn(type, asset);
                   return true;
               });
    }

    bool UseMesh(uint64 type, uint64 mesh) noexcept {
        return Change<FoliageTypeStaticMesh>(
            type, [&](FoliageTypeStaticMesh& value, ObjectHandle asset) noexcept {
                CHECK(set->Registry().SetReference(set->Access(), asset, value.mesh,
                                                   RepresentativeOf(*set, mesh)));
            });
    }

    // 나무 타입을 기본값에서 fn으로 고쳐 묶음을 다시 얻고, 그 하나의 깃발을 준다.
    template <class Fn>
    SavedInstanceGroup TreeAfter(Fn&& fn) noexcept {
        CHECK(Change<FoliageTypeStaticMesh>(
            TreeId, [&fn](FoliageTypeStaticMesh& type, ObjectHandle) noexcept { fn(type); }));
        CHECK(List() && groups.groups.Size() == 1);
        SavedInstanceGroup group(env.allocator);
        return groups.groups.IsEmpty() ? Move(group) : Move(groups.groups[0]);
    }

    SavedInstanceInput Input() noexcept {
        return SavedInstanceInput{world.Get(), node, set.Get()};
    }

    bool List() noexcept {
        groups.groups.Clear();
        groups.dependencies.Clear();
        return source.ListGroups(Input(), groups).IsOk();
    }

    Result<void> Read(const SavedInstanceGroup& group, uint32 first, uint32 count,
                      SavedInstances& out) noexcept {
        return source.ReadInstances(Input(), group, first, count, out);
    }

    // block의 식생 id를 fn으로 고친다.
    template <class Fn>
    bool ChangePlant(uint32 block, uint32 id, Fn&& fn) noexcept {
        auto changed =
            world->With<FoliageCellComponent>(node, [&](FoliageCellComponent& cell) noexcept {
                const FoliageEditBlock& edited = cell.Blocks()[block];
                FoliageInstance plant = edited.instances[edited.Find(id)];
                fn(plant);
                return cell.SetInstances(block, Span<const FoliageInstance>(&plant, 1));
            });
        return changed.IsOk();
    }

    FoliageInstanceSource source;
    SavedInstanceGroups groups;
};

bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() < Tolerance;
}

// 위에서 보아 90도 돌린 식생이다. +X가 +Y로 간다.
void TurnQuarter(FoliageInstance& plant) noexcept {
    plant.rotation = Quaternion<float>(0.0f, 0.0f, 0.70710678f, 0.70710678f);
}

} // namespace

TEST(FoliageTools_InstanceSourceGivesSavedPlants) {
    SourceScene scene("foliage-source-plants");
    REQUIRE(scene.ready && scene.Plant(TreeId, 5) && scene.List());
    REQUIRE(scene.groups.groups.Size() == 1);
    CHECK(scene.groups.dependencies.Size() == 1 && scene.groups.dependencies[0] == FixedId(TreeId));
    const SavedInstanceGroup& tree = scene.groups.groups[0];
    CHECK(tree.group == FixedId(TreeId) && tree.part == 0 && tree.partInstance == 0);
    CHECK(tree.mesh == FixedId(TrunkMeshId) && tree.count == 5);
    REQUIRE(tree.overrideMaterials.Size() == 2);
    CHECK(tree.overrideMaterials[0].IsNull() && tree.overrideMaterials[1] == FixedId(BarkId));

    SavedInstances read(scene.env.allocator);
    REQUIRE(scene.Read(tree, 0, 5, read) && read.ids.Size() == 5 && read.transforms.Size() == 5);
    for (uint32 index = 0; index < 5; ++index) {
        // 시험은 z에 심은 차례를 적었다.
        CHECK(read.ids[index] == index + 1);
        CHECK(read.transforms[index].translation.z == static_cast<double>(index));
    }

    CHECK(scene.Read(tree, 5, 0, read) && read.ids.IsEmpty());
    CHECK(scene.Read(tree, 4, 2, read).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Read(tree, 6, 0, read).Error() == ErrorCode::InvalidArgument);

    const ContentHash placedBefore = tree.placedHash;
    CHECK(placedBefore != ContentHash{});
    // 하나를 지워도 나머지의 번호는 그대로다. 옛 목록으로는 읽지 못한다.
    const uint32 removed = 3;
    REQUIRE(scene.world->With<FoliageCellComponent>(
        scene.node, [&removed](FoliageCellComponent& cell) noexcept {
            return cell.RemoveInstances(0, Span<const uint32>(&removed, 1));
        }));
    CHECK(scene.Read(tree, 0, 5, read).Error() == ErrorCode::NotReady);
    REQUIRE(scene.ChangePlant(0, 4, [](FoliageInstance& plant) noexcept {
        TurnQuarter(plant);
        plant.scale = Vector3<float>(2.0f, 2.0f, 2.0f);
    }));
    REQUIRE(scene.List() && scene.groups.groups.Size() == 1);
    CHECK(scene.groups.groups[0].placedHash != placedBefore);
    REQUIRE(scene.Read(scene.groups.groups[0], 1, 2, read) && read.ids.Size() == 2);
    CHECK(read.ids[0] == 2 && read.ids[1] == 4);
    const Transform& turned = read.transforms[1];
    CHECK(IsNear(turned.TransformVector(Vec3d(1.0, 0.0, 0.0)), Vec3d(0.0, 2.0, 0.0)));
}

// 무엇을 구울지는 읽는 쪽이 정한다. 소스는 모든 타입을 깃발과 함께 낸다.
TEST(FoliageTools_InstanceSourceTellsWhatTheGameRemoves) {
    SourceScene scene("foliage-source-flags");
    REQUIRE(scene.ready && scene.Plant(TreeId, 1));
    const SavedInstanceGroup tree = scene.TreeAfter([](FoliageTypeStaticMesh&) noexcept {});
    CHECK(tree.mobility == ComponentMobility::Static && tree.castShadow && tree.castStaticShadow);
    CHECK(!tree.castShadowAsTwoSided && tree.visibleInReflectionCaptures);
    CHECK(!tree.followsDensityScale && !tree.discardedOnLoad);

    // 충돌이 있는 나무는 밀도 배율을 켜도 줄지 않는다.
    CHECK(!scene
               .TreeAfter(
                   [](FoliageTypeStaticMesh& type) noexcept { type.enableDensityScaling = true; })
               .followsDensityScale);
    CHECK(scene
              .TreeAfter([](FoliageTypeStaticMesh& type) noexcept {
                  // 이 World에는 충돌 프로필이 없어 값이 정한다.
                  CHECK(type.collisionProfileName.TryAssign("Custom"));
                  type.bodySettings.collisionEnabled = CollisionEnabled::NoCollision;
              })
              .followsDensityScale);
    CHECK(!scene
               .TreeAfter([](FoliageTypeStaticMesh& type) noexcept {
                   type.navigationGeometryExport = NavigationGeometryExport::Always;
               })
               .followsDensityScale);

    const SavedInstanceGroup changed = scene.TreeAfter([](FoliageTypeStaticMesh& type) noexcept {
        type.mobility = ComponentMobility::Movable;
        type.castShadow = false;
        type.castStaticShadow = false;
        type.castShadowAsTwoSided = true;
        type.visibleInReflectionCaptures = false;
        type.enableDiscardOnLoad = true;
    });
    CHECK(changed.mobility == ComponentMobility::Movable);
    CHECK(!changed.castShadow && !changed.castStaticShadow && changed.castShadowAsTwoSided);
    CHECK(!changed.visibleInReflectionCaptures && changed.discardedOnLoad);
}

// 메시가 없는 타입과 지운 타입만 빠진다. 고치면 묶음이 생기므로 본 에셋으로는 적는다.
TEST(FoliageTools_InstanceSourceLeavesOutUnreadableTypes) {
    SourceScene scene("foliage-source-unreadable");
    REQUIRE(scene.ready && scene.Plant(GrassId, 2) && scene.Plant(GoneId, 1) &&
            scene.Plant(TreeId, 3) && scene.List());
    REQUIRE(scene.groups.groups.Size() == 1);
    CHECK(scene.groups.groups[0].group == FixedId(TreeId) && scene.groups.groups[0].count == 3);
    REQUIRE(scene.groups.dependencies.Size() == 3);
    CHECK(scene.groups.dependencies[0] == FixedId(GrassId) &&
          scene.groups.dependencies[1] == FixedId(GoneId) &&
          scene.groups.dependencies[2] == FixedId(TreeId));

    REQUIRE(scene.UseMesh(GrassId, LeafMeshId) && scene.List());
    REQUIRE(scene.groups.groups.Size() == 2);
    CHECK(scene.groups.groups[0].mesh == FixedId(LeafMeshId));

    SavedInstances read(scene.env.allocator);
    REQUIRE(scene.Read(scene.groups.groups[1], 0, 3, read));
    CHECK(read.ids.Size() == 3);
}

// Actor를 놓는 타입은 묶음이 없고, Actor의 메시만 그리는 타입은 (조각, 변환)마다 묶음 하나다. 빈
// 조각은 빠지지만 뒤 조각의 번호는 그대로다.
TEST(FoliageTools_InstanceSourcePlacesActorPieces) {
    SourceScene scene("foliage-source-pieces");
    REQUIRE(scene.ready && scene.AddActorType() && scene.Plant(BushId, 2) &&
            scene.ChangePlant(0, 1, [](FoliageInstance& plant) noexcept {
                TurnQuarter(plant);
                plant.position = Vector3<float>(100.0f, 0.0f, 0.0f);
            }));
    REQUIRE(scene.List());
    CHECK(scene.groups.groups.IsEmpty() && scene.groups.dependencies.Size() == 1);

    const auto at = [](double x, double z) noexcept {
        return Transform(Quatd::Identity(), Vec3d(x, 0.0, z), Vec3d::One());
    };
    Array<CapturedFoliagePiece> pieces(FoliageAllocator());
    REQUIRE(pieces.TryResize(2));
    REQUIRE(pieces[0].mesh.TryAssign(FixedId(TrunkMeshId), StringView()) &&
            pieces[1].mesh.TryAssign(FixedId(LeafMeshId), StringView()));
    REQUIRE(pieces[0].transforms.TryPushBack(at(0.0, 0.0)) &&
            pieces[0].transforms.TryPushBack(at(0.0, 30.0)) &&
            pieces[1].transforms.TryPushBack(at(5.0, 0.0)));
    SetOpener opener(*scene.set);
    REQUIRE(StoreFoliageActorPieces(scene.set->Registry(), scene.set->Access(),
                                    RepresentativeOf(*scene.set, BushId), pieces.View(), opener));
    REQUIRE(scene.Change<FoliageTypeActor>(
        BushId, [](FoliageTypeActor& type, ObjectHandle) noexcept { type.staticMeshOnly = true; }));
    REQUIRE(scene.List() && scene.groups.groups.Size() == 3);
    const Array<SavedInstanceGroup>& groups = scene.groups.groups;
    CHECK(groups[0].part == 0 && groups[0].partInstance == 0 && groups[1].part == 0 &&
          groups[1].partInstance == 1 && groups[2].part == 1 && groups[2].partInstance == 0);
    CHECK(groups[1].mesh == FixedId(TrunkMeshId) && groups[2].mesh == FixedId(LeafMeshId));
    // 조각의 해시는 첫 변환의 묶음에만 있고, 조각마다 자기 변환을 모두 담는다.
    const ContentHash trunkHash = groups[0].placedHash;
    CHECK(trunkHash != ContentHash{} && groups[1].placedHash == ContentHash{});
    CHECK(groups[2].placedHash != ContentHash{} && groups[2].placedHash != trunkHash);
    CHECK(groups[0].duplicate == 0 && groups[1].duplicate == 0 && groups[2].duplicate == 0);

    SavedInstances read(scene.env.allocator);
    REQUIRE(scene.Read(groups[1], 0, 2, read));
    CHECK(read.ids[0] == 1 && IsNear(read.transforms[0].translation, Vec3d(100.0, 0.0, 30.0)));
    REQUIRE(scene.Read(groups[2], 0, 2, read));
    CHECK(IsNear(read.transforms[0].translation, Vec3d(100.0, 5.0, 0.0)));

    // 목록을 얻은 뒤 첫 조각의 메시를 지웠다.
    const SavedInstanceGroup leaf = Move(scene.groups.groups[2]);
    const SavedInstanceGroup trunk = Move(scene.groups.groups[0]);
    REQUIRE(scene.Change<FoliageTypeActor>(BushId, [&scene](FoliageTypeActor& type,
                                                            ObjectHandle asset) noexcept {
        CHECK(scene.set->Registry().SetElementReference(scene.set->Access(), asset, type.pieces, 0,
                                                        type.pieces[0].mesh, ObjectHandle{}));
    }));
    CHECK(scene.Read(trunk, 0, 2, read).Error() == ErrorCode::NotReady);
    CHECK(scene.Read(leaf, 0, 2, read));
    REQUIRE(scene.List() && scene.groups.groups.Size() == 1);
    CHECK(scene.groups.groups[0].part == 1);
}

} // namespace rocks::test::foliage_instance_source_tests_file

#endif
