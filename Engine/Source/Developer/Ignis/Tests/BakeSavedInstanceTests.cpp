#include "CornellBoxBake.h"
#include "IgnisSavedInstances.h"
#include "IgnisSkyCaptureFixture.h"

// 저장한 자료로 만드는 인스턴스(식생)의 추출 시험이다(Docs/Design/Ignis 14.8.11절): 묶음의 값과 키,
// 저장된 번호, 순서, 빛을 가리는 조건, 하늘, 표면 나눠 쓰기, 읽는 사이의 편집, 구운 그늘.
// fixture의 Extract는 바로 하는 추출, 창구에 맡긴 추출, 간직한 것을 쓴 추출이 같은지도 본다.
using namespace rocks;
using namespace rocks::ignis_extract_test;

namespace bake_saved_instance_tests {

namespace {

constexpr AssetId OakType{Guid{0x4f414b0000000000ull, 1}};
constexpr AssetId PineType{Guid{0x50494e4500000000ull, 1}};
constexpr Vec3d CellLocation(20.0, -30.0, 0.0);
constexpr double TreeSize = 40.0;

Vec3d TreeLocation(uint32 number) noexcept {
    return Vec3d(-120.0 + 60.0 * number, 40.0, 60.0);
}

// ids마다 나무 하나를 둔다. 자리는 번호로 정한다.
bool AddTrees(TestSavedGroup* group, Span<const uint32> ids) noexcept {
    if (group == nullptr) {
        return false;
    }

    for (const uint32 id : ids) {
        if (!group->Add(id, TreeLocation(id), TreeSize)) {
            return false;
        }
    }

    return true;
}

const BakeInstance* FindTree(const BakeExtractResult& result, const LightBakeKey& key,
                             uint32 id) noexcept {
    for (const BakeInstance& instance : result.scene.instances) {
        if (instance.key == key && instance.subIndex == id) {
            return &instance;
        }
    }

    return nullptr;
}

uint32 NumberOf(const BakeExtractResult& result, const BakeInstance& instance) noexcept {
    return static_cast<uint32>(&instance - result.scene.instances.Data());
}

bool SameScene(const BakeExtractResult& left, const BakeExtractResult& right) noexcept {
    const auto one = BakeSceneRevision(left.scene);
    const auto other = BakeSceneRevision(right.scene);
    return one && other && one.Value() == other.Value();
}

// Cornell box와 컴포넌트 하나다.
struct SavedFixture : Fixture {
    SavedFixture() noexcept : saved(*this) {
        ready = ready && Build() && saved.ready && saved.Spawn(scene.level, CellLocation);
    }

    TestSavedInstances saved;
};

} // namespace

// 묶음 둘의 메시, 재질, 변환, 깃발, 번호와 키다. 빈 묶음과 메시가 없는 묶음은 빠지고, 저장한
// 인스턴스에는 IGN010이 없다.
TEST(BakeSavedInstances_GroupsBecomeOccluders) {
    SavedFixture fixture;
    REQUIRE(fixture.ready);
    BakeExtractResult baseline;
    REQUIRE(fixture.Extract(baseline).IsOk());

    const uint32 oaks[] = {1, 4};
    const uint32 pines[] = {2};
    REQUIRE(AddTrees(fixture.saved.AddGroup(OakType, Materials.red), oaks));
    TestSavedGroup* twoSided = fixture.saved.AddGroup(PineType, Materials.green);
    REQUIRE(AddTrees(twoSided, pines));
    twoSided->group.castShadowAsTwoSided = true;
    REQUIRE(fixture.saved.AddGroup(PineType, Materials.green, 1) != nullptr);
    TestSavedGroup* noMesh = fixture.saved.AddGroup(PineType, Materials.green, 2);
    REQUIRE(AddTrees(noMesh, pines));
    noMesh->group.mesh = AssetId{};

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.instances.Size() == CornellInstances + 3);
    CHECK(result.scene.allocations.Size() == baseline.scene.allocations.Size());
    CHECK(result.scene.meshes.Size() == baseline.scene.meshes.Size());
    CHECK(result.diagnostics.Size() == baseline.diagnostics.Size());

