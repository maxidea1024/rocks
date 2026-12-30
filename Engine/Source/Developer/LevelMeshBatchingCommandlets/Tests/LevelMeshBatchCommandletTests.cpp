// level-mesh-batch를 디스크 프로젝트에서 부르는 시험이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md
// 16.43.8절 10). 묶은 값이 맞는지는 LevelMeshBatching의 시험이 보고, 여기서는 무엇을 쓰고 쓰지
// 않는지, 출력 줄, 종료 코드를 본다.
#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelMeshBatchingCommandlets/LevelMeshBatchCommandlet.h>
#include <Platform/File.h>
#include <Prefab/PrefabAsset.generated.h>
#include <PrefabEditor/EditorLevelWorld.h>
#include <PrefabEditor/PrefabEditing.h>
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <stdio.h>

namespace rocks::level_mesh_batch_commandlet_tests_file {

namespace {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

constexpr uint64 IdHigh = 0x4d4553484241544full;
constexpr AssetId VillageId{Guid{IdHigh, 1}};
constexpr AssetId YardId{Guid{IdHigh, 2}};
constexpr AssetId ForestId{Guid{IdHigh, 3}};
// 깨지는 묶음이 먼저 오도록 번호를 정했다(--update-of는 id 순으로 묶는다).
constexpr AssetId BrokenPrefabId{Guid{IdHigh, 10}};
constexpr AssetId WorkingPrefabId{Guid{IdHigh, 11}};
// 색인에 없는 메시다. 묶기는 값만 본다.
constexpr AssetId ChairMeshId{Guid{IdHigh, 20}};
constexpr AssetId TableMeshId{Guid{IdHigh, 21}};
constexpr StringView VillagePath = "/Game/Maps/Village";
constexpr StringView YardPath = "/Game/Maps/Yard";
constexpr StringView ForestPath = "/Game/Maps/Forest";
constexpr StringView VillageArgument = "--level=/Game/Maps/Village";
constexpr StringView BatchArgument = "--prefab=/Game/Prefabs/Village";
constexpr StringView BatchFile = "Content/Prefabs/Village.rasset";
constexpr ContextId AuthoringContext{0x4d42434d44ull, 1};
constexpr uint64 MaxFileBytes = 16ull * 1024 * 1024;

Transform At(double x) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, 0.0, 0.0), Vec3d::One());
}

