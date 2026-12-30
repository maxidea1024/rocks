#include "MeshBatchTestScene.h"

#include <Mesh/StaticMesh/StaticMesh.generated.h>

#include <Core/Math/Rotator.h>
#include <Prefab/PrefabLimits.h>

// 레벨의 정적 메시 묶기 시험이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.6절): 나누기, 월드
// 변환, 인스턴스 입력과 custom data, 보정, 다시 묶기와 결정성, 도구가 만들지 않은 prefab의 거부.
namespace rocks::mesh_batch_test::level_mesh_batch_file {

namespace {

constexpr uint64 AuthorSalt = 60;
constexpr uint64 SecondAuthorSalt = 61;
constexpr uint64 CopyLevelId = 5821;
constexpr const char* CopyLevelPath = "/Game/Maps/BatchCopy";
constexpr uint64 CopyPrefabId = 5822;
constexpr const char* CopyPrefabPath = "/Game/Prefabs/BatchCopyTarget";
constexpr double Spacing = 200.0;

Transform Row(int32 index) noexcept {
    return At(Spacing * double(index), 0.0, 0.0);
}

} // namespace

TEST(LevelMeshBatch_GroupsEqualMeshes) {
    MeshBatchScene scene("mesh-batch-groups");
    REQUIRE(scene.ready);
    Transform turned = At(10.0, 20.0, 30.0);
    turned.rotation = Rotator<double>(10.0, 45.0, 5.0).ToQuaternion();
    turned.scale = Vec3d(2.0, 2.0, 2.0);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(1));
        author.Mesh(ChairMesh, turned);
        author.Mesh(TableMesh, Row(3));
        // 메시가 없는 Actor는 상관하지 않는다.
        author.Spawn<SubobjectActor>(Row(4));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.sourceComponents == 3);
    CHECK(scene.report.batches == 2);
    CHECK(scene.report.instances == 3);
    CHECK(scene.report.skipped.IsEmpty() && scene.report.reduced.IsEmpty());
    CHECK(!scene.report.isUpToDate);
    CHECK(scene.IsClean(LevelId));
    CHECK(scene.IsClean(BatchPrefabId));

    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready && opened.components.Size() == 2);
    CHECK(opened.source == FixedId(LevelId));
    CHECK(opened.key != Guid{});
    CHECK(opened.CountOf(opened.Find(ChairMesh)) == 2);
    CHECK(opened.CountOf(opened.Find(TableMesh)) == 1);
    CHECK(opened.HasInstance(ChairMesh, Row(1)));
    CHECK(opened.HasInstance(ChairMesh, turned));
    CHECK(opened.HasInstance(TableMesh, Row(3)));
}

TEST(LevelMeshBatch_SplitsByValues) {
    MeshBatchScene scene("mesh-batch-splits");
    REQUIRE(scene.ready);
    constexpr int32 Different = 5;
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(0));
        author.Mesh(ChairMesh, Row(1));
        const ObjectHandle material = author.Mesh(ChairMesh, Row(2));
        CHECK(author.Edit<StaticMeshComponent>(material, [&](StaticMeshComponent& value) noexcept {
            SoftObjectRef<MaterialBase> red(scene.scene.env.allocator);
            CHECK(red.TryAssign(FixedId(TableMesh), StringView()));
            return value.SetMaterial(0, red);
        }));
        const ObjectHandle movable = author.Mesh(ChairMesh, Row(3));
        CHECK(author.Edit<StaticMeshComponent>(movable, [](StaticMeshComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Movable);
        }));
        const ObjectHandle profile = author.Mesh(ChairMesh, Row(4));
        CHECK(author.Edit<StaticMeshComponent>(profile, [](StaticMeshComponent& value) noexcept {
            return value.SetCollisionProfileName("NoCollision");
        }));
        const ObjectHandle tagged = author.Mesh(ChairMesh, Row(5));
        auto tag = scene.scene.env.names.TryIntern("Prop");
        REQUIRE(tag);
        CHECK(author.Edit<StaticMeshComponent>(tagged, [&](StaticMeshComponent& value) noexcept {
            return value.AddTag(tag.Value());
        }));
        const ObjectHandle shadow = author.Mesh(ChairMesh, Row(6));
        CHECK(author.Edit<StaticMeshComponent>(
            shadow, [](StaticMeshComponent& value) noexcept { value.SetCastShadow(false); }));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.batches == 1 + Different);
    CHECK(scene.report.instances == 2 + Different);
    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready);
    usize shared = 0;
    usize movables = 0;
    usize profiles = 0;
    usize tags = 0;
    usize shadowless = 0;
    usize painted = 0;
    for (usize index = 0; index < opened.components.Size(); ++index) {
        CHECK(opened.Read(index, [&](InstancedStaticMeshComponent& value) noexcept {
            shared += value.GetInstanceCount() == 2 ? 1 : 0;
            movables += value.Mobility() == ComponentMobility::Movable ? 1 : 0;
            profiles += value.CollisionProfileName() == "NoCollision" ? 1 : 0;
            tags += value.ComponentTags().Size() == 1 ? 1 : 0;
            shadowless += value.CastsShadow() ? 0 : 1;
            painted += value.NumOverrideMaterials() == 1 ? 1 : 0;
        }));
    }

    CHECK(shared == 1 && movables == 1 && profiles == 1 && tags == 1 && shadowless == 1 &&
          painted == 1);
}