    const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
    const BakeInstance* left = FindInstance(result, fixture.PartKey(CornellPart::Left));
    REQUIRE((floor != nullptr && left != nullptr));
    for (const uint32 id : oaks) {
        const BakeInstance* tree = FindTree(result, fixture.saved.KeyOf(OakType), id);
        REQUIRE(tree != nullptr);
        CHECK(tree->mesh == floor->mesh);
        CHECK(HasFlag(*tree, BakeInstanceFlags::OccluderOnly));
        CHECK(HasFlag(*tree, BakeInstanceFlags::CastShadow));
        CHECK(!HasFlag(*tree, BakeInstanceFlags::CastShadowAsTwoSided));
        CHECK(tree->allocation == BakeNoAllocation);
        CHECK(result.scene.instanceMaterials[tree->firstMaterial] ==
              result.scene.instanceMaterials[left->firstMaterial]);
        const Vec3d at = CellLocation + TreeLocation(id) - result.scene.origin;
        CHECK(NearVector(tree->localToWorld.translation, static_cast<float>(at.x),
                         static_cast<float>(at.y), static_cast<float>(at.z)));
        CHECK(NearVector(tree->localToWorld.axisX, static_cast<float>(TreeSize), 0.0f, 0.0f));
    }

    const BakeInstance* pine = FindTree(result, fixture.saved.KeyOf(PineType), pines[0]);
    REQUIRE(pine != nullptr);
    CHECK(HasFlag(*pine, BakeInstanceFlags::CastShadowAsTwoSided));

    // 소스의 표가 없으면 아무것도 들지 않는다.
    fixture.savedInstances = nullptr;
    BakeExtractResult without;
    REQUIRE(fixture.Extract(without).IsOk());
    CHECK(SameScene(without, baseline));
}

// 숨긴 컴포넌트, 게임에서 숨긴 Actor는 ISM과 같이 빠진다.
TEST(BakeSavedInstances_HiddenComponentsAreLeftOut) {
    SavedFixture fixture;
    REQUIRE(fixture.ready);
    const uint32 ids[] = {1};
    REQUIRE(AddTrees(fixture.saved.AddGroup(OakType, Materials.red), ids));
    const LightBakeKey key = fixture.saved.KeyOf(OakType);
    const auto count = [&]() noexcept {
        BakeExtractResult result;
        CHECK(fixture.Extract(result).IsOk());
        return InstanceCount(result, key);
    };
    CHECK(count() == 1);
    REQUIRE(fixture.Edit<SphereComponent>(
        fixture.saved.source.owner,
        [](SphereComponent& value) noexcept { value.SetVisibility(false); }));
    CHECK(count() == 0);
    REQUIRE(fixture.Edit<SphereComponent>(
        fixture.saved.source.owner,
        [](SphereComponent& value) noexcept { value.SetVisibility(true); }));
    REQUIRE(fixture.Edit<Actor>(fixture.saved.actor, [](Actor& actor) noexcept {
        return actor.SetActorHiddenInGame(true);
    }));
    CHECK(count() == 0);
}

// 저장하지 않는 Actor의 컴포넌트는 소스에 묻지 않는다.
TEST(BakeSavedInstances_TransientActorsAreLeftOut) {
    Fixture fixture;
    REQUIRE((fixture.ready && fixture.Build()));
    TestSavedInstances saved(fixture);
    REQUIRE((saved.ready && saved.Spawn(fixture.scene.level, CellLocation, true)));
    const uint32 ids[] = {1};
    REQUIRE(AddTrees(saved.AddGroup(OakType, Materials.red), ids));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.scene.instances.Size() == CornellInstances);
    CHECK(saved.source.reads == 0);
}

// 묶음의 순서를 바꿔도 장면의 byte가 같다.
TEST(BakeSavedInstances_GroupOrderDoesNotMatter) {
    SavedFixture forward;
    SavedFixture backward;
    REQUIRE((forward.ready && backward.ready));
    const uint32 oaks[] = {1, 3};
    const uint32 pines[] = {0, 2};
    REQUIRE(AddTrees(forward.saved.AddGroup(OakType, Materials.red), oaks));
    REQUIRE(AddTrees(forward.saved.AddGroup(PineType, Materials.green), pines));
    REQUIRE(AddTrees(backward.saved.AddGroup(PineType, Materials.green), pines));
    REQUIRE(AddTrees(backward.saved.AddGroup(OakType, Materials.red), oaks));
    BakeExtractResult one;
    BakeExtractResult other;
    REQUIRE((forward.Extract(one).IsOk() && backward.Extract(other).IsOk()));
    CHECK(SameScene(one, other));
}