// 디스크 프로젝트와 명령의 문맥이다.
struct BatchCommandScene {
    explicit BatchCommandScene(const char* tag) noexcept : project(tag), captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeHooks.registerHooks = &RegisterProductTypeHooks;
        ready = project.ready;
    }

    // 프로젝트 인자를 더해 부른다. 실행 오류면 -1이다.
    int32 Run(std::initializer_list<StringView> given) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        String projectArgument(allocator);
        CHECK((projectArgument.TryAssign("--project=") &&
               projectArgument.TryAppend(project.root.Root())));
        Array<StringView> args(allocator);
        CHECK(args.TryAppend(Span<const StringView>(given.begin(), given.size())));
        CHECK(args.TryPushBack(projectArgument.View()));
        CommandletOutput output = captured.Output();
        auto code = RunLevelMeshBatchCommand(&context, args.View(), output);
        return code ? code.Value() : -1;
    }

    // 쓰기 세션에서 fn(EditSession&)을 부른다.
    template <class Fn>
    bool Edit(Fn&& fn) noexcept {
        captured.error.Clear();
        EditSession session(context);
        auto failure = Result<int32>::Success(1);
        CommandletOutput output = captured.Output();
        if (!OpenSession(output, allocator, "level-mesh-batch-test", project.root.Root(),
                         StringView(), StringView(), true, session, failure)) {
            PrintProblems();
            return false;
        }

        return fn(session);
    }

    // 레벨을 열어(없으면 만들어) fn(World&, 레벨)로 고치고 저장한다.
    template <class Fn>
    bool EditLevel(StringView path, AssetId id, Fn&& fn) noexcept {
        return Edit([&](EditSession& session) noexcept {
            EditorPackageSet& packages = session.service->Packages();
            auto logical = ParseLogicalPath(allocator, path);
            if (!logical) {
                return false;
            }

            if (!session.service->Index().FindById(id) &&
                !NewLevelAsset(allocator, packages, session.types.Types(), logical.Value(), id)) {
                return false;
            }

            EditorLevelWorldDesc desc;
            desc.packages = &packages;
            desc.types = &session.types.Types();
            desc.names = &session.types.Names();
            desc.name = "MeshBatchCommandContent";
            desc.context = AuthoringContext;
            EditorLevelWorld world(allocator);
            if (!world.Open(desc)) {
                return false;
            }

            auto level = world.OpenLevel(id, true, nullptr);
            return level && fn(world.Get(), level.Value().level) && world.Get().Settle() &&
                   SaveLevel(allocator, packages, session.lock, world.Get(), level.Value().level,
                             id);
        });
    }

    bool SpawnMesh(World& world, ObjectHandle level, AssetId mesh, double x) noexcept {
        auto actor = world.SpawnActor<StaticMeshActor>(SpawnParams::At(At(x), level));
        if (!actor) {
            return false;
        }

        ObjectHandle root;
        auto read = world.With<Actor>(actor.Value(),
                                      [&](Actor& value) noexcept { root = value.RootComponent(); });
        SoftObjectRef<StaticMesh> reference(allocator);
        return read && reference.TryAssign(mesh, StringView()) &&
               world.With<StaticMeshComponent>(root, [&](StaticMeshComponent& value) noexcept {
                   return value.SetStaticMesh(reference);
               });
    }

    // 의자 둘과 탁자 하나인 레벨이다.
    bool SaveFurniture(StringView path, AssetId id) noexcept {
        return EditLevel(path, id, [&](World& world, ObjectHandle level) noexcept {
            return SpawnMesh(world, level, ChairMeshId, 0.0) &&
                   SpawnMesh(world, level, ChairMeshId, 100.0) &&
                   SpawnMesh(world, level, TableMeshId, 200.0);
        });
    }

    // inner를 놓은 레벨이다.
    bool SaveOuter(StringView path, AssetId id, AssetId inner) noexcept {
        return EditLevel(path, id, [&](World& world, ObjectHandle level) noexcept {
            auto actor = world.SpawnActor<LevelInstanceActor>(SpawnParams::At(At(1000.0), level));
            return actor && world.With<LevelInstanceActor>(
                                actor.Value(), [&](LevelInstanceActor& value) noexcept {
                                    return value.level.TryAssign(inner, StringView());
                                });
        });
    }

    // 고정 id의 빈 prefab을 저장한다.
    bool SaveEmptyPrefab(StringView path, AssetId id) noexcept {
        return Edit([&](EditSession& session) noexcept {
            auto logical = ParseLogicalPath(allocator, path);
            EditorPackageSet& packages = session.service->Packages();
            return logical &&
                   packages.Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), id) &&
                   packages.Save(id, session.lock, EditorSaveOptions{});
        });
    }

    // 메시 Actor 하나를 담은 prefab을 저장한다. 묶기 도구가 만든 것이 아니다.
    bool SaveActorPrefab(StringView path, AssetId id) noexcept {
        return Edit([&](EditSession& session) noexcept {
            EditorPackageSet& packages = session.service->Packages();
            auto logical = ParseLogicalPath(allocator, path);
            EditorLevelWorldDesc desc;
            desc.packages = &packages;
            desc.types = &session.types.Types();
            desc.names = &session.types.Names();
            desc.name = "MeshBatchCommandContent";
            desc.context = AuthoringContext;
            EditorLevelWorld world(allocator);
            if (!logical || !world.Open(desc) ||
                !packages.Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), id)) {
                return false;
            }

            auto actor = world.Get().SpawnActor<StaticMeshActor>(
                SpawnParams::At(At(0.0), world.Get().PersistentLevel()));
            if (!actor || !world.Get().Settle()) {
                return false;
            }

            const ObjectHandle roots[] = {actor.Value()};
            return SavePrefab(allocator, packages, session.lock, world.Get(),
                              MakePrefabBodySaveInput(roots, PrefabNodeGuids{}), id)
                .IsOk();
        });
    }

    // 상대 경로의 파일을 읽는다. 없으면 빈 배열이다.
    Array<uint8> Read(StringView relative) noexcept {
        Array<uint8> bytes(allocator);
        bool exists = false;
        auto path = TryFormat(allocator, "{}/{}", project.root.Root(), relative);
        CHECK((path && ReadWholeFile(platform::PhysicalFileSystem(), path.Value().View(),
                                     MaxFileBytes, bytes, exists)));
        return bytes;
    }

    bool IsSaying(StringView text) const noexcept {
        return StringView(captured.out.View()) == text;
    }

    bool IsFailingWith(StringView text) const noexcept {
        return StringView(captured.error.View()).Contains(text);
    }

    void PrintProblems() const noexcept {
        printf("%.*s", static_cast<int>(captured.error.ByteCount()), captured.error.Data());
    }

    SystemAllocator allocator;
    CommandScene project;
    AssetCommandContext context;
    Captured captured;
    bool ready = false;
};