TEST(LevelMeshBatch_InstancedInputs) {
    MeshBatchScene scene("mesh-batch-instanced");
    REQUIRE(scene.ready);
    constexpr float WideValues[] = {1.0f, 2.0f, 3.0f, 4.0f};
    constexpr float NarrowValues[] = {9.0f};
    constexpr int32 Seed = 77;
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        const Transform pair[] = {Row(0), Row(1)};
        const Transform single[] = {Row(0)};
        const auto fill = [&](ObjectHandle component, int32 floats,
                              Span<const float> values) noexcept {
            return author.Edit<InstancedStaticMeshComponent>(
                component, [&](InstancedStaticMeshComponent& value) noexcept -> Result<void> {
                    if (auto sized = value.SetNumCustomDataFloats(floats); !sized) {
                        return sized;
                    }

                    return value.SetCustomDataRange(0, value.GetInstanceCount() - 1, values);
                });
        };
        CHECK(fill(author.Instanced(ChairMesh, At(0.0, 100.0, 0.0), pair), 2, WideValues));
        CHECK(fill(author.Instanced(ChairMesh, At(0.0, 200.0, 0.0), single), 1, NarrowValues));
        const ObjectHandle seeded = author.Instanced(ChairMesh, At(0.0, 300.0, 0.0), single);
        CHECK(author.Edit<InstancedStaticMeshComponent>(
            seeded, [](InstancedStaticMeshComponent& value) noexcept {
                value.SetInstancingRandomSeed(Seed);
            }));
        // 거리가 있는 둘은 값이 같아도 저마다 남는다.
        for (int32 index = 0; index < 2; ++index) {
            const ObjectHandle far =
                author.Instanced(TableMesh, At(0.0, 400.0 + 100.0 * index, 0.0), single);
            CHECK(author.Edit<InstancedStaticMeshComponent>(
                far, [](InstancedStaticMeshComponent& value) noexcept {
                    return value.SetDesiredMaxDrawDistance(5000.0f);
                }));
        }

        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.sourceComponents == 5);
    CHECK(scene.report.batches == 4);
    CHECK(scene.report.instances == 6);
    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready && opened.components.Size() == 4);
    CHECK(opened.HasInstance(ChairMesh, At(Spacing, 100.0, 0.0)));
    CHECK(opened.HasInstance(ChairMesh, At(0.0, 200.0, 0.0)));
    usize joined = 0;
    usize alone = 0;
    for (usize index = 0; index < opened.components.Size(); ++index) {
        CHECK(opened.Read(index, [&](InstancedStaticMeshComponent& value) noexcept {
            alone += value.GetStaticMesh().asset == FixedId(TableMesh) &&
                             value.GetInstanceCount() == 1 &&
                             value.EffectiveMaxDrawDistance() == 5000.0f
                         ? 1
                         : 0;
            if (value.GetInstanceCount() != 3) {
                return;
            }

            // 좁은 custom data는 0으로 채운다.
            ++joined;
            CHECK(value.NumCustomDataFloats() == 2);
            float narrow = 0.0f;
            float sum = 0.0f;
            for (int32 instance = 0; instance < 3; ++instance) {
                auto data = value.CustomData(instance);
                CHECK(data && data.Value().Size() == 2);
                if (data) {
                    sum += data.Value()[0] + data.Value()[1];
                    narrow +=
                        data.Value()[0] == NarrowValues[0] && data.Value()[1] == 0.0f ? 1.0f : 0.0f;
                }
            }

            CHECK(narrow == 1.0f);
            CHECK(sum == 1.0f + 2.0f + 3.0f + 4.0f + NarrowValues[0]);
        }));
    }

    CHECK(joined == 1);
    CHECK(alone == 2);
}

