#include "MeshBatchTestScene.h"

#include <Prefab/PrefabLimits.h>

// 레벨 안의 레벨, prefab, 묶음을 펼쳐 묶는 시험과 갱신 대상을 찾는 시험이다(Docs/Design/Prefab/
// 35-Pf9cMeshBatch.ko.md 16.43.2절 MB5–MB7, 16.43.4절).
namespace rocks::mesh_batch_test::mesh_batch_nested_file {

namespace {

constexpr uint64 AuthorSalt = 80;
constexpr uint64 InnerId = 5841;
constexpr const char* InnerPath = "/Game/Maps/BatchInner";
constexpr uint64 MiddleId = 5842;
constexpr const char* MiddlePath = "/Game/Maps/BatchMiddle";
constexpr uint64 InnerBatchId = 5843;
constexpr const char* InnerBatchPath = "/Game/Prefabs/BatchOfInner";
constexpr uint64 MissingLevelId = 5844;
// 깊이 시험의 첫 레벨이다. 뒤로 이어 쓴다.
constexpr uint64 ChainId = 5860;
constexpr Guid NestedInstance{0x4d424e53ull, 1};
constexpr double FarX = 1000.0;
constexpr double MeshX = 10.0;

// id 레벨에 의자 하나(MeshX)를 두고 저장한다.
bool SaveChairLevel(MeshBatchScene& scene, uint64 id, const char* path) noexcept {
    LevelAuthor author(scene.scene, id, path, AuthorSalt);
    return author.ready && !author.Mesh(ChairMesh, At(MeshX, 0.0, 0.0)).IsNull() && author.Save();
}

bool Contains(Span<const AssetId> assets, uint64 id) noexcept {
    for (const AssetId& asset : assets) {
        if (asset == FixedId(id)) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(MeshBatchNested_LevelInstancesAreOpened) {
    MeshBatchScene scene("mesh-batch-levels");
    REQUIRE(scene.ready && SaveChairLevel(scene, InnerId, InnerPath));
    Transform turned = At(FarX, 500.0, 0.0);
    turned.scale = Vec3d(2.0, 2.0, 2.0);
    {
        LevelAuthor middle(scene.scene, MiddleId, MiddlePath, AuthorSalt);
        REQUIRE(middle.ready);
        middle.PlaceLevel(InnerId, At(0.0, 100.0, 0.0));
        REQUIRE(middle.Save());
    }

    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, At(0.0, 0.0, 0.0));
        author.PlaceLevel(InnerId, At(0.0, 200.0, 0.0));
        author.PlaceLevel(InnerId, turned);
        author.PlaceLevel(MiddleId, At(FarX, 0.0, 0.0));
        // 아직 레벨을 고르지 않은 Actor는 건너뛴다.
        author.PlaceLevel(0, At(0.0, 0.0, 50.0));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.batches == 1 && scene.report.instances == 4);
    CHECK(scene.report.skipped.IsEmpty() && scene.report.reduced.IsEmpty());
    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready);
    CHECK(opened.HasInstance(ChairMesh, At(0.0, 0.0, 0.0)));
    CHECK(opened.HasInstance(ChairMesh, At(MeshX, 200.0, 0.0)));
    Transform scaled = At(FarX + 2.0 * MeshX, 500.0, 0.0);
    scaled.scale = turned.scale;
    CHECK(opened.HasInstance(ChairMesh, scaled));
    CHECK(opened.HasInstance(ChairMesh, At(FarX + MeshX, 100.0, 0.0)));
    CHECK(scene.IsClean(InnerId) && scene.IsClean(MiddleId) && scene.IsClean(LevelId));
}

TEST(MeshBatchNested_BatchesAreReadFromSource) {
    MeshBatchScene scene("mesh-batch-stale");
    REQUIRE(scene.ready && scene.NewPrefab(InnerBatchId, InnerBatchPath) &&
            SaveChairLevel(scene, InnerId, InnerPath));
    REQUIRE(scene.Batch(InnerId, InnerBatchId));
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        REQUIRE(author.PlacePrefab(NestedInstance, InnerBatchId, At(FarX, 0.0, 0.0)));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.batches == 1 && scene.report.instances == 1);
    CHECK(scene.report.reduced.IsEmpty());

    // 구운 묶음은 그대로 두고 원본만 고친다.
    const ContentHash baked = scene.Revision(InnerBatchId);
    {
        LevelAuthor author(scene.scene, InnerId, InnerPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(TableMesh, At(0.0, MeshX, 0.0));
        REQUIRE(author.Save());
    }

    CHECK(!scene.IsCurrent());
    REQUIRE(scene.Batch());
    CHECK(scene.report.batches == 2 && scene.report.instances == 2);
    CHECK(scene.Revision(InnerBatchId) == baked);
    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready);
    CHECK(opened.HasInstance(ChairMesh, At(FarX + MeshX, 0.0, 0.0)));
    CHECK(opened.HasInstance(TableMesh, At(FarX, MeshX, 0.0)));
}

