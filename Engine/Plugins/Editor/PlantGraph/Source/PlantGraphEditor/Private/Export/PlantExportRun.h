#pragma once

#include <Base/Guid.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetWriteScope.h>
#include <Object/AssetId.h>
#include <PlantGraphExport/PlantExportItem.h>
#include <PlantGraphExport/PlantExportJob.h>

namespace rocks {

class WorkerScheduler;

namespace editor {

class EditorAssetSession;

} // namespace editor

} // namespace rocks

namespace rocks::plant {

class PlantGraphSession;

// 식물 그래프의 내보내기를 프레임마다 한 단계씩 나아가게 한다(Docs/Design/Foliage 21.7절). 에셋은
// UI 스레드에서 만지고 계산은 미리보기의 스레드를 빌린다. 화면을 모른다.
//
// 사용 예:
//   PlantExportRun run(allocator, assets, session, &scheduler);
//   if (auto started = run.Start(PlantExportRun::Kind::Check, graph, {}); !started) { ... }
//   ...
//   if (run.Update()) { ShowRows(run.Items()); }      // 프레임마다
//   if (!run.IsRunning()) { ... run.Error() ... }
//
// 도는 동안 그래프와 쓸 에셋을 고치지 않아야 한다.
//
// UI 스레드 전용이다. 수명: assets, session, scheduler가 이 값보다 오래 산다. session은 이 값보다
// 먼저 멈춰도 된다(Finish를 보라).
class PlantExportRun {
public:
    enum class Kind : uint8 {
        // 아무것도 쓰지 않고 무엇을 만들지만 본다.
        Check,
        // 도는 동안 프로젝트의 쓰기 잠금을 쥔다.
        Write
    };

    PlantExportRun(Allocator& allocator, editor::EditorAssetSession& assets,
                   PlantGraphSession& session, WorkerScheduler* scheduler = nullptr) noexcept;
    ~PlantExportRun() noexcept;

    PlantExportRun(const PlantExportRun&) = delete;
    PlantExportRun& operator=(const PlantExportRun&) = delete;

    // graph를 내보내기 시작한다. 앞의 결과는 버린다. chosen을 주면 그 Export 노드만이다.
    // isForced면 바뀐 것이 없어도 쓴다. 오류: 도는
    // 중이면 Busy, 다른 프로그램이 프로젝트를 쓰고 있으면 Busy, 할당 실패.
    Result<void> Start(Kind kind, AssetId graph, Span<const Guid> chosen,
                       bool isForced = false) noexcept;

    // 멈추게 한다. 쓰던 에셋 하나는 마치고, 쓴 것을 기록한 뒤 끝난다. 그때까지 Update를 부른다.
    void Cancel() noexcept;

    // 할 수 있는 만큼 한 단계 나아간다. 무엇이든 바뀌었으면 참이다.
    bool Update() noexcept;

    // 멈추게 하고 이 자리에서 끝낸다. 도는 중에 창을 닫을 때, 세션을 멈춘 뒤에 부른다.
    void Finish() noexcept;

    bool IsRunning() const noexcept {
        return static_cast<bool>(job_);
    }

    bool IsCancelled() const noexcept {
        return isCancelled_;
    }

    // 지금 하는 Items의 자리다. 계획하는 중이거나 도는 것이 없으면 Items의 크기다.
    usize CurrentItem() const noexcept;

    // 도는 동안에는 앞에서부터 하나씩 늘고 채워진다. 마지막 것은 아직 끝나지 않았을 수 있다.
    Span<const PlantExportItem> Items() const noexcept {
        return items_.View();
    }

    // 항목으로 나타낼 수 없는 실패다. 취소는 여기에 오지 않는다.
    ErrorCode Error() const noexcept {
        return error_;
    }

private:
    // 되돌리기 기록이 그래프의 새 기록을 잃지 않게 한다.
    void MarkUnsavedGraphs() noexcept;
    void End(ErrorCode error) noexcept;

    Allocator& allocator_;
    editor::EditorAssetSession& assets_;
    PlantGraphSession& session_;
    WorkerScheduler* scheduler_;
    // job_이 잠금과 items_를 빌리므로 job_보다 오래 산다.
    editor::AssetWriteScope scope_;
    Array<PlantExportItem> items_;
    CancelSource cancel_;
    UniquePtr<PlantExportJob> job_;
    ErrorCode error_ = ErrorCode::None;
    bool isCancelled_ = false;
    // 계산을 세션의 스레드에 맡기고 아직 받지 않았다.
    bool isWaiting_ = false;
};

} // namespace rocks::plant