TEST(LevelMeshBatch_CorrectsOwnerAndDistanceValues) {
    MeshBatchScene scene("mesh-batch-corrections");
    REQUIRE(scene.ready);
    constexpr float MinDraw = 0.25f;
    constexpr float MaxDraw = 1000.5f;
    Transform mirrored = Row(4);
    mirrored.scale = Vec3d(-1.0, 1.0, 1.0);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(0));
        const ObjectHandle hidden = author.Mesh(ChairMesh, Row(1));
        CHECK(author.Edit<Actor>(author.OwnerOf(hidden), [](Actor& value) noexcept {
            return value.SetActorHiddenInGame(true);
        }));
        const ObjectHandle ghost = author.Mesh(ChairMesh, Row(2));
        CHECK(author.Edit<Actor>(author.OwnerOf(ghost), [](Actor& value) noexcept {
            return value.SetActorEnableCollision(false);
        }));
        const ObjectHandle distant = author.Mesh(ChairMesh, Row(3));
        CHECK(author.Edit<StaticMeshComponent>(
            distant, [](StaticMeshComponent& value) noexcept -> Result<void> {
                if (auto low = value.SetMinDrawDistance(MinDraw); !low) {
                    return low;
                }

                return value.SetDesiredMaxDrawDistance(MaxDraw);
            }));
        // 거리로 지우지 않는 메시는 최대 거리가 없다.
        const ObjectHandle always = author.Mesh(ChairMesh, Row(5));
        CHECK(author.Edit<StaticMeshComponent>(always, [](StaticMeshComponent& value) noexcept {
            value.SetNeverDistanceCull(true);
            return value.SetDesiredMaxDrawDistance(MaxDraw);
        }));
        // 거울 배치는 묶음을 나누지 않는다.
        author.Mesh(ChairMesh, mirrored);
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.batches == 5);
    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready && opened.components.Size() == 5);
    CHECK(opened.HasInstance(ChairMesh, mirrored));
    usize unlimited = 0;
    usize hiddenBatches = 0;
    usize disabled = 0;
    usize culled = 0;
    usize plain = 0;
    for (usize index = 0; index < opened.components.Size(); ++index) {
        CHECK(opened.Read(index, [&](InstancedStaticMeshComponent& value) noexcept {
            CHECK(!value.ReversesCulling());
            CHECK(value.MinDrawDistance() == 0.0f && value.EffectiveMaxDrawDistance() == 0.0f);
            hiddenBatches += value.IsHiddenInGame() ? 1 : 0;
            disabled += value.DisablesCollision() ? 1 : 0;
            culled +=
                value.InstanceMinDrawDistance() == 1 && value.InstanceEndCullDistance() == 1001 ? 1
                                                                                                : 0;
            unlimited += value.NeverDistanceCull() && value.InstanceEndCullDistance() == 0 ? 1 : 0;
            plain += value.GetInstanceCount() == 2 && value.InstanceEndCullDistance() == 0 ? 1 : 0;
        }));
    }

    CHECK(hiddenBatches == 1 && disabled == 1 && culled == 1 && plain == 1 && unlimited == 1);
}