// 레벨이나 묶음을 놓은 Actor에 사람이 붙인 메시도 묶는다. 놓은 레벨과 원본은 그대로 읽는다.
TEST(MeshBatchNested_OwnMeshesAreKept) {
    MeshBatchScene scene("mesh-batch-own");
    REQUIRE(scene.ready && scene.NewPrefab(InnerBatchId, InnerBatchPath) &&
            SaveChairLevel(scene, InnerId, InnerPath));
    REQUIRE(scene.Batch(InnerId, InnerBatchId));
    auto tag = scene.scene.env.names.TryIntern("Placed");
    REQUIRE(tag);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        const ObjectHandle placed = author.PlaceLevel(InnerId, At(FarX, 0.0, 0.0));
        author.AttachMesh<StaticMeshComponent>(placed, TableMesh, At(1.0, 0.0, 0.0));
        CHECK(author.Edit<Actor>(placed,
                                 [&](Actor& value) noexcept { return value.AddTag(tag.Value()); }));
        const ObjectHandle empty = author.PlaceLevel(0, At(0.0, FarX, 0.0));
        author.AttachMesh<StaticMeshComponent>(empty, TableMesh, At(2.0, 0.0, 0.0));
        const ObjectHandle batch = author.Spawn<LevelMeshBatchActor>(At(-FarX, 0.0, 0.0));
        CHECK(author.Edit<LevelMeshBatchActor>(batch, [](LevelMeshBatchActor& value) noexcept {
            return value.sourceLevel.TryAssign(FixedId(InnerId), StringView());
        }));
        author.AttachMesh<StaticMeshComponent>(batch, TableMesh, At(3.0, 0.0, 0.0));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.sourceComponents == 5);
    CHECK(scene.report.batches == 2 && scene.report.instances == 5);
    // 놓은 레벨의 Actor에 단 태그는 사라진다.
    REQUIRE(scene.report.reduced.Size() == 1);
    CHECK(scene.report.reduced[0].losses == MeshBatchActorLoss::Tags);
    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready);
    CHECK(opened.HasInstance(TableMesh, At(FarX + 1.0, 0.0, 0.0)));
    CHECK(opened.HasInstance(TableMesh, At(2.0, FarX, 0.0)));
    CHECK(opened.HasInstance(TableMesh, At(3.0 - FarX, 0.0, 0.0)));
    CHECK(opened.HasInstance(ChairMesh, At(FarX + MeshX, 0.0, 0.0)));
    CHECK(opened.HasInstance(ChairMesh, At(MeshX - FarX, 0.0, 0.0)));
}

// 숨기거나 충돌을 끈 묶음 Actor의 값은 원본에서 다시 읽은 메시에도 걸린다. 꺼진 Actor의 묶음은
// 원본을 읽지 않고 보고한다.
TEST(MeshBatchNested_BatchActorValuesApply) {
    MeshBatchScene scene("mesh-batch-hidden");
    REQUIRE(scene.ready && SaveChairLevel(scene, InnerId, InnerPath));
    {
        LevelAuthor middle(scene.scene, MiddleId, MiddlePath, AuthorSalt);
        REQUIRE(middle.ready);
        middle.PlaceLevel(InnerId, Transform{});
        REQUIRE(middle.Save());
    }

    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Transform{});
        const auto place = [&](double x) noexcept {
            const ObjectHandle batch = author.Spawn<LevelMeshBatchActor>(At(x, 0.0, 0.0));
            CHECK(author.Edit<LevelMeshBatchActor>(batch, [](LevelMeshBatchActor& value) noexcept {
                return value.sourceLevel.TryAssign(FixedId(MiddleId), StringView());
            }));
            return batch;
        };
        CHECK(author.Edit<Actor>(
            place(FarX), [](Actor& value) noexcept { return value.SetActorHiddenInGame(true); }));
        CHECK(author.Edit<Actor>(place(2.0 * FarX), [](Actor& value) noexcept {
            return value.SetActorEnableCollision(false);
        }));
        const ObjectHandle disabled = place(3.0 * FarX);
        author.AttachMesh<StaticMeshComponent>(disabled, ChairMesh, Transform{});
        CHECK(author.Edit<Actor>(disabled,
                                 [](Actor& value) noexcept { return value.SetEnabled(false); }));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.batches == 3 && scene.report.instances == 3);
    REQUIRE(scene.report.skipped.Size() == 1);
    CHECK(scene.report.skipped[0].reason == MeshBatchSkipReason::OwnerState);
    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready && opened.components.Size() == 3);
    usize hidden = 0;
    usize ghosts = 0;
    for (usize index = 0; index < opened.components.Size(); ++index) {
        CHECK(opened.Read(index, [&](InstancedStaticMeshComponent& value) noexcept {
            hidden += value.IsHiddenInGame() && !value.DisablesCollision() ? 1 : 0;
            ghosts += value.DisablesCollision() && !value.IsHiddenInGame() ? 1 : 0;
        }));
    }

    CHECK(hidden == 1 && ghosts == 1);
}

