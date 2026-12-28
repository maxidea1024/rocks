#include "LevelCellCookTestSupport.h"
#include "LevelEmbedTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetCooker/CookConfig.h>
#include <AssetCooker/CookTargets.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <Core/Math/MathUtility.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <TargetProfiles/TargetProfile.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <math.h>

// 스트리밍 레벨에 굽는 안쪽 레벨의 색인 태그, 쿠킹 대상, 쿠킹 키 시험이다(Docs/Design/
// WorldStreaming 3.8절 7·WS7b): 저장이 Embedded 인스턴스의 레벨만 태그로 적고, 사본 저장이 필드를
// 되돌리고, 복제가 묶음 레벨을 사본 id로 바꾸고, 레벨이 비스트리밍이어도 안쪽 레벨을 쿠킹 대상으로
// 따라가고, 스트리밍 레벨의 키만 안쪽 레벨(중첩 포함)의 내용·타입·쿠커 입력을 보고, 고리에서
// 끝나고, 없는 레벨은 NotFound다.
namespace rocks::level_embedded_level_tests_file {

using namespace level_cell_cook_test;
using namespace level_embed_test;
using namespace level_streaming_test;
using world_fixture::CookedPayloadComponent;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::TunableActor;

namespace {

constexpr uint64 OtherId = 5703;
constexpr uint64 MainCopyId = 5704;
constexpr uint64 InnerCopyId = 5705;
constexpr int32 TunedLevel = 5;
constexpr double TransformTolerance = 1.0e-6;

// asset의 굽는 레벨 행 가운데 target을 가리키는 수다.
usize CountRows(const LevelAsset& asset, uint64 target) noexcept {
    usize count = 0;
    for (const LevelInstanceRow& row : asset.embeddedLevels) {
        count += row.level == FixedId(target) ? 1 : 0;
    }

    return count;
}

// 행이 entity 순이고 겹치지 않는지다.
bool RowsOrdered(const LevelAsset& asset) noexcept {
    for (usize index = 1; index < asset.embeddedLevels.Size(); ++index) {
        if (!GuidLess(asset.embeddedLevels[index - 1].entity, asset.embeddedLevels[index].entity)) {
            return false;
        }
    }

    return true;
}

bool NearVector(const Vec3d& left, const Vec3d& right) noexcept {
    return fabs(left.x - right.x) <= TransformTolerance &&
           fabs(left.y - right.y) <= TransformTolerance &&
           fabs(left.z - right.z) <= TransformTolerance;
}

bool NearTransform(const Transform& left, const Transform& right) noexcept {
    return NearVector(left.translation, right.translation) && NearVector(left.scale, right.scale) &&
           left.rotation.Equals(right.rotation, TransformTolerance);
}

// Main의 entity 행이다(없으면 null).
const LevelInstanceRow* EmbeddedRow(DescriptorScene& scene, const Guid& entity) noexcept {
    const LevelAsset* asset = scene.Asset();
    if (asset != nullptr) {
        for (const LevelInstanceRow& row : asset->embeddedLevels) {
            if (row.entity == entity) {
                return &row;
            }
        }
    }

    return nullptr;
}

usize CountTags(DescriptorScene& scene, uint64 id, StringView key) noexcept {
    auto entry = scene.project.index.FindById(FixedId(id));
    usize count = 0;
    if (entry) {
        for (const PackageTag& tag : entry.Value()->tags) {
            count += tag.key.View() == key ? 1 : 0;
        }
    }

    return count;
}

// id 레벨의 색인 항목에 target을 굽는다는 태그가 있는지다.
bool TagsEmbedded(DescriptorScene& scene, uint64 id, uint64 target) noexcept {
    auto entry = scene.project.index.FindById(FixedId(id));
    auto text = TryFormat(scene.env.allocator, "{}", FixedId(target));
    if (!entry || !text) {
        return false;
    }

    for (const PackageTag& tag : entry.Value()->tags) {
        if (tag.key.View() == LevelEmbeddedLevelTagKey && tag.value.View() == text.Value().View()) {
            return true;
        }
    }

    return false;
}

// Main의 쿠킹 키를 유도한다.
Result<ContentHash> DeriveMain(DescriptorScene& scene,
                               const LevelCookProcessor& processor) noexcept {
    auto entry = scene.project.index.FindById(FixedId(MainId));
    if (!entry) {
        return Result<ContentHash>::Failure(entry.Error());
    }

    NuggetKeyWriter writer;
    auto wrote = processor.WriteDerivedKey(writer, *entry.Value(), scene.project.index);
    return wrote ? writer.Finish() : Result<ContentHash>::Failure(wrote.Error());
}

// 등록한 레벨 쿠킹 처리기다.
struct KeyRig {
    explicit KeyRig(AssetEnv& env) noexcept
        : processor(env.allocator), table(env.allocator, env.types, fallback) {
        ready = RegisterLevelCookProcessor(&processor, table).IsOk();
    }