TEST(LevelMeshBatch_RebatchKeepsNodes) {
    MeshBatchScene scene("mesh-batch-again");
    REQUIRE(scene.ready);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(0));
        author.Mesh(TableMesh, Row(1));
        REQUIRE(author.Save());
    }

    CHECK(!scene.IsCurrent());
    REQUIRE(scene.Batch());
    CHECK(scene.IsCurrent());
    CHECK(scene.report.isUpToDate && scene.report.batches == 2);

    Guid rootNode{};
    Guid chairNode{};
    Guid key{};
    {
        OpenedBatch opened(scene.scene, BatchPrefabId);
        REQUIRE(opened.ready);
        const usize chair = opened.Find(ChairMesh);
        REQUIRE(chair < opened.components.Size());
        rootNode = opened.RootNode();
        chairNode = opened.NodeOf(chair);
        key = opened.key;
    }

    CHECK(rootNode != Guid{} && chairNode != Guid{});
    // 같은 원본을 다시 묶으면 쓰지 않는다.
    const ContentHash saved = scene.Revision();
    REQUIRE(scene.Batch());
    CHECK(scene.report.isUpToDate);
    CHECK(scene.Revision() == saved);

    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, SecondAuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(2));
        REQUIRE(author.Save());
    }

    CHECK(!scene.IsCurrent());
    REQUIRE(scene.Batch());
    CHECK(!scene.report.isUpToDate && scene.report.instances == 3);
    CHECK(!(scene.Revision() == saved));
    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready && opened.components.Size() == 2);
    const usize chair = opened.Find(ChairMesh);
    REQUIRE(chair < opened.components.Size());
    CHECK(opened.RootNode() == rootNode);
    CHECK(opened.NodeOf(chair) == chairNode);
    CHECK(opened.key != key);
    CHECK(opened.CountOf(chair) == 2);
}

