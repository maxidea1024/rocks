#include <AssetDatabase/Tests/AssetDatabaseTestSupport.h>

#include <Core/AtomicFileWrite.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <HlodBuild/HlodJobFolder.h>
#include <TestSupport/Test.h>

// 멈춘 굽기를 잇고 버리는 규칙의 시험이다(Docs/Design/Hlod 3.6절).
using namespace rocks;
namespace hlod_job_folder_tests_file {

namespace {

constexpr Guid Published{7, 1};

struct JobScene {
    explicit JobScene(const char* name) noexcept
        : root(name), choice(allocator), job(allocator, platform::PhysicalFileSystem()) {
    }

    HlodJobStart Open(const Guid& published = Published, bool discard = false) noexcept {
        auto start = job.Open(root.Root(), published, choice, discard);
        CHECK(start);
        return start ? start.Value() : HlodJobStart::Pending;
    }

    bool Save(uint64 cell, uint64 layer = 1) noexcept {
        HlodStandInResult result(allocator);
        result.sourceCell = Guid{1, cell};
        result.layer.value = Guid{2, layer};
        return job.Save(result).IsOk();
    }

    usize Count() noexcept {
        Array<HlodStandInResult> results(allocator);
        CHECK(job.Load(results));
        return results.Size();
    }

    usize FolderCount() noexcept {
        Array<String> names(allocator);
        bool exists = false;
        CHECK(ListDirectoryFolders(platform::PhysicalFileSystem(), root.Root(), names, exists));
        return names.Size();
    }