    LevelCookProcessor processor;
    DefaultCookProcessor fallback;
    CookProcessorTable table;
    bool ready = false;
};

// 키를 쓴 레벨을 기록하는 componentData 쿠커다.
class RecordingKeyCooker final : public LevelComponentDataCooker {
public:
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry& level,
                               const AssetIndex&) const noexcept override {
        writer.WriteU32(1);
        main += level.id == FixedId(MainId) ? 1 : 0;
        inner += level.id == FixedId(InnerId) ? 1 : 0;
        nested += level.id == FixedId(NestedId) ? 1 : 0;
        return Result<void>::Success();
    }

    // 굽는 레벨의 의존을 읽는 쿠커를 흉내 낸다(값은 revision).
    Result<void> WriteEmbeddedLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry& embedded,
                                       const AssetIndex&) const noexcept override {
        writer.WriteU32(revision);
        embeddedMain += embedded.id == FixedId(MainId) ? 1 : 0;
        ++embeddedCalls;
        return Result<void>::Success();
    }

    Result<void> WriteComponentKey(NuggetKeyWriter&,
                                   const LevelComponentCookInput&) const noexcept override {
        return Result<void>::Success();
    }

    Result<void> CookComponent(CookContext&, const LevelComponentCookInput&,
                               Array<uint8>&) const noexcept override {
        return Result<void>::Success();
    }

    uint32 revision = 1;
    mutable uint32 embeddedCalls = 0;
    mutable uint32 embeddedMain = 0;
    mutable uint32 main = 0;
    mutable uint32 inner = 0;
    mutable uint32 nested = 0;
};

// 배치 쿠커도 같은 레벨들로 키를 쓰는지 본다.
class RecordingPlacementCooker final : public LevelPlacementCooker {
public:
    Result<void> WritePlacementKey(NuggetKeyWriter& writer, const AssetIndexEntry&,
                                   const AssetIndex&) const noexcept override {
        writer.WriteU32(1);
        ++calls;
        return Result<void>::Success();
    }

    Result<void> CookPlacement(CookContext&, InstancedStruct<>&) const noexcept override {
        return Result<void>::Success();
    }

    mutable uint32 calls = 0;
};

// SaveActor를 Sparks 클래스인 양 다룬다(값은 revision).
class SaveActorClassKeys final : public ScriptClassCookSource {
public:
    Result<bool> WriteClassKey(NuggetKeyWriter& writer, TypeId type) const noexcept override {
        if (!(type == GeneratedType<SaveActor>::Id())) {
            return Result<bool>::Success(false);
        }

        writer.WriteU32(revision);
        return Result<bool>::Success(true);
    }

    Result<void> AppendClassAssets(TypeId, Array<AssetId>&) const noexcept override {
        return Result<void>::Success();
    }

    uint32 revision = 1;
};

// Main에서 시작한 쿠킹 대상에 id가 있는지다.
struct MainTargets {
    explicit MainTargets(DescriptorScene& scene) noexcept : targets(scene.env.allocator) {
        CookSettings settings(scene.env.allocator);
        EngineContentSettings engineContent(scene.env.allocator);
        String map(scene.env.allocator);
        TargetProfile profile(scene.env.allocator);
        KeyRig rig(scene.env);
        if (!rig.ready || !map.TryAssign("/Game/Maps/Main") ||
            !settings.alwaysCook.TryPushBack(Move(map)) || !profile.id.TryAssign("Windows")) {
            return;
        }

        settings.cookSoftReferences = false;
        CookTargetRequest request;
        request.index = &scene.project.index;
        request.types = &scene.env.types;
        request.settings = &settings;
        request.engineContent = &engineContent;
        request.processors = &rig.table;
        request.profile = &profile;
        ready = ComputeCookTargets(scene.env.allocator, request, targets).IsOk() &&
                !targets.HasErrors();
    }

