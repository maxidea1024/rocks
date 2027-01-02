// 내보내기를 단계로 나눠 도는 시험이다(Docs/Design/Foliage 21.7절).
#include "PlantExportProject.h"

#include <Core/CancelToken.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraphExport/PlantExportJob.h>
#include <PlantGraphTools/Graph/PlantGraphRunner.h>
#include <Platform/Thread.h>

namespace rocks::test::plant_export {

namespace PlantExportJobTests_cpp {

namespace {

using namespace plant;

bool IsOpen(PlantExportProject& project, AssetId id) noexcept {
    return project.service->Packages().Find(id) != nullptr;
}

// 계산을 새 스레드에 맡기고 끝나기를 기다린다.
bool WorkElsewhere(PlantExportJob& job) noexcept {
    platform::Thread thread;
    const auto work = [](void* self) noexcept { static_cast<PlantExportJob*>(self)->Work(); };
    return thread.Start(work, &job) == platform::ThreadStatus::Success &&
           thread.Join() == platform::ThreadStatus::Success;
}

// 그래프 하나를 끝까지 내보낸다. between은 단계 사이마다 부른다.
template <class Between>
Result<void> RunJob(PlantExportJob& job, Between&& between) noexcept {
    while (!job.IsDone()) {
        if (job.NeedsWork()) {
            if (!WorkElsewhere(job)) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        } else if (auto step = job.Advance(); !step) {
            return step;
        }

        between();
    }

    return Result<void>::Success();
}

} // namespace

// 계산을 다른 스레드에 맡겨도 된다. 단계 사이에 남이 연 패키지는 닫지 않고, 제가 연 것은 모두
// 닫는다.
TEST(PlantExportJob_LeavesPackagesOthersOpened) {
    PlantExportProject project("plant-export-job");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    const AssetId graph = project.Id(OakPath);
    // 이 나무가 쓰지 않는 에셋이다.
    constexpr StringView Pine = "/Game/Trees/Pine";
    project.Put(Pine, tree);
    const AssetId other = project.Id(Pine);
    PlantExportJob job(*project.service, &project.lock, {}, project.items);
    CHECK(job.IsDone() && !job.NeedsWork());
    CHECK(job.Advance().Error() == ErrorCode::NotReady);
    REQUIRE(job.Start({&graph, 1}));
    CHECK(job.Start({&graph, 1}).Error() == ErrorCode::AlreadyExists);
    CHECK(!job.IsDone() && !IsOpen(project, graph));
    usize works = 0;
    bool hasShownItem = false;
    REQUIRE(RunJob(job, [&]() noexcept {
        works += job.NeedsWork() ? 1 : 0;
        hasShownItem = hasShownItem || job.CurrentItem() == 0;
        if (works == 1 && !IsOpen(project, other)) {
            CHECK(job.Advance().Error() == ErrorCode::NotReady);
            (void)project.Open(Pine);
        }
    }));
    // 계산과 내용 만들기다.
    CHECK(works == 2 && hasShownItem);
    REQUIRE(project.Item().state == PlantExportState::Written);
    CHECK(IsOpen(project, other) && !IsOpen(project, graph));
    Array<AssetId> open(project.env.allocator);
    CHECK(project.service->Packages().CollectOpen(open) && open.Size() == 1);
    project.Reopen();
    project.Read<PlantGraph>(OakPath, [&](const PlantGraph& value) noexcept {
        CHECK(value.exports.Size() == 1 && value.exports[0].mesh.asset == project.Item().mesh);
    });
}

// 도중에 취소하면 앞에서 쓴 것은 남고 기록도 남는다. 다음에 내보내면 이어서 쓴다.
TEST(PlantExportJob_KeepsWhatWasWrittenWhenCancelled) {
    PlantExportProject project("plant-export-job-cancel");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("First"));
    });
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Second"));
    });
    project.Put(OakPath, tree);
    const AssetId graph = project.Id(OakPath);
    auto cancel = CancelSource::Create(project.env.allocator);
    REQUIRE(cancel);
    PlantExportOptions options;
    options.cancel = cancel.Value().Token();
    PlantExportJob job(*project.service, &project.lock, options, project.items);
    REQUIRE(job.Start({&graph, 1}));
    const auto ran = RunJob(job, [&]() noexcept {
        if (!project.items.IsEmpty() && project.items[0].state == PlantExportState::Written) {
            cancel.Value().Cancel();
        }
    });
    CHECK(ran.Error() == ErrorCode::Cancelled && job.IsDone());
    REQUIRE(project.items.Size() == 2);
    CHECK(project.Item(0).state == PlantExportState::Written);
    CHECK(project.Item(1).state == PlantExportState::Failed);
    CHECK(project.Has("/Game/Trees/First") && !project.Has("/Game/Trees/Second"));
    CHECK(!IsOpen(project, graph));
    project.Reopen();
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Unchanged);
    CHECK(project.Item(1).state == PlantExportState::Written);
}

// 고른 노드만 내보낸다. 고르지 않은 노드의 메시와 기록은 그대로다.
TEST(PlantExportJob_ExportsTheChosenNodes) {
    PlantExportProject project("plant-export-job-chosen");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("First"));
    });
    const Guid second = tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Second"));
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Third"));
    });
    project.Put(OakPath, tree);
    project.items.Clear();
    const AssetId graph = project.Id(OakPath);
    PlantExportOptions options;
    options.isForced = true;
    PlantExportJob job(*project.service, &project.lock, options, project.items);
    REQUIRE(job.Start({&graph, 1}, {&second, 1}));
    REQUIRE(RunJob(job, []() noexcept {}));
    REQUIRE(project.items.Size() == 3);
    CHECK(project.Item(0).state == PlantExportState::NotChosen);
    CHECK(project.Item(1).state == PlantExportState::Written);
    CHECK(project.Item(2).state == PlantExportState::NotChosen &&
          !project.Has("/Game/Trees/Third"));
    project.Reopen();
    project.Read<PlantGraph>(
        OakPath, [](const PlantGraph& value) noexcept { CHECK(value.exports.Size() == 2); });
}

// 남의 실행기를 주면 기억한 결과를 쓴다. 끝내지 않고 부수어도 연 패키지를 닫는다.
TEST(PlantExportJob_SharesResultsAndClosesWhenDropped) {
    PlantExportProject project("plant-export-job-runner");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    const AssetId graph = project.Id(OakPath);
    PlantGraphRunner runner(project.env.allocator);
    PlantExportOptions options;
    options.isCheck = true;
    for (uint32 round = 0; round < 2; ++round) {
        project.items.Clear();
        PlantExportJob job(*project.service, nullptr, options, project.items);
        REQUIRE(job.Start({&graph, 1}));
        while (!job.IsDone()) {
            if (job.NeedsWork()) {
                job.Work(&runner);
            } else {
                REQUIRE(job.Advance());
            }
        }

        CHECK(project.Item().state == PlantExportState::Planned);
    }

    project.items.Clear();
    {
        PlantExportJob job(*project.service, nullptr, options, project.items);
        REQUIRE(job.Start({&graph, 1}));
        while (!job.NeedsWork()) {
            REQUIRE(job.Advance());
        }

        CHECK(IsOpen(project, graph));
    }

    CHECK(!IsOpen(project, graph));
    PlantExportJob unlocked(*project.service, nullptr, {}, project.items);
    CHECK(unlocked.Start({&graph, 1}).Error() == ErrorCode::InvalidArgument);
}

} // namespace PlantExportJobTests_cpp

} // namespace rocks::test::plant_export