bool IsSame(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0;
}

} // namespace

TEST(LevelMeshBatchCommand_UsageErrors) {
    BatchCommandScene scene("mesh-batch-usage");
    REQUIRE(scene.ready);
    CHECK(scene.Run({"--check"}) == 2);
    CHECK(scene.captured.out.IsEmpty());
    CHECK(StringView(scene.captured.error.View()).StartsWith("usage: level-mesh-batch"));

    const StringView help[] = {"--help"};
    scene.captured.error.Clear();
    CommandletOutput output = scene.captured.Output();
    auto shown = RunLevelMeshBatchCommand(&scene.context, help, output);
    CHECK((shown && shown.Value() == 0 && scene.captured.error.IsEmpty()));
    CHECK(StringView(scene.captured.out.View()).StartsWith("usage: level-mesh-batch"));
}

// 없는 prefab을 만들어 묶고, 원본이 같으면 다시 쓰지 않는다. 원본을 고치면 --check가 알리고 다시
// 묶으면 맞는다. --check는 어느 때도 파일을 바꾸지 않는다.
TEST(LevelMeshBatchCommand_BatchesAndChecks) {
    BatchCommandScene scene("mesh-batch-basic");
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveFurniture(VillagePath, VillageId));

    CHECK(scene.Run({VillageArgument, BatchArgument, "--check"}) == 1);
    CHECK(scene.IsSaying("/Game/Prefabs/Village: not made yet\n"));
    CHECK(!scene.project.Exists(BatchFile));

    CHECK(scene.Run({VillageArgument, BatchArgument}) == 0);
    CHECK(scene.IsSaying(
        "/Game/Prefabs/Village: 3 instances in 2 batches from 3 components, 0 left out\n"));
    scene.PrintProblems();
    const Array<uint8> first = scene.Read(BatchFile);
    REQUIRE(!first.IsEmpty());

    CHECK(scene.Run({VillageArgument, BatchArgument}) == 0);
    CHECK(scene.IsSaying("/Game/Prefabs/Village: up to date\n"));
    CHECK(IsSame(first, scene.Read(BatchFile)));
    CHECK(scene.Run({VillageArgument, BatchArgument, "--check"}) == 0);
    CHECK(scene.IsSaying("/Game/Prefabs/Village: up to date\n"));

    REQUIRE(scene.EditLevel(VillagePath, VillageId, [&](World& world, ObjectHandle level) noexcept {
        return scene.SpawnMesh(world, level, TableMeshId, 300.0);
    }));
    CHECK(scene.Run({VillageArgument, BatchArgument, "--check"}) == 1);
    CHECK(scene.IsSaying("/Game/Prefabs/Village: out of date\n"));
    CHECK(IsSame(first, scene.Read(BatchFile)));

    CHECK(scene.Run({VillageArgument, BatchArgument}) == 0);
    CHECK(scene.IsSaying(
        "/Game/Prefabs/Village: 4 instances in 2 batches from 4 components, 0 left out\n"));
    CHECK(!IsSame(first, scene.Read(BatchFile)));
    CHECK(scene.Run({VillageArgument, BatchArgument, "--check"}) == 0);
}