    bool Has(uint64 id) const noexcept {
        for (const CookTarget& target : targets.targets) {
            if (target.id == FixedId(id)) {
                return true;
            }
        }

        return false;
    }

    CookTargetSet targets;
    bool ready = false;
};

// 묶음 복제의 원본 찾기·bulk 읽기다(열린 패키지).
Result<ObjectHandle> FindOriginal(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

Result<Span<const uint8>> ReadOriginalBulk(void* user, AssetId original,
                                           const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

} // namespace

// 저장: Embedded 인스턴스마다 행 하나(entity 순), 그 레벨마다 태그 하나(같은 레벨 둘은 하나)이고,
// Standalone과 빈 참조는 없다. Level.Streaming은 스트리밍을 켠 레벨에만 있고, 굽는 레벨 태그는 끈
// 레벨에도 있다. 모두 Standalone으로 바꾸면 태그가 사라진다.
TEST(LevelEmbedded_SaveWritesTags) {
    DescriptorScene scene("level-embedded-tags");
    REQUIRE(scene.ready);
    REQUIRE(!NewInner(scene, InnerId, "/Game/Maps/Inner").level.IsNull() &&
            !NewInner(scene, NestedId, "/Game/Maps/Nested").level.IsNull() &&
            !NewInner(scene, OtherId, "/Game/Maps/Other").level.IsNull());
    REQUIRE(Embed(scene, scene.level, NestedId) && Embed(scene, scene.level, InnerId) &&
            Embed(scene, scene.level, NestedId) && Embed(scene, scene.level, 0) &&
            PlaceInstance(scene, scene.level, OtherId, LevelInstanceRuntimeBehavior::Standalone));
    REQUIRE(scene.Save());
    const LevelAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr && asset->embeddedLevels.Size() == 3);
    CHECK(RowsOrdered(*asset));
    CHECK(CountRows(*asset, NestedId) == 2 && CountRows(*asset, InnerId) == 1);
    CHECK(CountTags(scene, MainId, LevelEmbeddedLevelTagKey) == 2);
    CHECK(TagsEmbedded(scene, MainId, InnerId) && TagsEmbedded(scene, MainId, NestedId));
    CHECK(!TagsEmbedded(scene, MainId, OtherId));
    CHECK(CountTags(scene, MainId, LevelStreamingTagKey) == 0);

    REQUIRE(EnableStreaming(scene));
    REQUIRE(scene.Save());
    CHECK(CountTags(scene, MainId, LevelStreamingTagKey) == 1);
    CHECK(CountTags(scene, MainId, LevelEmbeddedLevelTagKey) == 2);

    Array<ObjectHandle> actors(scene.env.allocator);
    REQUIRE(Done(scene.world->With<Level>(scene.level, [&](Level& level) noexcept {
        return actors.TryAppend(level.Actors()).IsOk();
    })));
    for (const ObjectHandle actor : actors) {
        // LevelInstanceActor가 아닌 Actor(WorldSettings)는 빌리지 못한다.
        (void)scene.world->With<LevelInstanceActor>(actor, [](LevelInstanceActor& value) noexcept {
            value.runtimeBehavior = LevelInstanceRuntimeBehavior::Standalone;
        });
    }

    REQUIRE(scene.Save());
    CHECK(CountTags(scene, MainId, LevelEmbeddedLevelTagKey) == 0);
    CHECK(CountTags(scene, MainId, LevelStreamingTagKey) == 1);
}

