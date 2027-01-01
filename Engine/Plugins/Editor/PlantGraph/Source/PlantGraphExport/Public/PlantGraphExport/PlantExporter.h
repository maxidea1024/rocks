#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetService.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraphExport/PlantExportItem.h>
#include <Task/WorkerScheduler.h>

// 식물 그래프를 메시 에셋으로 내보낸다(Docs/Design/Foliage 19장).
namespace rocks::plant {

struct PlantExportOptions {
    // 내용이 마지막으로 내보낸 것과 같아도 쓴다.
    bool isForced = false;
    // 아무것도 쓰지 않는다.
    bool isCheck = false;
    WorkerScheduler* scheduler = nullptr;
    CancelToken cancel{};
};

// graphs의 Export 노드마다 에셋을 만들고 items 끝에 결과를 하나씩 더한다. Export 노드가 쓰는 Bark
// Sheet 노드의 그림을 먼저 굽고, 그 결과는 같은 그래프의 메시들 앞에 하나씩 더한다. 하나가 실패해도
// 나머지를 계속한다. 여러 노드가 같은 에셋을 만들면 그 노드는 모두 실패한다.
//
// 그래프에는 내보낸 것을 기록한다. 그래프에 저장하지 않은 편집이 없었으면 저장하고, 있었으면
// 저장은 부른 쪽에 맡긴다. 이 호출이 연 패키지는 모두 닫는다.
//
// 사용 예:
//   Array<PlantExportItem> items(allocator);
//   auto done = ExportPlantGraphs(service, &lock, graphs, {.scheduler = &scheduler}, items);
//   for (const PlantExportItem& item : items) { ... item.state ... item.problem ... }
//
// lock: 프로젝트의 쓰기 잠금이다. isCheck일 때만 null이어도 된다.
//
// 오류: lock이 없음 InvalidArgument, 취소하면 Cancelled, 할당 실패. 앞에서 쓴 것은 남는다.
//
// 스레드: service의 소유 스레드다. items의 allocator는 아무 스레드에서나 부를 수 있어야 한다.
ROCKS_PLANTGRAPHEXPORT_API Result<void>
ExportPlantGraphs(AssetService& service, const AssetDatabaseLock* lock, Span<const AssetId> graphs,
                  const PlantExportOptions& options, Array<PlantExportItem>& items) noexcept;

} // namespace rocks::plant