TEST(LevelMeshBatch_OrderDoesNotMatter) {
    MeshBatchScene scene("mesh-batch-order");
    REQUIRE(scene.ready && scene.NewPrefab(CopyPrefabId, CopyPrefabPath));
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(0));
        author.Mesh(TableMesh, Row(1));
        REQUIRE(author.Save());
    }

    {
        LevelAuthor author(scene.scene, CopyLevelId, CopyLevelPath, SecondAuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(TableMesh, Row(1));
        author.Mesh(ChairMesh, Row(0));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    REQUIRE(scene.Batch(CopyLevelId, CopyPrefabId));
    Guid key{};
    {
        OpenedBatch first(scene.scene, BatchPrefabId);
        REQUIRE(first.ready);
        key = first.key;
    }

    // 묶음마다 원본이 하나라 Actor의 순서도 Entity ID도 key에 들어가지 않는다.
    OpenedBatch second(scene.scene, CopyPrefabId);
    REQUIRE(second.ready);
    CHECK((key != Guid{} && second.key == key));
}

// 같은 원본을 다른 prefab 없이 처음부터 두 번 묶으면 본문이 같다. 한 묶음 안의 여러 Actor는 놓인
// 순서와 상관없이 Entity ID 차례로 들어간다.
TEST(LevelMeshBatch_BodiesAreDeterministic) {
    constexpr int32 ChairCount = 4;
    const auto batch = [](MeshBatchScene& scene, bool isReversed, ContentHash& revision,
                          Guid& key) noexcept {
        {
            LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
            if (!author.ready) {
                return false;
            }

            for (int32 step = 0; step < ChairCount; ++step) {
                const int32 index = isReversed ? ChairCount - 1 - step : step;
                author.MeshAs(Guid{AuthorSalt, uint64(index) + 1}, ChairMesh, Row(index));
            }

            if (!author.Save()) {
                return false;
            }
        }

        if (!scene.Batch()) {
            return false;
        }

        revision = scene.Revision();
        OpenedBatch opened(scene.scene, BatchPrefabId);
        key = opened.key;
        return opened.ready && opened.CountOf(0) == ChairCount;
    };
    ContentHash firstBody{};
    ContentHash secondBody{};
    Guid firstKey{};
    Guid secondKey{};
    {
        MeshBatchScene scene("mesh-batch-same-a");
        REQUIRE(scene.ready && batch(scene, false, firstBody, firstKey));
    }

    MeshBatchScene scene("mesh-batch-same-b");
    REQUIRE(scene.ready && batch(scene, true, secondBody, secondKey));
    CHECK((firstKey != Guid{} && firstKey == secondKey));
    CHECK(firstBody == secondBody);
}

// 내용이 같아도 원본 레벨이 바뀌면 다시 쓴다. 그러지 않으면 새 원본의 편집을 놓친다.
TEST(LevelMeshBatch_ChangedSourceIsSaved) {
    MeshBatchScene scene("mesh-batch-resource");
    REQUIRE(scene.ready);
    struct Source {
        uint64 id;
        const char* path;
    };

    constexpr Source sources[] = {{LevelId, LevelPath}, {CopyLevelId, CopyLevelPath}};
    for (const Source& source : sources) {
        LevelAuthor author(scene.scene, source.id, source.path, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(0));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(!scene.IsCurrent(CopyLevelId, BatchPrefabId));
    REQUIRE(scene.Batch(CopyLevelId, BatchPrefabId));
    CHECK(!scene.report.isUpToDate);
    CHECK(scene.IsCurrent(CopyLevelId, BatchPrefabId));
    CHECK(!scene.IsCurrent());
    CHECK(FindMeshBatchSource(scene.scene.project.index, FixedId(BatchPrefabId)) ==
          FixedId(CopyLevelId));
    CHECK(FindMeshBatchSource(scene.scene.project.index, FixedId(PrefabId)).IsNull());
    CHECK(FindMeshBatchSource(scene.scene.project.index, FixedId(ChairMesh)).IsNull());
    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready);
    CHECK(opened.source == FixedId(CopyLevelId));
}

// 저장에 실패한 새 prefab은 다음에 다시 쓴다. 이미 있던 prefab은 편집이 남아 Busy다.
TEST(LevelMeshBatch_FailedSaveIsNotUpToDate) {
    MeshBatchScene scene("mesh-batch-unsaved");
    REQUIRE(scene.ready);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(0));
        REQUIRE(author.Save());
    }

    // 잡지 않은 잠금이면 파일을 쓰는 단계에서 실패한다.
    const AssetDatabaseLock notHeld;
    const auto saveWithoutLock = [&]() noexcept {
        return BatchErrorOf(SaveLevelMeshBatch(scene.scene.env.allocator, *scene.scene.set, notHeld,
                                               scene.Input(LevelId, BatchPrefabId), scene.report));
    };
    CHECK(saveWithoutLock() != ErrorCode::None);
    CHECK(!scene.IsClean(BatchPrefabId));
    CHECK(!scene.IsCurrent());
    REQUIRE(scene.Batch());
    CHECK((!scene.report.isUpToDate && scene.IsClean(BatchPrefabId) && scene.IsCurrent()));

    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, SecondAuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(1));
        REQUIRE(author.Save());
    }

    CHECK(saveWithoutLock() != ErrorCode::None);
    CHECK(!scene.IsCurrent());
    CHECK(BatchErrorOf(scene.Batch()) == ErrorCode::Busy);
}