// 결과를 저장할 수 없으면 파일이 생기지 않거나 그대로다.
TEST(LevelMeshBatchCommand_FailuresWriteNothing) {
    BatchCommandScene scene("mesh-batch-failures");
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveFurniture(VillagePath, VillageId));
    REQUIRE(scene.EditLevel(YardPath, YardId, [](World&, ObjectHandle) noexcept { return true; }));

    // 묶을 메시가 없다.
    CHECK(scene.Run({"--level=/Game/Maps/Yard", BatchArgument}) == 1);
    CHECK(scene.IsFailingWith("level-mesh-batch: InvalidArgument: /Game/Prefabs/Village: "));
    CHECK((scene.captured.out.IsEmpty() && !scene.project.Exists(BatchFile)));

    // 없는 레벨과 잘못된 이름이다.
    CHECK(scene.Run({"--level=/Game/Maps/None", BatchArgument}) == 1);
    CHECK(scene.IsFailingWith("/Game/Maps/None: no package"));
    CHECK(scene.Run({"--level=Village", BatchArgument}) == 1);
    CHECK(scene.IsFailingWith("InvalidPath: Village: not a path or AssetId"));
    CHECK(scene.Run({VillageArgument, "--prefab=Village"}) == 1);
    CHECK(scene.IsFailingWith("InvalidPath: Village: not a path or AssetId"));
    CHECK(!scene.project.Exists(BatchFile));

    // 레벨은 묶음을 둘 곳이 아니다.
    const Array<uint8> level = scene.Read("Content/Maps/Yard.rasset");
    CHECK(scene.Run({VillageArgument, "--prefab=/Game/Maps/Yard"}) == 1);
    CHECK(!scene.captured.error.IsEmpty());
    CHECK(IsSame(level, scene.Read("Content/Maps/Yard.rasset")));

    // 도구가 만들지 않은 내용이 든 prefab이다.
    REQUIRE(scene.SaveActorPrefab("/Game/Prefabs/Lamp", WorkingPrefabId));
    const Array<uint8> lamp = scene.Read("Content/Prefabs/Lamp.rasset");
    REQUIRE(!lamp.IsEmpty());
    CHECK(scene.Run({VillageArgument, "--prefab=/Game/Prefabs/Lamp"}) == 1);
    CHECK(scene.IsFailingWith("level-mesh-batch: InvalidArgument: /Game/Prefabs/Lamp: "));
    CHECK(IsSame(lamp, scene.Read("Content/Prefabs/Lamp.rasset")));

    // --check의 실패는 낡음이 아니라 오류 줄이다.
    CHECK(scene.Run({VillageArgument, "--prefab=/Game/Prefabs/Lamp", "--check"}) == 1);
    CHECK(scene.captured.out.IsEmpty());
    CHECK(scene.IsFailingWith("level-mesh-batch: InvalidArgument: /Game/Prefabs/Lamp: "));
}

// 다른 세션이 프로젝트를 고치는 중이어도 확인은 된다. 묶기는 잠금을 얻지 못해 실패한다.
TEST(LevelMeshBatchCommand_ChecksWithoutTheLock) {
    BatchCommandScene scene("mesh-batch-lock");
    BatchCommandScene other("mesh-batch-lock-other");
    REQUIRE(scene.ready && other.ready);
    REQUIRE(scene.SaveFurniture(VillagePath, VillageId));
    CHECK(scene.Run({VillageArgument, BatchArgument}) == 0);
    EditSession holder(other.context);
    auto failure = Result<int32>::Success(1);
    CommandletOutput output = other.captured.Output();
    REQUIRE(OpenSession(output, other.allocator, "level-mesh-batch-test", scene.project.root.Root(),
                        StringView(), StringView(), true, holder, failure));
    CHECK(scene.Run({VillageArgument, BatchArgument, "--check"}) == 0);
    CHECK(scene.IsSaying("/Game/Prefabs/Village: up to date\n"));
    CHECK(scene.Run({VillageArgument, BatchArgument}) == 1);
    CHECK(!scene.captured.error.IsEmpty());
}

// --force는 같아도 다시 저장한다. 손으로 고친 것이 되돌아오는지는 LevelMeshBatching의 시험이 본다.
TEST(LevelMeshBatchCommand_ForceSavesAgain) {
    BatchCommandScene scene("mesh-batch-force");
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveFurniture(VillagePath, VillageId));
    CHECK(scene.Run({VillageArgument, BatchArgument}) == 0);
    CHECK(scene.Run({VillageArgument, BatchArgument, "--force"}) == 0);
    CHECK(scene.IsSaying(
        "/Game/Prefabs/Village: 3 instances in 2 batches from 3 components, 0 left out\n"));
}