// 자리: 행의 Transform은 root의 레벨 좌표 값이다. 다른 Actor에 붙은 인스턴스는 부모를 곱한 값이고
// (본문의 상대 Transform과 다르다), 옮겨 편입한 레벨에서는 레벨 Transform을 뺀 값이다.
TEST(LevelEmbedded_SavesLevelSpaceTransform) {
    DescriptorScene scene("level-embedded-transform");
    REQUIRE(scene.ready);
    REQUIRE(!NewInner(scene, InnerId, "/Game/Maps/Inner").level.IsNull());
    const Quatd yaw = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>);
    Transform free;
    free.translation = Vec3d(InstanceX, 20.0, -5.0);
    free.rotation = yaw;
    free.scale = Vec3d(1.0, 2.0, 3.0);
    const ObjectHandle alone = EmbedAt(scene, scene.level, InnerId, free);
    REQUIRE(!alone.IsNull());

    // 부모 (100, 0, 0)·yaw 90도·2배 아래의 (10, 0, 0)은 (100, 20, 0)이다.
    const ObjectHandle parent = scene.Spawn<Actor>();
    const ObjectHandle parentRoot =
        scene.AddScene<SaveComponent>(parent, Vec3d(100.0, 0.0, 0.0), true);
    REQUIRE(!parentRoot.IsNull());
    REQUIRE(Done(scene.world->With<SceneComponent>(parentRoot, [&](SceneComponent& root) noexcept {
        return root.SetRelativeRotation(yaw).IsOk() &&
               root.SetRelativeScale(Vec3d(2.0, 2.0, 2.0)).IsOk();
    })));
    Transform local;
    local.translation = Vec3d(10.0, 0.0, 0.0);
    const ObjectHandle held = EmbedAt(scene, scene.level, InnerId, local);
    REQUIRE(!held.IsNull());
    REQUIRE(Done(
        scene.world->With<SceneComponent>(RootOf(scene, held), [&](SceneComponent& root) noexcept {
            return root.AttachTo(parentRoot).IsOk();
        })));
    REQUIRE(scene.Save());
    const LevelInstanceRow* aloneRow = EmbeddedRow(scene, scene.world->GetEntityId(alone));
    const LevelInstanceRow* heldRow = EmbeddedRow(scene, scene.world->GetEntityId(held));
    REQUIRE(aloneRow != nullptr && heldRow != nullptr);
    CHECK(NearTransform(aloneRow->transform, free));
    Transform placed;
    placed.translation = Vec3d(100.0, 20.0, 0.0);
    placed.rotation = yaw;
    placed.scale = Vec3d(2.0, 2.0, 2.0);
    CHECK(NearTransform(heldRow->transform, placed));
}

TEST(LevelEmbedded_SavesTransformOfMovedLevel) {
    DescriptorScene scene("level-embedded-moved");
    REQUIRE(scene.ready);
    REQUIRE(!NewInner(scene, InnerId, "/Game/Maps/Inner").level.IsNull());
    const Quatd yaw = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>);
    Transform moved;
    moved.translation = Vec3d(1000.0, 0.0, 0.0);
    moved.rotation = yaw;
    REQUIRE(AdoptMovedMain(scene, moved));
    // World (1000, 50, 0)·yaw 90도는 레벨 (50, 0, 0)·회전 없음이다.
    Transform world;
    world.translation = Vec3d(1000.0, 50.0, 0.0);
    world.rotation = yaw;
    const ObjectHandle actor = EmbedAt(scene, scene.level, InnerId, world);
    REQUIRE(!actor.IsNull());
    REQUIRE(scene.Save());
    const LevelInstanceRow* row = EmbeddedRow(scene, scene.world->GetEntityId(actor));
    REQUIRE(row != nullptr);
    Transform expected;
    expected.translation = Vec3d(50.0, 0.0, 0.0);
    CHECK(NearTransform(row->transform, expected));
}

// 사본 저장은 열린 패키지의 굽는 레벨 목록을 되돌린다.
TEST(LevelEmbedded_SaveCopyRestoresField) {
    DescriptorScene scene("level-embedded-copy");
    REQUIRE(scene.ready);
    REQUIRE(!NewInner(scene, InnerId, "/Game/Maps/Inner").level.IsNull());
    REQUIRE(scene.Save());
    REQUIRE(Embed(scene, scene.level, InnerId));
    String copyPath(scene.env.allocator);
    REQUIRE(copyPath.TryAssign(scene.project.layout.SavedDirectory()) &&
            copyPath.TryAppend("/Autosaves/Game/Maps/Main.rasset"));
    REQUIRE(SaveLevelCopy(scene.env.allocator, scene.set, *scene.world, scene.level,
                          FixedId(MainId), copyPath.View()));
    const LevelAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr);
    CHECK(asset->embeddedLevels.IsEmpty());

    EditorPackageSet other(scene.env.allocator, SaveConfig(scene.env, scene.project, scene.hooks));
    REQUIRE(other.Initialize());
    auto mainPath = ParseLogicalPath(scene.env.allocator, "/Game/Maps/Main");
    REQUIRE(mainPath);
    const PackageFingerprint original = scene.set.Find(FixedId(MainId))->fingerprint;
    REQUIRE(other.OpenFromCopy(FixedId(MainId), copyPath.View(), mainPath.Value(), &original));
    const LevelAsset* copied =
        Pointer<LevelAsset>(other.Registry(), RepresentativeOf(other, MainId));
    REQUIRE(copied != nullptr);
    CHECK(copied->embeddedLevels.Size() == 1 && CountRows(*copied, InnerId) == 1);
}