// Actor의 값은 이어받는다. root의 자리와 mobility는 도구의 것이라 되돌린다. 움직이는 root 밑에서는
// Static 묶음이 떨어진다.
TEST(LevelMeshBatch_CarriesActorValues) {
    MeshBatchScene scene("mesh-batch-carry");
    REQUIRE(scene.ready);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(0));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    auto tag = scene.scene.env.names.TryIntern("Kept");
    REQUIRE(tag);
    {
        OpenedBatch opened(scene.scene, BatchPrefabId);
        REQUIRE(opened.ready);
        World& world = opened.world.Get();
        CHECK(world.With<Actor>(opened.actor,
                                [&](Actor& value) noexcept { return value.AddTag(tag.Value()); }));
        CHECK(world.With<SceneComponent>(opened.root, [](SceneComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Movable);
            CHECK(value.SetRelativeTransform(Row(3)));
        }));
        REQUIRE(world.Settle());
        PrefabSaveInput input;
        const ObjectHandle roots[] = {opened.actor};
        input = MakePrefabBodySaveInput(roots, opened.session.Guids());
        REQUIRE(SavePrefab(scene.scene.env.allocator, *scene.scene.set, scene.scene.lock, world,
                           input, FixedId(BatchPrefabId)));
    }

    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, SecondAuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(1));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(!scene.report.isUpToDate);
    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready);
    CHECK(opened.world.Get().With<Actor>(opened.actor, [&](Actor& value) noexcept {
        CHECK(value.Tags().Size() == 1 && value.Tags()[0] == tag.Value());
    }));
    CHECK(opened.world.Get().With<SceneComponent>(opened.root, [](SceneComponent& value) noexcept {
        CHECK(value.Mobility() == ComponentMobility::Static);
        CHECK(value.RelativeTransform().translation == Vec3d::Zero());
    }));
    CHECK(opened.CountOf(0) == 2);
    CHECK(opened.AreAttached());
}

// 도구가 만든 prefab을 손으로 고친 것은 알아보지 못한다. 억지로 다시 묶으면 되돌아온다.
TEST(LevelMeshBatch_ForceUndoesEdits) {
    MeshBatchScene scene("mesh-batch-force");
    REQUIRE(scene.ready);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(0));
        author.Mesh(TableMesh, Row(1));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    const ContentHash batched = scene.Revision();
    {
        OpenedBatch opened(scene.scene, BatchPrefabId);
        REQUIRE(opened.ready && opened.components.Size() == 2);
        World& world = opened.world.Get();
        REQUIRE(world.DestroyComponent(opened.components[0]));
        REQUIRE(world.Settle());
        const ObjectHandle roots[] = {opened.actor};
        REQUIRE(SavePrefab(scene.scene.env.allocator, *scene.scene.set, scene.scene.lock, world,
                           MakePrefabBodySaveInput(roots, opened.session.Guids()),
                           FixedId(BatchPrefabId)));
    }

    const ContentHash edited = scene.Revision();
    CHECK(edited != batched);
    REQUIRE(scene.Batch());
    CHECK(scene.report.isUpToDate);
    CHECK(scene.Revision() == edited);

    LevelMeshBatchInput input = scene.Input(LevelId, BatchPrefabId);
    input.force = true;
    REQUIRE(SaveLevelMeshBatch(scene.scene.env.allocator, *scene.scene.set, scene.scene.lock, input,
                               scene.report, &scene.failure));
    CHECK(!scene.report.isUpToDate);
    CHECK(scene.Revision() == batched);
}

// 묶을 때 없던 메시는 Soft 의존으로 남고, 생기면 내용이 같아도 다시 저장해 Hard 의존으로 바꾼다.
TEST(LevelMeshBatch_LateAssetsRefreshDependencies) {
    MeshBatchScene scene("mesh-batch-late");
    REQUIRE(scene.ready);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(0));
        REQUIRE(author.Save());
    }

    const auto lists = [&](PackageDependencyKind kind) noexcept {
        auto entry = scene.scene.project.index.FindById(FixedId(BatchPrefabId));
        bool found = false;
        for (usize index = 0; entry && index < entry.Value()->dependencies.Size(); ++index) {
            const PackageDependencyEntry& dependency = entry.Value()->dependencies[index];
            found = found || (dependency.asset == FixedId(ChairMesh) && dependency.kind == kind);
        }

        return found;
    };
    REQUIRE(scene.Batch());
    CHECK(scene.IsCurrent());
    CHECK(lists(PackageDependencyKind::Soft) && !lists(PackageDependencyKind::Hard));
    auto path = ParseLogicalPath(scene.scene.env.allocator, "/Game/Meshes/Chair");
    REQUIRE(path);
    REQUIRE(
        scene.scene.set->Create(path.Value(), GeneratedType<StaticMesh>::Id(), FixedId(ChairMesh)));
    REQUIRE(scene.scene.set->Save(FixedId(ChairMesh), scene.scene.lock, EditorSaveOptions{}));

    CHECK(!scene.IsCurrent());
    REQUIRE(scene.Batch());
    CHECK(!scene.report.isUpToDate);
    CHECK(lists(PackageDependencyKind::Hard));
    CHECK(scene.IsCurrent());
    REQUIRE(scene.Batch());
    CHECK(scene.report.isUpToDate);
}