// 가운데 하나를 지워도 나머지의 번호와 키가 그대로다. 정체가 같은 묶음은 저장된 순서로 갈리고,
// 앞 조각의 메시가 비어도 뒤 조각의 키는 그대로다.
TEST(BakeSavedInstances_IdentitySurvivesEdits) {
    SavedFixture fixture;
    REQUIRE(fixture.ready);
    const uint32 all[] = {1, 2, 3};
    const uint32 rest[] = {1, 3};
    REQUIRE(AddTrees(fixture.saved.AddGroup(OakType, Materials.red), all));
    REQUIRE(AddTrees(fixture.saved.AddGroup(OakType, Materials.red), all));
    REQUIRE(AddTrees(fixture.saved.AddGroup(OakType, Materials.green, 1), all));
    const LightBakeKey first = fixture.saved.KeyOf(OakType);
    const LightBakeKey second = fixture.saved.KeyOf(OakType, 0, 1);
    const LightBakeKey part = fixture.saved.KeyOf(OakType, 1);
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK((InstanceCount(result, first) == 3 && InstanceCount(result, second) == 3 &&
           InstanceCount(result, part) == 3));

    TestSavedGroup& edited = fixture.saved.source.groups[0];
    edited.ids.Clear();
    edited.transforms.Clear();
    REQUIRE(AddTrees(&edited, rest));
    BakeExtractResult after;
    REQUIRE(fixture.Extract(after).IsOk());
    CHECK((FindTree(after, first, 1) != nullptr && FindTree(after, first, 2) == nullptr &&
           FindTree(after, first, 3) != nullptr));
    CHECK(InstanceCount(after, second) == 3);

    edited.group.mesh = AssetId{};
    BakeExtractResult skipped;
    REQUIRE(fixture.Extract(skipped).IsOk());
    CHECK((InstanceCount(skipped, first) == 0 && InstanceCount(skipped, second) == 3 &&
           InstanceCount(skipped, part) == 3));
}

// 한 일이 읽는 수보다 많은 묶음도 빠짐없이 이어진다.
TEST(BakeSavedInstances_LongGroupsAreReadInChunks) {
    constexpr uint32 Count = 9000;
    SavedFixture fixture;
    REQUIRE(fixture.ready);
    TestSavedGroup* group = fixture.saved.AddGroup(OakType, Materials.red);
    REQUIRE(group != nullptr);
    for (uint32 index = 0; index < Count; ++index) {
        // 번호는 이어지지 않는다.
        REQUIRE(group->Add(index * 2 + 1, Vec3d(0.01 * index, 0.0, 0.0), 1.0));
    }

    BakeExtractResult result;
    REQUIRE(ExtractBakeScene(fixture.GetWorld(), fixture.Options(), result).IsOk());
    CHECK(fixture.saved.source.reads > 1);
    const LightBakeKey key = fixture.saved.KeyOf(OakType);
    uint32 found = 0;
    for (const BakeInstance& instance : result.scene.instances) {
        if (!(instance.key == key)) {
            continue;
        }

        const double x = CellLocation.x + 0.01 * found - result.scene.origin.x;
        CHECK(instance.subIndex == found * 2 + 1);
        CHECK(Near(instance.localToWorld.translation.x, static_cast<float>(x)));
        ++found;
    }

    CHECK(found == Count);
}

// 번호가 커지지 않거나 수가 다른 자료는 CorruptData다.
TEST(BakeSavedInstances_BadDataIsRefused) {
    SavedFixture fixture;
    REQUIRE(fixture.ready);
    const uint32 repeated[] = {2, 2};
    TestSavedGroup* group = fixture.saved.AddGroup(OakType, Materials.red);
    REQUIRE(AddTrees(group, repeated));
    BakeExtractResult result;
    auto extracted = fixture.Extract(result);
    CHECK((!extracted && extracted.Error() == ErrorCode::CorruptData));

    group->ids[1] = 3;
    REQUIRE(group->ids.TryPushBack(4));
    group->transforms.Clear();
    REQUIRE(group->transforms.TryResize(4));
    extracted = fixture.Extract(result);
    CHECK((!extracted && extracted.Error() == ErrorCode::CorruptData));
}

