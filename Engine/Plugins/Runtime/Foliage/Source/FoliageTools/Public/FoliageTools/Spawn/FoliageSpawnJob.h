#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <FoliageTools/Spawn/FoliageSpawnDifference.h>
#include <FoliageTools/Spawn/FoliageSpawnProgress.h>
#include <FoliageTools/Stroke/FoliagePaintSettings.h>
#include <FoliageTools/Stroke/FoliageStrokeOutcome.h>
#include <FoliageTools/Stroke/FoliageStroke.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class FoliageChangeSink;
class FoliageInstanceSearch;
class FoliageSpawnSource;
class WorkerScheduler;
class World;

// 볼륨들을 다시 뿌리는 일 하나다(Docs/Design/Foliage 13.8절). 여러 프레임에 걸쳐 숲을 자라게 하고
// 땅에서 자리를 찾는다. Apply를 부르기 전에는 레벨을 바꾸지 않으므로 언제 없애도 된다. 볼륨과
// 에셋의 값은 시작할 때 뜬 사본이다.
//
// 사용 예:
//   auto job = FoliageSpawnJob::Begin(world, source, volumes, settings, &scheduler);
//   // 프레임마다:
//   auto stage = job.Value().Tick(8'000'000);
//   if (stage && stage.Value() == FoliageSpawnStage::Ready) {
//       auto difference = job.Value().Compare(sink);
//       if (difference && !difference.Value().IsEmpty()) {
//           auto planted = job.Value().Apply(sink, search, difference.Value());
//       }
//   }
//
// 옮겨 간 객체에는 대입과 소멸만 할 수 있다.
//
// 수명: world, source, scheduler를 빌린다. 없앨 때 도는 일을 취소하고 끝나기를 잠깐 기다린다.
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageSpawnJob {
public:
    // volumes는 서로 다른 FoliageVolume이다. settings는 gridSize, runtimeGrid, worldLayers만 쓴다.
    // scheduler가 null이면 계산도 Tick이 한다. 답은 같다. 오류: volumes가 비었거나 겹침, 볼륨에
    // 안쪽이 없음, spawner가 없음, settings의 gridSize가 범위 밖 InvalidArgument, 볼륨이 아님,
    // 할당 실패.
    static Result<FoliageSpawnJob> Begin(World& world, FoliageSpawnSource& source,
                                         Span<const ObjectHandle> volumes,
                                         const FoliagePaintSettings& settings,
                                         WorkerScheduler* scheduler) noexcept;

    ~FoliageSpawnJob() noexcept;
    FoliageSpawnJob(FoliageSpawnJob&& other) noexcept;
    FoliageSpawnJob& operator=(FoliageSpawnJob&& other) noexcept;
    FoliageSpawnJob(const FoliageSpawnJob&) = delete;
    FoliageSpawnJob& operator=(const FoliageSpawnJob&) = delete;

    // budget(ns)쯤 일한다. 적어도 한 걸음은 간다. 0이면 한 걸음만 간다. 오류면 Stopped가 되고 그
    // 뒤로 같은 오류를 준다: spawner에 종류가 없음 InvalidArgument, 볼륨이 지워짐 Cancelled, 숲이
    // 너무 큼 CapacityExceeded, source의 오류, 할당 실패. 에셋 하나의 탓이면 Problem이 그것이다.
    Result<FoliageSpawnStage> Tick(uint64 budget) noexcept;

    // 자리를 찾는 일을 처음부터 다시 한다. 땅이 바뀌었을 때 부른다. 아직 거기까지 가지 않았으면
    // 아무 일도 없다.
    void RestartPlacing() noexcept;

    // 그만둔다. 그 뒤의 Tick은 Cancelled다.
    void Cancel() noexcept;

    FoliageSpawnProgress Progress() const noexcept;

    // Tick의 오류가 에셋 하나의 탓이면 그것이다. 숲이 너무 크면 가장 많이 심긴 종류다. 아니면
    // 0이다.
    const AssetId& Problem() const noexcept;

    // 지금 레벨과의 차이다. Ready일 때만 부른다. maxPlants는 심고 난 World에 둘 식생의 한도다.
    // 장치의 장면 한도가 더 작으면 그것이다. 오류: 아직 Ready가 아님 NotReady, 한도를 넘음
    // CapacityExceeded, FoliageSpawnDifference::Make의 오류.
    Result<FoliageSpawnDifference>
    Compare(FoliageChangeSink& sink, usize maxPlants = FoliageStroke::MaxFillInstances) noexcept;

    // difference만큼 지우고 심고 sink에 기록한다. difference는 방금 Compare가 준 것이다.
    // 오류(레벨은 그대로다): 아직 Ready가 아님 NotReady, FoliageStroke의 오류.
    Result<FoliageStrokeOutcome> Apply(FoliageChangeSink& sink, FoliageInstanceSearch& search,
                                       const FoliageSpawnDifference& difference) noexcept;

private:
    struct State;

    explicit FoliageSpawnJob(UniquePtr<State>&& state) noexcept;

    UniquePtr<State> state_;
};

// volumes가 심은 식생을 모두 지우고 기록한다. 지운 것이 없으면 아무것도 기록하지 않는다. settings는
// FoliageStroke의 것이다. 오류(레벨은 그대로다): FoliageSpawnDifference::Make와 FoliageStroke의
// 오류.
ROCKS_FOLIAGETOOLS_API Result<FoliageStrokeOutcome>
ClearFoliageVolumes(World& world, FoliageChangeSink& sink, FoliageInstanceSearch& search,
                    Span<const ObjectHandle> volumes) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