// 에셋은 있는데 안쪽 객체가 없으면 다시 저장해도 Soft 의존이다. 그때마다 다시 저장하지 않는다.
TEST(LevelMeshBatch_LostInnerObjectStaysCurrent) {
    MeshBatchScene scene("mesh-batch-lost-inner");
    REQUIRE(scene.ready);
    auto path = ParseLogicalPath(scene.scene.env.allocator, "/Game/Meshes/Table");
    REQUIRE(path);
    REQUIRE(
        scene.scene.set->Create(path.Value(), GeneratedType<StaticMesh>::Id(), FixedId(TableMesh)));
    REQUIRE(scene.scene.set->Save(FixedId(TableMesh), scene.scene.lock, EditorSaveOptions{}));
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        const ObjectHandle mesh = author.Mesh(ChairMesh, Row(0));
        CHECK(author.Edit<StaticMeshComponent>(mesh, [&](StaticMeshComponent& value) noexcept {
            SoftObjectRef<MaterialBase> gone(scene.scene.env.allocator);
            CHECK(gone.TryAssign(FixedId(TableMesh), "Gone"));
            return value.SetMaterial(0, gone);
        }));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(!scene.report.isUpToDate);
    CHECK(scene.IsCurrent());
    REQUIRE(scene.Batch());
    CHECK(scene.report.isUpToDate);
}

TEST(LevelMeshBatch_RefusesOtherContent) {
    MeshBatchScene scene("mesh-batch-refuse");
    REQUIRE(scene.ready);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(0));
        REQUIRE(author.Save());
    }

    // 다른 Actor를 담은 prefab이다.
    const ContentHash lamp = scene.Revision(PrefabId);
    CHECK(BatchErrorOf(scene.Batch(LevelId, PrefabId)) == ErrorCode::InvalidArgument);
    CHECK(scene.Revision(PrefabId) == lamp);
    CHECK(scene.IsClean(PrefabId));

    // 사용자가 컴포넌트를 더한 묶음이다.
    REQUIRE(scene.Batch());
    {
        OpenedBatch opened(scene.scene, BatchPrefabId);
        REQUIRE(opened.ready);
        World& world = opened.world.Get();
        auto added = world.AddComponent<StaticMeshComponent>(opened.actor);
        REQUIRE(added && world.Settle());
        const ObjectHandle roots[] = {opened.actor};
        REQUIRE(SavePrefab(scene.scene.env.allocator, *scene.scene.set, scene.scene.lock, world,
                           MakePrefabBodySaveInput(roots, opened.session.Guids()),
                           FixedId(BatchPrefabId)));
    }

    const ContentHash edited = scene.Revision();
    CHECK(BatchErrorOf(scene.Batch()) == ErrorCode::InvalidArgument);
    CHECK(scene.Revision() == edited);
    CHECK(scene.IsClean(BatchPrefabId));

    // 기준이 있는 prefab(variant)이다.
    REQUIRE(scene.NewPrefab(CopyPrefabId, CopyPrefabPath));
    REQUIRE(scene.scene.set->WriteSaveFields(
        FixedId(CopyPrefabId),
        [](ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle asset,
           void*) noexcept -> Result<void> {
            auto borrowed = registry.Resolve<PrefabAsset>(access, asset);
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            auto pointer = borrowed.Value().Get();
            return pointer ? pointer.Value()->base.TryAssign(FixedId(PrefabId), StringView())
                           : Result<void>::Failure(pointer.Error());
        },
        nullptr));
    CHECK(BatchErrorOf(scene.Batch(LevelId, CopyPrefabId)) == ErrorCode::InvalidArgument);
    CHECK(!scene.scene.project.index.FindById(FixedId(CopyPrefabId)));
}