// 복제: 혼자 복제하면 안쪽 레벨 id가 그대로이고, 안쪽 레벨과 함께 복제하면 사본 id다. 원본은
// 그대로다. 사본을 열어 다시 저장해도 같은 값이다(본문의 참조와 목록이 같은 변환이다).
TEST(LevelEmbedded_DuplicateRemapsLevels) {
    DescriptorScene scene("level-embedded-duplicate");
    REQUIRE(scene.ready);
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull() && SaveInner(scene, inner));
    REQUIRE(Embed(scene, scene.level, InnerId));
    REQUIRE(scene.Save());
    auto alonePath = ParseLogicalPath(scene.env.allocator, "/Game/Maps/MainCopy");
    REQUIRE(alonePath);
    REQUIRE(scene.set.Duplicate(FixedId(MainId), alonePath.Value(), FixedId(OtherId), scene.lock));
    CHECK(TagsEmbedded(scene, OtherId, InnerId));

    Array<PackageAssetRemap> table(scene.env.allocator);
    REQUIRE(table.TryPushBack(PackageAssetRemap{FixedId(MainId), FixedId(MainCopyId)}) &&
            table.TryPushBack(PackageAssetRemap{FixedId(InnerId), FixedId(InnerCopyId)}));
    table.Sort([](const PackageAssetRemap& left, const PackageAssetRemap& right) noexcept {
        return GuidLess(left.from.value, right.from.value);
    });
    // 묶음이 문맥의 주소를 쥔다.
    const ObjectAccessContext setAccess = scene.set.Access();
    AssetDuplicateGroup group(scene.env.allocator, scene.set.Registry(), setAccess, scene.hooks,
                              table.View(), &FindOriginal, &scene.set, &ReadOriginalBulk);
    auto innerPath = ParseLogicalPath(scene.env.allocator, "/Game/Kit/Inner");
    auto mainPath = ParseLogicalPath(scene.env.allocator, "/Game/Kit/Main");
    REQUIRE(innerPath && mainPath);
    REQUIRE(scene.set.Duplicate(FixedId(InnerId), innerPath.Value(), FixedId(InnerCopyId),
                                table.View(), scene.lock, nullptr, nullptr, &group));
    REQUIRE(scene.set.Duplicate(FixedId(MainId), mainPath.Value(), FixedId(MainCopyId),
                                table.View(), scene.lock, nullptr, nullptr, &group));
    CHECK(TagsEmbedded(scene, MainCopyId, InnerCopyId));
    CHECK(!TagsEmbedded(scene, MainCopyId, InnerId));
    CHECK(TagsEmbedded(scene, MainId, InnerId));

    auto opened = OpenLevel(scene.env.allocator, scene.set, *scene.world, FixedId(MainCopyId),
                            nullptr, false);
    REQUIRE(opened);
    const LevelAsset* copy = scene.Asset(MainCopyId);
    REQUIRE(copy != nullptr && copy->embeddedLevels.Size() == 1);
    const LevelInstanceRow duplicated = copy->embeddedLevels[0];
    REQUIRE(SaveLevel(scene.env.allocator, scene.set, scene.lock, *scene.world,
                      opened.Value().level, FixedId(MainCopyId)));
    copy = scene.Asset(MainCopyId);
    REQUIRE(copy != nullptr && copy->embeddedLevels.Size() == 1);
    CHECK(copy->embeddedLevels[0].entity == duplicated.entity);
    CHECK(copy->embeddedLevels[0].level == duplicated.level);
    CHECK(NearTransform(copy->embeddedLevels[0].transform, duplicated.transform));
    const LevelAsset* original = scene.Asset();
    REQUIRE(original != nullptr && original->embeddedLevels.Size() == 1);
    CHECK(!(original->embeddedLevels[0].entity == duplicated.entity));
    CHECK(CountTags(scene, MainCopyId, LevelEmbeddedLevelTagKey) == 1);
    CHECK(TagsEmbedded(scene, MainCopyId, InnerCopyId));
}