// 빛을 가리는 조건이다. 하나라도 어긋나면 굽기에 들지 않고 인스턴스를 읽지도 않는다.
TEST(BakeSavedInstances_OnlyLastingShadowsOcclude) {
    SavedFixture fixture;
    REQUIRE(fixture.ready);
    const uint32 ids[] = {1};
    REQUIRE(AddTrees(fixture.saved.AddGroup(OakType, Materials.red), ids));
    const LightBakeKey key = fixture.saved.KeyOf(OakType);
    void (*const cases[])(SavedInstanceGroup&) = {
        [](SavedInstanceGroup& group) { group.mobility = ComponentMobility::Movable; },
        [](SavedInstanceGroup& group) { group.mobility = ComponentMobility::Stationary; },
        [](SavedInstanceGroup& group) { group.castShadow = false; },
        [](SavedInstanceGroup& group) { group.castStaticShadow = false; },
        [](SavedInstanceGroup& group) { group.followsDensityScale = true; },
        [](SavedInstanceGroup& group) { group.discardedOnLoad = true; },
    };
    for (const auto change : cases) {
        SavedInstanceGroup& group = fixture.saved.source.groups[0].group;
        group.mobility = ComponentMobility::Static;
        group.castShadow = true;
        group.castStaticShadow = true;
        group.followsDensityScale = false;
        group.discardedOnLoad = false;
        change(group);
        fixture.saved.source.reads = 0;
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(InstanceCount(result, key) == 0);
        CHECK(fixture.saved.source.reads == 0);
    }
}

// 빛을 가리는 조각마다 구운 항목 하나를 첫 인스턴스가 낸다(14.8.12절). 조각의 둘째 변환과, 구울 때
// 가리지 않는 묶음은 내지 않는다.
TEST(BakeSavedInstances_OneEntryForEachPart) {
    SavedFixture fixture;
    REQUIRE(fixture.ready);
    const uint32 ids[] = {3, 5, 8};
    REQUIRE(AddTrees(fixture.saved.AddGroup(OakType, Materials.red), ids));
    TestSavedGroup* again = fixture.saved.AddGroup(OakType, Materials.red);
    REQUIRE(AddTrees(again, ids));
    again->group.partInstance = 1;
    again->group.duplicate = 0;
    REQUIRE(AddTrees(fixture.saved.AddGroup(OakType, Materials.green, 2), ids));
    TestSavedGroup* movable = fixture.saved.AddGroup(PineType, Materials.red);
    REQUIRE(AddTrees(movable, ids));
    movable->group.mobility = ComponentMobility::Movable;
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(result.instanceFingerprints.Size() == result.scene.instances.Size());

    const LightBakeKey trunk = fixture.saved.KeyOf(OakType);
    const LightBakeKey leaf = fixture.saved.KeyOf(OakType, 2);
    uint32 entries = 0;
    for (usize index = 0; index < result.scene.instances.Size(); ++index) {
        const BakeInstance& instance = result.scene.instances[index];
        if (result.instanceFingerprints[index] == 0 || instance.allocation != BakeNoAllocation) {
            continue;
        }

        ++entries;
        CHECK((instance.key == trunk || instance.key == leaf));
        CHECK((instance.subIndex == ids[0] && instance.lod == 0));
    }

    CHECK(entries == 2);

    // 하나를 옮기면 그 묶음의 항목만 달라진다.
    const auto printOf = [](const BakeExtractResult& from, const LightBakeKey& key) noexcept {
        const BakeInstance* instance = FindInstance(from, key);
        CHECK(instance != nullptr);
        return instance != nullptr ? from.instanceFingerprints[NumberOf(from, *instance)]
                                   : uint64{0};
    };
    fixture.saved.source.groups[0].transforms[2].translation.x += 1.0;
    ++fixture.saved.source.revision;
    BakeExtractResult moved;
    REQUIRE(fixture.Extract(moved).IsOk());
    CHECK(printOf(moved, trunk) != printOf(result, trunk));
    CHECK(printOf(moved, leaf) == printOf(result, leaf));
}