// 수명이 있는 Actor가 놓은 레벨은 게임에서 내려가므로 굽지 않는다. 꺼진 것은 레벨이 그대로 있다.
TEST(MeshBatchNested_PlacedLevelWithLifeSpanIsReported) {
    MeshBatchScene scene("mesh-batch-life");
    REQUIRE(scene.ready && SaveChairLevel(scene, InnerId, InnerPath));
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(TableMesh, Transform{});
        const ObjectHandle fading = author.PlaceLevel(InnerId, Transform{});
        CHECK(author.Edit<Actor>(
            fading, [](Actor& value) noexcept { return value.SetLabel("Fading room"); }));
        CHECK(author.Edit<Actor>(fading,
                                 [](Actor& value) noexcept { return value.SetLifeSpan(5.0); }));
        // 놓은 레벨이 없으면 알릴 것도 없다.
        const ObjectHandle nothing = author.PlaceLevel(0, Transform{});
        CHECK(author.Edit<Actor>(nothing,
                                 [](Actor& value) noexcept { return value.SetLifeSpan(5.0); }));
        const ObjectHandle disabled = author.PlaceLevel(InnerId, At(FarX, 0.0, 0.0));
        CHECK(author.Edit<Actor>(disabled,
                                 [](Actor& value) noexcept { return value.SetEnabled(false); }));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.instances == 2);
    REQUIRE(scene.report.skipped.Size() == 1);
    CHECK(scene.report.skipped[0].reason == MeshBatchSkipReason::OwnerState);
    CHECK(scene.report.skipped[0].name.View() == "Fading room");
}

TEST(MeshBatchNested_CyclesFail) {
    MeshBatchScene scene("mesh-batch-cycle");
    REQUIRE(scene.ready && SaveChairLevel(scene, InnerId, InnerPath));
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Transform{});
        author.PlaceLevel(InnerId, Transform{});
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    const ContentHash saved = scene.Revision();
    // Inner가 바깥 레벨을 다시 놓는다. 편집기가 막는 저장이면 그 단계에서 끝난다.
    bool looped = false;
    {
        LevelAuthor author(scene.scene, InnerId, InnerPath, AuthorSalt);
        REQUIRE(author.ready);
        author.PlaceLevel(LevelId, At(FarX, 0.0, 0.0));
        looped = author.Save();
    }

    REQUIRE(looped);
    CHECK(BatchErrorOf(scene.Batch()) == ErrorCode::InvalidArgument);
    CHECK(scene.Revision() == saved);
    CHECK(scene.IsClean(BatchPrefabId));
}

TEST(MeshBatchNested_DepthIsLimited) {
    MeshBatchScene scene("mesh-batch-depth");
    REQUIRE(scene.ready && SaveChairLevel(scene, ChainId, "/Game/Maps/Chain0"));
    // 레벨 L은 레벨 L-1을 담는다. 담긴 단계가 한도까지인 레벨은 묶이고 하나 더 깊으면 실패한다.
    for (uint32 depth = 1; depth <= MaxPrefabNestingDepth + 1; ++depth) {
        char storage[64];
        FixedStringBuilder path{Span<char>(storage)};
        REQUIRE(path.TryAppendFormat("/Game/Maps/Chain{}", depth));
        LevelAuthor author(scene.scene, ChainId + depth, path.View(), AuthorSalt);
        REQUIRE(author.ready);
        author.PlaceLevel(ChainId + depth - 1, At(1.0, 0.0, 0.0));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch(ChainId + MaxPrefabNestingDepth));
    CHECK(scene.report.instances == 1);
    {
        OpenedBatch opened(scene.scene, BatchPrefabId);
        REQUIRE(opened.ready);
        CHECK(opened.HasInstance(ChairMesh, At(MeshX + double(MaxPrefabNestingDepth), 0.0, 0.0)));
    }

    const ContentHash saved = scene.Revision();
    CHECK(BatchErrorOf(scene.Batch(ChainId + MaxPrefabNestingDepth + 1)) ==
          ErrorCode::CapacityExceeded);
    CHECK(scene.Revision() == saved);
}