// 쿠킹 대상: 굽는 레벨과 그 안쪽 레벨을 따라가 가장 안쪽 레벨의 Hard 에셋까지 든다
// (cookSoftReferences와 무관). 바깥 레벨이 스트리밍 레벨이 아니어도, 인스턴스가 Standalone이어도
// 같다(실행 때 따로 읽는다 — 3.10절).
TEST(LevelEmbedded_CookTargetsFollowEmbedded) {
    DescriptorScene scene("level-embedded-targets");
    REQUIRE(scene.ready);
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull());
    const ObjectHandle holder = SpawnIn<SaveActor>(scene, nested.level);
    REQUIRE(!holder.IsNull());
    REQUIRE(Done(scene.world->With<SaveActor>(holder, [](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(BaseId), "").IsOk();
    })));
    REQUIRE(SaveInner(scene, nested));
    REQUIRE(Embed(scene, inner.level, NestedId) && SaveInner(scene, inner));
    REQUIRE(PlaceInstance(scene, scene.level, InnerId, LevelInstanceRuntimeBehavior::Standalone));
    REQUIRE(scene.Save());
    {
        const MainTargets targets(scene);
        REQUIRE(targets.ready);
        CHECK(targets.Has(MainId) && targets.Has(InnerId) && targets.Has(NestedId) &&
              targets.Has(BaseId));
    }

    REQUIRE(Embed(scene, scene.level, InnerId));
    REQUIRE(scene.Save());
    {
        const MainTargets targets(scene);
        REQUIRE(targets.ready);
        CHECK(targets.Has(InnerId) && targets.Has(NestedId) && targets.Has(BaseId));
    }

    REQUIRE(EnableStreaming(scene));
    REQUIRE(scene.Save());
    const MainTargets targets(scene);
    REQUIRE(targets.ready);
    CHECK(targets.Has(InnerId) && targets.Has(NestedId) && targets.Has(BaseId));
}

// 간선 판정: 태그가 가리키는 Soft 대상만 Follow다. Hard와 다른 대상, 해석할 수 없는 값은 기본이다.
TEST(LevelEmbedded_ClassifiesDependency) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelCookProcessor processor(env.allocator);
    TargetProfile profile(env.allocator);
    AssetIndexEntry entry(env.allocator);
    const PackageDependencyEntry soft{FixedId(InnerId), PackageDependencyKind::Soft};
    const PackageDependencyEntry hard{FixedId(InnerId), PackageDependencyKind::Hard};
    const PackageDependencyEntry other{FixedId(OtherId), PackageDependencyKind::Soft};
    CHECK(processor.ClassifyCookDependency(entry, profile, soft) == CookDependencyRule::Default);
    auto text = TryFormat(env.allocator, "{}", FixedId(InnerId));
    REQUIRE(text);
    const StringView values[] = {StringView("not-an-id"), text.Value().View()};
    for (const StringView value : values) {
        PackageTag tag(env.allocator);
        REQUIRE(tag.key.TryAssign(LevelEmbeddedLevelTagKey) && tag.value.TryAssign(value) &&
                entry.tags.TryPushBack(Move(tag)));
    }

    CHECK(processor.ClassifyCookDependency(entry, profile, soft) == CookDependencyRule::Follow);
    CHECK(processor.ClassifyCookDependency(entry, profile, hard) == CookDependencyRule::Default);
    CHECK(processor.ClassifyCookDependency(entry, profile, other) == CookDependencyRule::Default);
}

