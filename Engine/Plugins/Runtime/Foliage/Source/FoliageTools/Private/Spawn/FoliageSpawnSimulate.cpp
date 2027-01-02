// 숲을 읽고 worker에서 자라게 하기(Docs/Design/Foliage 13.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnJobState.h"

#include <Core/Function.h>
#include <Core/Move.h>

namespace rocks {

FoliageSpawnJob::State::~State() noexcept {
    cancel.Cancel();
    for (const UniquePtr<FoliageSpawnWork>& work : works) {
        if (!work->handle.IsValid()) {
            continue;
        }

        // 아직 시작하지 않은 일은 빼고, 도는 일은 취소를 보고 끝나기를 기다린다.
        if (auto revoked = work->handle.TryRevoke(); !revoked || !revoked.Value()) {
            (void)work->handle.Wait();
        }
    }
}

Result<bool> FoliageSpawnJob::State::Prepare() noexcept {
    using Out = Result<bool>;
    // 하나가 아직이어도 나머지를 함께 읽기 시작하게 모두 묻는다.
    bool isReady = true;
    for (const UniquePtr<FoliageSpawnForest>& forest : forests) {
        auto loaded = forest->Load(source, problem);
        if (!loaded) {
            return loaded;
        }

        isReady = isReady && loaded.Value();
    }

    // 모든 숲의 값을 한 프레임에 뜬다. 먼저 읽힌 숲이 옛 값을 쓰지 않는다.
    for (usize index = 0; index < forests.Size() && isReady; ++index) {
        auto captured = forests[index]->Capture(source, problem);
        if (!captured) {
            return captured;
        }

        isReady = captured.Value();
    }

    if (!isReady) {
        return Out::Success(false);
    }

    for (usize index = 0; index < areas.Size(); ++index) {
        FoliageSpawnForest& forest = *forests[areas[index].forest];
        Array<uint32> needed(FoliageAllocator());
        if (auto added = AppendFoliageVariants(forest.plan, areas[index].volume.box.Area(), needed);
            !added) {
            return Out::Failure(added.Error());
        }

        for (const uint32 variant : needed) {
            if (!forest.variants.Contains(variant)) {
                if (auto added = forest.variants.TryPushBack(variant); !added) {
                    return Out::Failure(added.Error());
                }
            }
        }

        planted[index].types = forest.paints.View();
    }

    stage = FoliageSpawnStage::Simulating;
    return Out::Success(true);
}

Result<bool> FoliageSpawnJob::State::Simulate() noexcept {
    auto harvested = HarvestOne();
    if (!harvested || harvested.Value()) {
        return harvested;
    }

    auto launched = LaunchOne();
    if (!launched || launched.Value()) {
        return launched;
    }

    if (!works.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    stage = FoliageSpawnStage::WaitingForGround;
    return Result<bool>::Success(true);
}

Result<bool> FoliageSpawnJob::State::LaunchOne() noexcept {
    const usize limit = scheduler != nullptr ? scheduler->Stats().workerCount : 0;
    usize running = 0;
    for (const UniquePtr<FoliageSpawnWork>& work : works) {
        // 끝났지만 앞의 것을 기다리는 일은 worker를 쓰지 않는다.
        const auto status = work->handle.Status();
        running += status && status.Value().state == WorkerTaskState::Succeeded ? 0 : 1;
    }

    if (running >= (limit > 0 ? limit : 1)) {
        return Result<bool>::Success(false);
    }

    for (const UniquePtr<FoliageSpawnForest>& forest : forests) {
        if (forest->launched < forest->variants.Size()) {
            return Launch(*forest, forest->variants[forest->launched], FoliageSpawnWork::NoArea);
        }
    }

    for (usize index = 0; index < areas.Size(); ++index) {
        // 이어 붙이는 일은 타일 모음을 혼자 쓴다.
        FoliageSpawnForest& forest = *forests[areas[index].forest];
        if (!areas[index].isLaunched && !forest.isJoining &&
            forest.simulated == forest.variants.Size()) {
            return Launch(forest, 0, index);
        }
    }

    return Result<bool>::Success(false);
}

Result<bool> FoliageSpawnJob::State::Launch(FoliageSpawnForest& forest, uint32 variant,
                                            usize target) noexcept {
    using Out = Result<bool>;
    auto made = UniquePtr<FoliageSpawnWork>::TryMake(FoliageAllocator());
    if (!made) {
        return Out::Failure(made.Error());
    }

    FoliageSpawnWork* const work = made.Value().Get();
    work->forest = &forest;
    work->variant = variant;
    work->area = target;
    work->cancel = cancel.Token();
    if (target != FoliageSpawnWork::NoArea) {
        work->square = areas[target].volume.box.Area();
    }

    // 낸 뒤에는 실패하지 않게 자리를 먼저 잡는다.
    if (auto pushed = works.TryPushBack(Move(made.Value())); !pushed) {
        return Out::Failure(pushed.Error());
    }

    if (scheduler != nullptr) {
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            FoliageAllocator(), [work](WorkerTaskContext&) noexcept { work->Run(); });
        if (!body) {
            (void)works.TryPopBack();
            return Out::Failure(body.Error());
        }

        // 다른 일이 자리를 다 쓰고 있어도 받게 한다. 한 번에 내는 수는 worker의 수를 넘지 않는다.
        WorkerSubmitOptions options;
        options.queueBeyondLimit = true;
        auto submitted = scheduler->Submit(Move(body.Value()), {}, options);
        if (!submitted) {
            (void)works.TryPopBack();
            return Out::Failure(submitted.Error());
        }

        work->handle = Move(submitted.Value());
    } else {
        work->Run();
    }

    if (target == FoliageSpawnWork::NoArea) {
        ++forest.launched;
    } else {
        forest.isJoining = true;
        areas[target].isLaunched = true;
    }

    return Out::Success(true);
}

Result<bool> FoliageSpawnJob::State::HarvestOne() noexcept {
    using Out = Result<bool>;
    if (works.IsEmpty()) {
        return Out::Success(false);
    }

    // 낸 차례대로만 거둔다. worker의 속도에 따라 알리는 오류와 종류가 달라지지 않는다.
    FoliageSpawnWork& work = *works[0];
    if (work.handle.IsValid()) {
        auto status = work.handle.Status();
        if (!status) {
            return Out::Failure(status.Error());
        }

        const WorkerTaskState state = status.Value().state;
        if (state == WorkerTaskState::Cancelled || state == WorkerTaskState::Failed) {
            // scheduler가 닫혔다.
            return Out::Failure(ErrorCode::Cancelled);
        }

        if (state != WorkerTaskState::Succeeded) {
            return Out::Success(false);
        }
    }

    if (auto taken = Harvest(work); !taken) {
        return Out::Failure(taken.Error());
    }

    (void)works.TryRemoveAt(0);
    return Out::Success(true);
}

Result<void> FoliageSpawnJob::State::Harvest(FoliageSpawnWork& work) noexcept {
    FoliageSpawnForest& forest = *work.forest;
    if (work.error != ErrorCode::None) {
        if (work.crowdedType < forest.plan.types.Size()) {
            problem = forest.plan.types[work.crowdedType].asset;
        }

        return Result<void>::Failure(work.error);
    }

    if (work.area == FoliageSpawnWork::NoArea) {
        ++forest.simulated;
        auto inserted = forest.tiles->Insert(work.variant, Move(work.tile));
        if (!inserted) {
            if (const auto crowded = forest.tiles->CrowdedType()) {
                problem = forest.plan.types[*crowded].asset;
            }
        }

        return inserted;
    }

    forest.isJoining = false;
    areas[work.area].spots = Move(work.spots);
    areas[work.area].isJoined = true;
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