// 정점 색만 읽는 재질은 묶음이 달라도 표면 하나를 나눠 쓰고 진단이 없다. 자리를 읽는 재질은 IGN047
// 하나다. 저장되는 물체는 자기 표면을 쓴다.
TEST(BakeSavedInstances_ShareOneSurface) {
    struct Case {
        const char* node;
        const char* pin;
        usize reports;
    };

    constexpr Case Cases[] = {{"Material.VertexColor", "Result", 0},
                              {"Material.WorldPosition", "XYZ", 1},
                              {"Material.PerInstanceRandom", "Result", 1}};
    for (const Case& test : Cases) {
        SavedFixture fixture;
        REQUIRE(fixture.ready);
        const AssetId material{Guid{0x5341564d41540000ull, 1}};
        REQUIRE(MakeReadingMaterial(fixture, material, "/Game/Ignis/M_Tree", test.node, test.pin));
        const uint32 oaks[] = {1, 2};
        const uint32 pines[] = {3};
        REQUIRE(AddTrees(fixture.saved.AddGroup(OakType, material), oaks));
        REQUIRE(AddTrees(fixture.saved.AddGroup(PineType, material), pines));
        // 재질이 다르면 다른 표면이다.
        REQUIRE(AddTrees(fixture.saved.AddGroup(PineType, Materials.red, 1), pines));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(CountCode(result, IgnisDiagnosticCode::SharedInstanceSurface) == test.reports);

        const BakeInstance* trees[] = {
            FindTree(result, fixture.saved.KeyOf(OakType), 1),
            FindTree(result, fixture.saved.KeyOf(OakType), 2),
            FindTree(result, fixture.saved.KeyOf(PineType), 3),
        };
        uint32 owner = BakeOwnSurface;
        for (const BakeInstance* tree : trees) {
            REQUIRE(tree != nullptr);
            owner = math::Min(owner, NumberOf(result, *tree));
        }

        for (const BakeInstance* tree : trees) {
            CHECK(tree->surfaceInstance ==
                  (NumberOf(result, *tree) == owner ? BakeOwnSurface : owner));
        }

        const BakeInstance* red = FindTree(result, fixture.saved.KeyOf(PineType, 1), 3);
        REQUIRE(red != nullptr);
        CHECK(red->surfaceInstance == BakeOwnSurface);
        const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
        REQUIRE(floor != nullptr);
        CHECK(floor->surfaceInstance == BakeOwnSurface);
    }
}

// 목록을 얻은 뒤 자료가 바뀌거나 컴포넌트를 지우면 NotReady이고, 어느 항목 앞에서 바뀌어도 반쪽
// 장면이 나오지 않는다.
TEST(BakeSavedInstances_EditsBetweenListAndRead) {
    SavedFixture fixture;
    REQUIRE(fixture.ready);
    const uint32 ids[] = {1, 2};
    REQUIRE(AddTrees(fixture.saved.AddGroup(OakType, Materials.red), ids));
    BakeExtractResult whole;
    REQUIRE(fixture.Extract(whole).IsOk());
    uint32 torn = 0;
    bool isDone = false;
    for (usize editAt = 0; !isDone; ++editAt) {
        isDone = true;
        BakeExtractResult result;
        const auto extracted =
            ExtractInBackground(fixture.GetWorld(), fixture.Options(), result,
                                BeforeExtractItem::CreateLambda([&](usize item, auto&) noexcept {
                                    if (item == editAt) {
                                        isDone = false;
                                        ++fixture.saved.source.revision;
                                    }
                                }));
        if (extracted) {
            CHECK(SameExtraction(whole, result));
        } else {
            ++torn;
            CHECK(extracted.Error() == ErrorCode::NotReady);
        }
    }

    CHECK(torn > 0);
}

// 묶음의 값을 얻으려고 본 에셋을 고치면 간직한 추출이 그것을 알아챈다.
TEST(BakeSavedInstances_DependenciesAreWatched) {
    SavedFixture fixture;
    REQUIRE(fixture.ready);
    const uint32 ids[] = {1};
    REQUIRE(AddTrees(fixture.saved.AddGroup(OakType, Materials.red), ids));
    const AssetId type{Guid{0x5341564d41540000ull, 2}};
    REQUIRE(MakeReadingMaterial(fixture, type, "/Game/Ignis/M_Type", "Material.VertexColor"));
    REQUIRE(fixture.saved.source.dependencies.TryPushBack(type));
    BakeExtractCache cache;
    BakeExtractOptions options = fixture.Options();
    options.cache = &cache;
    BakeExtractResult result;
    REQUIRE(ExtractBakeScene(fixture.GetWorld(), options, result).IsOk());
    CHECK(!cache.stamps.FindChange(fixture.set, NumericLimits<uint32>::Max()));
    REQUIRE(fixture.set.MarkDirty(type));
    CHECK(cache.stamps.FindChange(fixture.set, NumericLimits<uint32>::Max()));
}