// 쿠킹 키: 스트리밍 레벨은 굽는 레벨과 중첩한 레벨, 따로 읽는 레벨의 저장마다 키가 바뀐다.
// 스트리밍을 켜지 않은 레벨의 키는 안쪽 레벨과 무관하다. 굽는 레벨이 색인에서 사라지면
// NotFound다(스트리밍 레벨만).
TEST(LevelEmbedded_KeyFollowsEmbeddedLevels) {
    DescriptorScene scene("level-embedded-key");
    REQUIRE(scene.ready);
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    const InnerLevel other = NewInner(scene, OtherId, "/Game/Maps/Other");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull() && !other.level.IsNull());
    REQUIRE(SaveInner(scene, nested) && Embed(scene, inner.level, NestedId) &&
            SaveInner(scene, inner));
    REQUIRE(Embed(scene, scene.level, InnerId) &&
            PlaceInstance(scene, scene.level, OtherId, LevelInstanceRuntimeBehavior::Standalone));
    REQUIRE(scene.Save());
    KeyRig rig(scene.env);
    REQUIRE(rig.ready);
    const auto plain = DeriveMain(scene, rig.processor);
    REQUIRE(plain);
    REQUIRE(!SpawnIn<SaveActor>(scene, inner.level).IsNull() && SaveInner(scene, inner));
    const auto plainAgain = DeriveMain(scene, rig.processor);
    REQUIRE(plainAgain);
    CHECK(plain.Value() == plainAgain.Value());

    REQUIRE(EnableStreaming(scene));
    REQUIRE(scene.Save());
    const auto first = DeriveMain(scene, rig.processor);
    const auto same = DeriveMain(scene, rig.processor);
    REQUIRE(first && same);
    CHECK(first.Value() == same.Value());

    REQUIRE(!SpawnIn<SaveActor>(scene, other.level).IsNull() && SaveInner(scene, other));
    const auto unrelated = DeriveMain(scene, rig.processor);
    REQUIRE(unrelated);
    // 따로 읽는 레벨의 크기가 바깥 행의 상자를 정한다.
    CHECK(unrelated.Value() != first.Value());

    REQUIRE(!SpawnIn<SaveActor>(scene, inner.level).IsNull() && SaveInner(scene, inner));
    const auto innerEdited = DeriveMain(scene, rig.processor);
    REQUIRE(innerEdited);
    CHECK(innerEdited.Value() != unrelated.Value());

    REQUIRE(!SpawnIn<SaveActor>(scene, nested.level).IsNull() && SaveInner(scene, nested));
    const auto nestedEdited = DeriveMain(scene, rig.processor);
    REQUIRE(nestedEdited);
    CHECK(nestedEdited.Value() != innerEdited.Value());

    scene.project.files.Remove("Maps/Nested.rasset");
    REQUIRE(scene.project.Rebuild());
    CHECK(DeriveMain(scene, rig.processor).Error() == ErrorCode::NotFound);
}

// 스트리밍을 켜지 않은 레벨은 안쪽 레벨이 색인에 없어도 키를 만든다(굽지 않는다).
// 따로 읽는 레벨이 다시 따로 읽는 레벨도 키에 든다. 색인에서 사라져도 실패하지 않고 키만 바뀐다.
TEST(LevelEmbedded_KeyFollowsStandaloneClosure) {
    DescriptorScene scene("level-standalone-key");
    REQUIRE(scene.ready);
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull());
    REQUIRE(SaveInner(scene, nested) &&
            PlaceInstance(scene, inner.level, NestedId, LevelInstanceRuntimeBehavior::Standalone) &&
            SaveInner(scene, inner));
    REQUIRE(EnableStreaming(scene) &&
            PlaceInstance(scene, scene.level, InnerId, LevelInstanceRuntimeBehavior::Standalone));
    REQUIRE(scene.Save());
    KeyRig rig(scene.env);
    REQUIRE(rig.ready);
    const auto first = DeriveMain(scene, rig.processor);
    REQUIRE(first);
    REQUIRE(!SpawnIn<SaveActor>(scene, nested.level).IsNull() && SaveInner(scene, nested));
    const auto edited = DeriveMain(scene, rig.processor);
    REQUIRE(edited);
    CHECK(edited.Value() != first.Value());
    scene.project.files.Remove("Maps/Nested.rasset");
    REQUIRE(scene.project.Rebuild());
    const auto missing = DeriveMain(scene, rig.processor);
    REQUIRE(missing);
    CHECK(missing.Value() != edited.Value());
}

TEST(LevelEmbedded_PlainLevelKeyIgnoresMissingLevel) {
    DescriptorScene scene("level-embedded-plain-key");
    REQUIRE(scene.ready);
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull() && SaveInner(scene, inner));
    REQUIRE(Embed(scene, scene.level, InnerId));
    REQUIRE(scene.Save());
    KeyRig rig(scene.env);
    REQUIRE(rig.ready);
    scene.project.files.Remove("Maps/Inner.rasset");
    REQUIRE(scene.project.Rebuild());
    CHECK(DeriveMain(scene, rig.processor));
}