// 저장하지 않은 편집이 있는 prefab은 덮어쓰지 않는다.
TEST(LevelMeshBatch_RefusesDirtyPrefab) {
    MeshBatchScene scene("mesh-batch-dirty");
    REQUIRE(scene.ready);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Row(0));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    const ContentHash saved = scene.Revision();
    REQUIRE(scene.scene.set->MarkDirty(FixedId(BatchPrefabId)));
    CHECK(BatchErrorOf(scene.Batch()) == ErrorCode::Busy);
    CHECK(scene.Revision() == saved);
    REQUIRE(scene.scene.set->SetDirty(FixedId(BatchPrefabId), false));
    CHECK(scene.Batch());
    CHECK(scene.report.isUpToDate);
}

// 인스턴스가 prefab 본문 한도를 넘으면 저장하지 않는다.
TEST(LevelMeshBatch_TooManyInstancesFail) {
    MeshBatchScene scene("mesh-batch-many");
    REQUIRE(scene.ready);
    // 안쪽 레벨 하나에 PerLevel개를 두고 여러 번 놓는다. 값 하나의 한도(MaxPrefabValueBytes)를
    // 넘되 원본 레벨은 한도 안이다.
    constexpr int32 PerLevel = 4096;
    constexpr usize Copies = MaxPrefabValueBytes / (sizeof(Transform) * usize(PerLevel)) + 1;
    {
        LevelAuthor author(scene.scene, CopyLevelId, CopyLevelPath, AuthorSalt);
        REQUIRE(author.ready);
        Array<Transform> places(scene.scene.env.allocator);
        for (int32 index = 0; index < PerLevel; ++index) {
            REQUIRE(places.TryPushBack(Row(index)));
        }

        author.Instanced(ChairMesh, Transform{}, places.View());
        REQUIRE(author.Save());
    }

    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        for (usize copy = 0; copy < Copies; ++copy) {
            author.PlaceLevel(CopyLevelId, At(0.0, Spacing * double(copy), 0.0));
        }

        REQUIRE(author.Save());
    }

    const ContentHash empty = scene.Revision();
    CHECK(BatchErrorOf(scene.Batch()) == ErrorCode::CapacityExceeded);
    CHECK(scene.report.instances == uint32(Copies) * uint32(PerLevel));
    CHECK(scene.Revision() == empty);
    CHECK(!scene.scene.project.index.FindById(FixedId(BatchPrefabId)));
}

TEST(LevelMeshBatch_RejectsBadInput) {
    MeshBatchScene scene("mesh-batch-bad");
    REQUIRE(scene.ready);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Spawn<SubobjectActor>();
        REQUIRE(author.Save());
    }

    // 묶을 메시가 없으면 빈 묶음을 만들지 않는다.
    const ContentHash empty = scene.Revision();
    CHECK(BatchErrorOf(scene.Batch()) == ErrorCode::InvalidArgument);
    CHECK(scene.Revision() == empty);
    CHECK(!scene.IsCurrent());

    LevelMeshBatchInput input = scene.Input(LevelId, BatchPrefabId);
    input.types = nullptr;
    MeshBatchReport report(scene.scene.env.allocator);
    CHECK(BatchErrorOf(SaveLevelMeshBatch(scene.scene.env.allocator, *scene.scene.set,
                                          scene.scene.lock, input, report)) ==
          ErrorCode::InvalidArgument);
    CHECK(BatchErrorOf(scene.Batch(0, BatchPrefabId)) != ErrorCode::None);
    // 레벨 자리에 prefab을 주면 열지 못한다.
    CHECK(BatchErrorOf(scene.Batch(PrefabId, BatchPrefabId)) != ErrorCode::None);
    CHECK(scene.Revision() == empty);
    CHECK(scene.IsClean(LevelId));
}

} // namespace rocks::mesh_batch_test::level_mesh_batch_file