    SystemAllocator allocator;
    asset_database_test::TempProject root;
    HlodJobChoice choice;
    HlodJobFolder job;
};

} // namespace

TEST(HlodJobFolder_SameChoiceResumes) {
    JobScene scene("hlod-job-resume");
    REQUIRE(scene.root.made);
    REQUIRE(scene.choice.TryAddCell("B") && scene.choice.TryAddCell("A"));
    REQUIRE(scene.Open() == HlodJobStart::New);
    const Guid first = scene.job.PublishId();
    CHECK(!(first == Guid{}) && !(first == Published));
    REQUIRE(scene.Save(2) && scene.Save(1) && scene.Save(2));

    // 적은 차례와 겹침은 선택을 바꾸지 않는다.
    HlodJobChoice same(scene.allocator);
    REQUIRE(same.TryAddCell("A") && same.TryAddCell("B") && same.TryAddCell("A"));
    scene.choice = Move(same);
    REQUIRE(scene.Open() == HlodJobStart::Resumed);
    CHECK(scene.job.PublishId() == first);
    Array<HlodStandInResult> results(scene.allocator);
    REQUIRE(scene.job.Load(results));
    REQUIRE(results.Size() == 2);
    CHECK(results[0].sourceCell.low == 1 && results[1].sourceCell.low == 2);

    REQUIRE(scene.job.Remove(Guid{1, 1}, AssetId{Guid{2, 1}}));
    CHECK(scene.Count() == 1);
    REQUIRE(scene.job.Finish());
    CHECK(scene.FolderCount() == 0);
}

TEST(HlodJobFolder_OtherChoiceWaitsOnlyForFinishedWork) {
    JobScene scene("hlod-job-pending");
    REQUIRE(scene.root.made);
    REQUIRE(scene.Open() == HlodJobStart::New);
    // 끝난 것이 없으면 버려도 잃을 것이 없다.
    REQUIRE(scene.choice.TryAddLayer(AssetId{Guid{2, 1}}));
    REQUIRE(scene.Open() == HlodJobStart::New);
    CHECK(scene.FolderCount() == 1);
    REQUIRE(scene.Save(1));

    scene.choice.force = true;
    REQUIRE(scene.Open() == HlodJobStart::Pending);
    CHECK(scene.job.PendingChoice().layers.Size() == 1 && !scene.job.PendingChoice().force);
    CHECK(scene.FolderCount() == 1);

    REQUIRE(scene.Open(Published, true) == HlodJobStart::New);
    CHECK(scene.Count() == 0 && scene.job.IsForced());
}

TEST(HlodJobFolder_CommittedForceIsNotRepeated) {
    JobScene scene("hlod-job-committed");
    REQUIRE(scene.root.made);
    scene.choice.force = true;
    REQUIRE(scene.Open() == HlodJobStart::New);
    CHECK(scene.job.IsForced());
    REQUIRE(scene.Save(1));
    // 확정했지만 폴더를 지우기 전에 멈췄다.
    const Guid committed = scene.job.PublishId();
    REQUIRE(scene.Open(committed) == HlodJobStart::New);
    CHECK(!scene.job.IsForced() && scene.Count() == 0);
    CHECK(scene.FolderCount() == 1);
    // 다시 멈췄다 이어도 방금 확정한 것을 또 굽지 않는다.
    REQUIRE(scene.Open(committed) == HlodJobStart::Resumed);
    CHECK(!scene.job.IsForced());
}

TEST(HlodJobFolder_OtherDataDropsTheJob) {
    JobScene scene("hlod-job-other-data");
    REQUIRE(scene.root.made);
    REQUIRE(scene.Open() == HlodJobStart::New);
    REQUIRE(scene.Save(1));
    REQUIRE(scene.Open(Guid{7, 2}) == HlodJobStart::New);
    CHECK(scene.Count() == 0 && scene.FolderCount() == 1);
}

TEST(HlodJobFolder_BrokenFilesAreDropped) {
    JobScene scene("hlod-job-broken");
    REQUIRE(scene.root.made);
    REQUIRE(scene.Open() == HlodJobStart::New);
    REQUIRE(scene.Save(1) && scene.Save(2));
    platform::FileSystem& files = platform::PhysicalFileSystem();
    auto folder = TryFormat(scene.allocator, "{}/{}", scene.root.Root(), scene.job.PublishId());
    REQUIRE(folder);
    Array<String> paths(scene.allocator);
    bool exists = false;
    REQUIRE(ListDirectoryFiles(files, folder.Value().View(), ".standin", paths, exists));
    REQUIRE(paths.Size() == 2);
    Array<uint8> bytes(scene.allocator);
    REQUIRE(ReadWholeFile(files, paths[0].View(), 1 << 20, bytes, exists));
    bytes[bytes.Size() / 2] ^= 1;
    REQUIRE(WriteFileAtomically(files, scene.allocator, paths[0].View(), bytes.View()));
    CHECK(scene.Count() == 1);

    const uint8 garbage[] = {1, 2, 3};
    REQUIRE(WriteFileAtomically(files, scene.allocator, folder.Value().View(), "Job.bin",
                                Span<const uint8>(garbage)));
    REQUIRE(scene.Open() == HlodJobStart::New);
    CHECK(scene.Count() == 0 && scene.FolderCount() == 1);
}

TEST(HlodJobFolder_ResultsKeepEveryValue) {
    JobScene scene("hlod-job-values");
    REQUIRE(scene.root.made);
    REQUIRE(scene.Open() == HlodJobStart::New);
    HlodStandInResult result(scene.allocator);
    result.sourceCell = Guid{1, 2};
    result.layer.value = Guid{3, 4};
    result.key.bytes[0] = 5;
    REQUIRE(result.assets.TryPushBack({AssetId{Guid{7, 8}}, TypeId{9, 10}}));
    HlodOutputComponent component(scene.allocator);
    component.shape = HlodOutputShape::Copy;
    component.type = TypeId{11, 12};
    component.batching = HlodBatching::MeshSections;
    component.mesh.value = Guid{13, 14};
    component.customFloats = 1;
    component.randomSeed = -15;
    component.forcedLodModel = 2;
    component.disallowPolyte = true;
    Mat4d place;
    place.m[12] = -100.25;
    REQUIRE(component.materials.TryPushBack(AssetId{Guid{15, 16}}) &&
            component.settings.TryPushBack(uint8{17}) && component.instances.TryPushBack(place) &&
            component.customData.TryPushBack(0.5f));
    REQUIRE(result.components.TryPushBack(Move(component)) && scene.job.Save(result));

    Array<HlodStandInResult> results(scene.allocator);
    REQUIRE(scene.job.Load(results));
    REQUIRE(results.Size() == 1 && results[0].components.Size() == 1);
    const HlodStandInResult& read = results[0];
    CHECK(read.sourceCell == result.sourceCell && read.layer == result.layer);
    CHECK(read.key == result.key);
    REQUIRE(read.assets.Size() == 1);
    CHECK(read.assets[0].id.value.low == 8 && read.assets[0].type.low == 10);
    const HlodOutputComponent& back = read.components[0];
    CHECK(back.shape == HlodOutputShape::Copy && back.type.low == 12);
    CHECK(back.batching == HlodBatching::MeshSections && back.mesh.value.low == 14);
    CHECK(back.customFloats == 1 && back.randomSeed == -15 && back.forcedLodModel == 2);
    CHECK(back.disallowPolyte);
    REQUIRE(back.materials.Size() == 1 && back.settings.Size() == 1);
    REQUIRE(back.instances.Size() == 1 && back.customData.Size() == 1);
    CHECK(back.materials[0].value.low == 16 && back.settings[0] == 17);
    CHECK(back.instances[0].m[12] == -100.25 && back.customData[0] == 0.5f);
}

} // namespace hlod_job_folder_tests_file