TEST(MeshBatchNested_BrokenSourcesFail) {
    MeshBatchScene scene("mesh-batch-broken");
    REQUIRE(scene.ready && SaveChairLevel(scene, InnerId, InnerPath));
    const ContentHash empty = scene.Revision();
    ObjectHandle inner;
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Transform{});
        // 0 scale로는 놓을 수 없어 놓은 뒤에 바꾼다.
        inner = author.PlaceLevel(InnerId, Transform{});
        CHECK(author.Edit<SceneComponent>(RootOf(author.GetWorld(), inner),
                                          [](SceneComponent& value) noexcept {
                                              Transform flat;
                                              flat.scale = Vec3d(1.0, 1.0, 0.0);
                                              return value.SetRelativeTransform(flat);
                                          }));
        REQUIRE(author.Save());
        // 안쪽 레벨을 놓는 Actor의 scale이 0이다.
        CHECK(BatchErrorOf(scene.Batch()) == ErrorCode::InvalidArgument);

        // 원본을 잃은 묶음이다.
        CHECK(author.GetWorld().DestroyActor(inner));
        inner = author.Spawn<LevelMeshBatchActor>();
        REQUIRE(author.Save());
        CHECK(BatchErrorOf(scene.Batch()) == ErrorCode::DependencyFailed);

        // 지운 레벨을 가리킨다.
        CHECK(author.GetWorld().DestroyActor(inner));
        author.PlaceLevel(MissingLevelId, Transform{});
        REQUIRE(author.Save());
        CHECK(BatchErrorOf(scene.Batch()) == ErrorCode::DependencyFailed);
    }

    CHECK(scene.Revision() == empty);
    CHECK(scene.IsClean(InnerId) && scene.IsClean(LevelId));
}

TEST(MeshBatchNested_ReferencersAreFound) {
    MeshBatchScene scene("mesh-batch-referencers");
    REQUIRE(scene.ready && scene.NewPrefab(InnerBatchId, InnerBatchPath) &&
            SaveChairLevel(scene, InnerId, InnerPath));
    REQUIRE(scene.Batch(InnerId, InnerBatchId));
    {
        // 바깥 레벨은 안쪽 묶음과 등(prefab)을 놓는다.
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Transform{});
        REQUIRE(author.PlacePrefab(NestedInstance, InnerBatchId, At(FarX, 0.0, 0.0)));
        REQUIRE(author.PlacePrefab(FirstInstance, PrefabId, Transform{}));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    const auto find = [&](uint64 asset, Array<AssetId>& out) noexcept {
        return CollectMeshBatchesOf(scene.scene.env.allocator, scene.scene.project.index,
                                    FixedId(asset), out)
            .IsOk();
    };
    Array<AssetId> found(scene.scene.env.allocator);
    // 안쪽 레벨은 자기 묶음과, 그 묶음을 놓은 레벨의 묶음을 바꾼다.
    REQUIRE(find(InnerId, found));
    CHECK(found.Size() == 2);
    CHECK(Contains(found.View(), InnerBatchId) && Contains(found.View(), BatchPrefabId));
    CHECK(found.Size() == 2 && GuidLess(found[0].value, found[1].value));
    REQUIRE(find(LevelId, found));
    CHECK(found.Size() == 1 && Contains(found.View(), BatchPrefabId));
    // 레벨에 놓은 prefab이 바뀌어도 그 레벨의 묶음을 찾는다.
    REQUIRE(find(PrefabId, found));
    CHECK(found.Size() == 1 && Contains(found.View(), BatchPrefabId));
    REQUIRE(find(BatchPrefabId, found));
    CHECK(found.IsEmpty());
    REQUIRE(find(MissingLevelId, found));
    CHECK(found.IsEmpty());

    // 반대 방향: 묶음이 읽는 레벨과 prefab이다. 자기 자신이 처음이다.
    const auto inputs = [&](uint64 asset, Array<AssetId>& out) noexcept {
        return CollectMeshBatchInputs(scene.scene.env.allocator, scene.scene.project.index,
                                      FixedId(asset), out)
            .IsOk();
    };
    REQUIRE(inputs(LevelId, found));
    CHECK((found.Size() == 4 && found[0] == FixedId(LevelId)));
    CHECK(Contains(found.View(), InnerBatchId) && Contains(found.View(), InnerId) &&
          Contains(found.View(), PrefabId));
    REQUIRE(inputs(BatchPrefabId, found));
    CHECK((found.Size() == 5 && found[0] == FixedId(BatchPrefabId)));
    REQUIRE(inputs(InnerId, found));
    CHECK((found.Size() == 1 && found[0] == FixedId(InnerId)));
    REQUIRE(inputs(MissingLevelId, found));
    CHECK((found.Size() == 1 && found[0] == FixedId(MissingLevelId)));
}

} // namespace rocks::mesh_batch_test::mesh_batch_nested_file
