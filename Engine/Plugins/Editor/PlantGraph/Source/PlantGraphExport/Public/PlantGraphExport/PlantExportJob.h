#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetService.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PlantGraphExport/PlantExporter.h>
#include <PlantGraphExport/PlantExportItem.h>

namespace rocks::plant {

class PlantGraphRunner;

// 식물 그래프를 내보내는 일을 단계로 나눈 것이다(Docs/Design/Foliage 21.7절). 하는 일과 결과는
// ExportPlantGraphs와 같다.
//
// 사용 예:
//   PlantExportJob job(service, &lock, {.scheduler = &scheduler}, items);
//   if (auto started = job.Start(graphs); !started) { ... }
//   while (!job.IsDone()) {
//       if (job.NeedsWork()) {
//           job.Work();                       // 다른 스레드에 맡기고 끝나기를 기다려도 된다
//       } else if (auto step = job.Advance(); !step) {
//           ...                               // 이미 쓴 것은 기록했다
//       }
//   }
//
// 도는 동안 그래프와 쓸 에셋을 다른 곳에서 고치지 않아야 한다. 도중에 부수어도 연 패키지를 닫지만,
// 그러면 이미 쓴 것을 기록하지 못한다. 멈추려면 options.cancel을 취소하고 끝까지 돈다.
//
// 스레드: service의 소유 스레드다. Work만 아무 스레드에서나 부른다. 수명: service, lock, items가 이
// 값보다 오래 살고, 도는 동안 items에 다른 것을 더하지 않는다. items의 allocator는 아무
// 스레드에서나 부를 수 있어야 한다.
class PlantExportJob {
public:
    // lock: 프로젝트의 쓰기 잠금이다. options.isCheck일 때만 null이어도 된다.
    ROCKS_PLANTGRAPHEXPORT_API PlantExportJob(AssetService& service, const AssetDatabaseLock* lock,
                                              const PlantExportOptions& options,
                                              Array<PlantExportItem>& items) noexcept;
    ROCKS_PLANTGRAPHEXPORT_API ~PlantExportJob() noexcept;

    PlantExportJob(const PlantExportJob&) = delete;
    PlantExportJob& operator=(const PlantExportJob&) = delete;

    // 한 번만 부른다. 아직 아무것도 열지 않는다. chosen을 주면 그 Export 노드들과 그것이 쓰는
    // 시트만 내보낸다. 나머지 Export 노드의 결과는 NotChosen이지만, 같은 에셋을 만드는지는 함께
    // 본다. 오류: 두 번째면 AlreadyExists, lock이 없으면 InvalidArgument, 할당 실패.
    ROCKS_PLANTGRAPHEXPORT_API Result<void> Start(Span<const AssetId> graphs,
                                                  Span<const Guid> chosen = {}) noexcept;

    // 시작하지 않았거나 모두 마쳤다.
    ROCKS_PLANTGRAPHEXPORT_API bool IsDone() const noexcept;

    // 다음에 Work를 부를 차례인지다. 아니면 Advance다.
    ROCKS_PLANTGRAPHEXPORT_API bool NeedsWork() const noexcept;

    // 에셋을 만지는 다음 단계를 한다. 오류: 취소하면 Cancelled, 할당 실패. 그때 일은 끝났다.
    // NeedsWork이거나 IsDone이면 NotReady다.
    ROCKS_PLANTGRAPHEXPORT_API Result<void> Advance() noexcept;

    // 계산하는 다음 단계를 한다. 에셋을 만지지 않는다. 오류는 다음 Advance가 돌려준다. NeedsWork가
    // 아니면 아무 일도 없다. runner를 주면 그것이 기억한 결과를 쓴다.
    ROCKS_PLANTGRAPHEXPORT_API void Work(PlantGraphRunner* runner = nullptr) noexcept;

    // 기록을 적었지만 저장하지 않은 그래프다. 저장하지 않은 편집이 이미 있던 것이다. 되돌리기
    // 기록이 있는 쪽은 되돌려도 저장할 것이 남는다고 표시해야 한다.
    Span<const AssetId> UnsavedGraphs() const noexcept;

    // 지금 하는 것의 items의 색인이다. 아직 계획하거나 마쳤으면 items의 크기다.
    ROCKS_PLANTGRAPHEXPORT_API usize CurrentItem() const noexcept;

private:
    class State;

    AssetService& service_;
    const AssetDatabaseLock* lock_;
    PlantExportOptions options_;
    Array<PlantExportItem>& items_;
    UniquePtr<State> state_;
};

} // namespace rocks::plant