// 고리(Main → Inner → Nested → Inner·Main)에서도 키 유도가 끝나고, 쿠커마다 레벨 하나에 한 번씩
// 키를 쓴다(자기로 돌아온 Main은 한 번). 고리 자체는 쿠킹이 거부한다(WS7c).
TEST(LevelEmbedded_KeyVisitsEachLevelOnce) {
    DescriptorScene scene("level-embedded-loop");
    REQUIRE(scene.ready);
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull());
    REQUIRE(Embed(scene, nested.level, InnerId) && Embed(scene, nested.level, MainId) &&
            SaveInner(scene, nested));
    REQUIRE(Embed(scene, inner.level, NestedId) && SaveInner(scene, inner));
    REQUIRE(Embed(scene, scene.level, InnerId) && EnableStreaming(scene));
    REQUIRE(scene.Save());
    KeyRig rig(scene.env);
    REQUIRE(rig.ready);
    RecordingKeyCooker components;
    RecordingPlacementCooker placements;
    REQUIRE(rig.processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(),
                                                 components));
    REQUIRE(rig.processor.AddPlacementCooker(GeneratedType<SavePlacement>::Id(), placements));
    REQUIRE(DeriveMain(scene, rig.processor));
    CHECK(components.main == 1 && components.inner == 1 && components.nested == 1);
    CHECK(placements.calls == 3);
    CHECK(components.embeddedCalls == 2 && components.embeddedMain == 0);
}

// 쿠커가 굽는 레벨의 의존을 읽어 쓴 값도 바깥 레벨의 키에 든다. 굽지 않는 레벨에는 묻지 않는다.
TEST(LevelEmbedded_KeyFollowsEmbeddedInputs) {
    DescriptorScene scene("level-embedded-inputs");
    REQUIRE(scene.ready);
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull() && SaveInner(scene, inner));
    REQUIRE(Embed(scene, scene.level, InnerId) && scene.Save());
    KeyRig rig(scene.env);
    RecordingKeyCooker cooker;
    REQUIRE(rig.ready && rig.processor.AddComponentDataCooker(
                             GeneratedType<CookedPayloadComponent>::Id(), cooker));
    REQUIRE(DeriveMain(scene, rig.processor));
    CHECK(cooker.embeddedCalls == 0);

    REQUIRE(EnableStreaming(scene));
    REQUIRE(scene.Save());
    const auto before = DeriveMain(scene, rig.processor);
    cooker.revision = 2;
    const auto after = DeriveMain(scene, rig.processor);
    REQUIRE(before && after);
    CHECK(before.Value() != after.Value());
}

// 안쪽 레벨에만 있는 타입의 기본값과 Sparks 클래스도 바깥 레벨의 키에 든다(바깥 쿠킹이 안쪽 본문을
// 다시 인코딩한다). 기본값은 새 타입 등록에서만 다시 읽으므로 같은 색인을 새 환경의 처리기로 본다.
TEST(LevelEmbedded_KeyIncludesInnerTypes) {
    TunableActor::SetTunedLevel(0);
    DescriptorScene scene("level-embedded-types");
    REQUIRE(scene.ready);
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    REQUIRE(!SpawnIn<TunableActor>(scene, inner.level).IsNull() &&
            !SpawnIn<SaveActor>(scene, inner.level).IsNull() && SaveInner(scene, inner));
    REQUIRE(Embed(scene, scene.level, InnerId) && EnableStreaming(scene));
    REQUIRE(scene.Save());

    const auto deriveWithDefaults = [&](int32 level) noexcept {
        TunableActor::SetTunedLevel(level);
        AssetEnv env;
        const bool registered = env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
                                RegisterLevelAssetsTypes(env.modules).IsOk() &&
                                RegisterFixtureTypes(env.modules);
        KeyRig rig(env);
        auto key = registered && rig.ready ? DeriveMain(scene, rig.processor)
                                           : Result<ContentHash>::Failure(ErrorCode::NotReady);
        TunableActor::SetTunedLevel(0);
        return key;
    };
    const auto original = deriveWithDefaults(0);
    const auto tuned = deriveWithDefaults(TunedLevel);
    const auto restored = deriveWithDefaults(0);
    REQUIRE(original && tuned && restored);
    CHECK(tuned.Value() != original.Value());
    CHECK(restored.Value() == original.Value());

    KeyRig rig(scene.env);
    REQUIRE(rig.ready);
    SaveActorClassKeys classes;
    rig.processor.SetScriptClassCookSource(&classes);
    const auto before = DeriveMain(scene, rig.processor);
    classes.revision = 2;
    const auto after = DeriveMain(scene, rig.processor);
    REQUIRE(before && after);
    CHECK(before.Value() != after.Value());
}

} // namespace rocks::level_embedded_level_tests_file