// 빛을 가리지 않는 묶음은 찍은 하늘에만 보인다. Static sky light의 하늘은 Static 묶음만 본다.
TEST(BakeSavedInstances_SkySeesWhatIsNotBaked) {
    constexpr LinearColor Glow(0.0f, 5.0f, 0.0f);
    const AssetId material{Guid{0x5341564d41540000ull, 3}};
    constexpr ComponentMobility Skies[] = {ComponentMobility::Static,
                                           ComponentMobility::Stationary};
    constexpr ComponentMobility Trees[] = {ComponentMobility::Static, ComponentMobility::Movable};
    for (const ComponentMobility sky : Skies) {
        for (const ComponentMobility tree : Trees) {
            SkyFixture fixture(sky);
            REQUIRE(fixture.ready);
            TestSavedInstances saved(fixture);
            REQUIRE((saved.ready && saved.Spawn(fixture.scene.level)));
            REQUIRE(MakeSkyMaterial(fixture, material, "/Game/Ignis/M_Glow", LinearColor::Black(),
                                    Glow));
            // 하늘 전용 메시가 앞에 있어도 번호가 맞는지 보려고 저장되는 벽도 둔다.
            REQUIRE(!fixture
                         .AddBox(Vec3d(0.0, 0.0, -FarDistance), Vec3d(10.0, 10.0, 10.0),
                                 Materials.white)
                         .IsNull());
            TestSavedGroup* group = saved.AddGroup(OakType, material);
            REQUIRE((group != nullptr &&
                     group->Add(7, Vec3d(FarDistance + FarSize * 0.5, 0.0, 0.0), FarSize)));
            group->group.mobility = tree;
            group->group.castStaticShadow = false;
            BakeExtractResult result;
            REQUIRE(fixture.Extract(result).IsOk());
            CHECK(InstanceCount(result, saved.KeyOf(OakType)) == 0);
            const BakeSky* captured = CapturedSky(result);
            REQUIRE(captured != nullptr);
            const bool isSeen =
                sky == ComponentMobility::Stationary || tree == ComponentMobility::Static;
            CHECK((SkyValue(*captured, Vec3d::UnitX()).y > 1.0) == isSeen);

            group->group.visibleInReflectionCaptures = false;
            BakeExtractResult hidden;
            REQUIRE(fixture.Extract(hidden).IsOk());
            CHECK((CapturedSky(hidden) == nullptr ||
                   SkyValue(*CapturedSky(hidden), Vec3d::UnitX()).y < 1.0));
        }
    }
}

// 바닥 위 나무 하나가 구운 라이트맵에 그늘을 남긴다. 소스를 빼면 없다.
TEST(BakeSavedInstances_ShadowIsBaked) {
    struct Tree {
        UniquePtr<TestSavedInstances> saved;
        bool isPlanted = false;
    };

    const auto floorLight = [](bool isPlanted) noexcept {
        CornellBoxBake bake;
        Tree tree;
        tree.isPlanted = isPlanted;
        CornellBakeDesc desc;
        desc.samples = 8;
        desc.decorateContext = &tree;
        desc.decorate = [](Fixture& fixture, void* context) noexcept {
            Tree& target = *static_cast<Tree*>(context);
            auto made = UniquePtr<TestSavedInstances>::TryMake(fixture.env.allocator, fixture);
            if (!made) {
                return false;
            }

            target.saved = Move(made.Value());
            TestSavedInstances& saved = *target.saved;
            if (!saved.ready || !saved.Spawn(fixture.scene.level)) {
                return false;
            }

            TestSavedGroup* group = saved.AddGroup(OakType, Materials.white);
            // 빛 바로 아래에 넓게 둔다.
            return !target.isPlanted ||
                   (group != nullptr && group->Add(1, Vec3d(0.0, 0.0, 150.0), 180.0));
        };
        float sum = 0.0f;
        uint32 count = 0;
        const bool isBaked =
            bake.Prepare(desc) && bake.Run() &&
            bake.ForEachVisibleTexel([&](CornellPart part, Span<const ignis::BakeTexelPoint>,
                                         const Vec3& irradiance) noexcept {
                if (part == CornellPart::Floor) {
                    sum += irradiance.y;
                    ++count;
                }
            });
        CHECK(isBaked);
        return count > 0 ? sum / static_cast<float>(count) : 0.0f;
    };
    const float lit = floorLight(false);
    const float shaded = floorLight(true);
    printf("  floor %.4f, under the tree %.4f\n", static_cast<double>(lit),
           static_cast<double>(shaded));
    CHECK((lit > 0.0f && shaded < lit * 0.8f));
}

} // namespace bake_saved_instance_tests