// 레벨과 그 안에 놓인 레벨에서 묶음을 찾는다. 하나가 실패해도 나머지를 다시 묶는다.
TEST(LevelMeshBatchCommand_UpdatesUsers) {
    BatchCommandScene scene("mesh-batch-users");
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveFurniture(VillagePath, VillageId));
    REQUIRE(scene.SaveOuter(YardPath, YardId, VillageId));
    REQUIRE(scene.SaveOuter(ForestPath, ForestId, VillageId));

    CHECK(scene.Run({"--update-of=/Game/Maps/Village"}) == 0);
    CHECK(scene.IsSaying("no level mesh batches use /Game/Maps/Village\n"));

    // 없는 AssetId는 쓰는 묶음이 없는 것과 다르다.
    auto unknown = TryFormat(scene.allocator, "--update-of={}", ChairMeshId);
    REQUIRE(unknown);
    CHECK(scene.Run({unknown.Value().View()}) == 1);
    CHECK((scene.captured.out.IsEmpty() && scene.IsFailingWith("no package")));
    CHECK(scene.Run({unknown.Value().View(), "--check"}) == 1);

    // 빈 prefab을 id로 가리켜도 묶는다.
    REQUIRE(scene.SaveEmptyPrefab("/Game/Prefabs/Yard", BrokenPrefabId));
    REQUIRE(scene.SaveEmptyPrefab("/Game/Prefabs/Forest", WorkingPrefabId));
    CHECK(scene.Run({"--level=/Game/Maps/Yard", "--prefab=/Game/Prefabs/Yard"}) == 0);
    auto written = TryFormat(scene.allocator, "--prefab={}", WorkingPrefabId);
    REQUIRE(written);
    CHECK(scene.Run({"--level=/Game/Maps/Forest", written.Value().View()}) == 0);
    scene.PrintProblems();

    CHECK(scene.Run({"--update-of=/Game/Maps/Village", "--check"}) == 0);
    CHECK(scene.IsSaying("/Game/Prefabs/Yard: up to date\n/Game/Prefabs/Forest: up to date\n"));

    REQUIRE(scene.EditLevel(VillagePath, VillageId, [&](World& world, ObjectHandle level) noexcept {
        return scene.SpawnMesh(world, level, ChairMeshId, 400.0);
    }));
    CHECK(scene.Run({"--update-of=/Game/Maps/Village", "--check"}) == 1);
    CHECK(scene.IsSaying("/Game/Prefabs/Yard: out of date\n/Game/Prefabs/Forest: out of date\n"));

    // Yard에 0 scale로 안쪽 레벨을 하나 더 놓아 그 묶음만 실패하게 한다. 0 scale로는 놓을 수 없어
    // 놓은 뒤에 바꾼다.
    REQUIRE(scene.EditLevel(YardPath, YardId, [](World& world, ObjectHandle level) noexcept {
        auto actor = world.SpawnActor<LevelInstanceActor>(SpawnParams::At(Transform{}, level));
        ObjectHandle root;
        return actor &&
               world.With<LevelInstanceActor>(actor.Value(),
                                              [&](LevelInstanceActor& value) noexcept {
                                                  root = value.RootComponent();
                                                  return value.level.TryAssign(VillageId,
                                                                               StringView());
                                              }) &&
               world.With<SceneComponent>(root, [](SceneComponent& value) noexcept {
                   return value.SetRelativeTransform(
                       Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(0.0, 1.0, 1.0)));
               });
    }));
    const Array<uint8> broken = scene.Read("Content/Prefabs/Yard.rasset");
    CHECK(scene.Run({"--update-of=/Game/Maps/Village"}) == 1);
    CHECK(scene.IsSaying(
        "/Game/Prefabs/Forest: 4 instances in 2 batches from 4 components, 0 left out\n"));
    CHECK(scene.IsFailingWith("/Game/Prefabs/Yard: "));
    CHECK(IsSame(broken, scene.Read("Content/Prefabs/Yard.rasset")));

    // 레벨 자신의 묶음도 찾는다.
    CHECK(scene.Run({"--update-of=/Game/Maps/Forest"}) == 0);
    CHECK(scene.IsSaying("/Game/Prefabs/Forest: up to date\n"));
}

} // namespace rocks::level_mesh_batch_commandlet_tests_file
