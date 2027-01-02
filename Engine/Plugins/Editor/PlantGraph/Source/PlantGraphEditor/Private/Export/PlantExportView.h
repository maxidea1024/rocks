#pragma once

#include "PlantExportDialog.h"

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class EditorNotifications;

} // namespace rocks::editor

namespace rocks::plant {

// 그래프 창과 인스턴스 창이 쥐는 내보내기다(Docs/Design/Foliage 21.7절). 창을 열고, 도는 것을
// 나아가게 하고, 결과를 알림과 Messages에 보일 글로 만든다.
//
// 사용 예:
//   PlantExportView exporting(allocator);
//   exporting.Connect({.from = canvas, .shaper = shaper, .assets = assets, .session = session,
//                      .scheduler = scheduler, .notifications = notifications, .graph = asset});
//   if (exporting.CanOpen()) { exporting.Open({}); }
//   ...
//   exporting.Update();                  // 프레임마다
//   ...
//   session.Stop();
//   exporting.Release();
//
// UI 스레드 전용이다.
class PlantExportView {
public:
    // 가리키는 것은 Release까지 산다. notifications와 graphOf는 없어도 된다.
    struct Args {
        // 내보내기 창은 이 요소의 창 위에 열린다.
        SharedPtr<ui::Element> from{};
        // 노드가 든 그래프다. Messages의 줄이 노드로 갈 때 쓴다.
        Delegate<Guid(Guid node)> graphOf{};
        SharedPtr<ui::TextShaper> shaper{};
        editor::EditorAssetSession* assets = nullptr;
        PlantGraphSession* session = nullptr;
        WorkerScheduler* scheduler = nullptr;
        editor::EditorNotifications* notifications = nullptr;
        // 내보낼 PlantGraph나 PlantGraphInstance다.
        AssetId graph{};
    };

    explicit PlantExportView(Allocator& allocator) noexcept;
    ~PlantExportView() noexcept;

    PlantExportView(const PlantExportView&) = delete;
    PlantExportView& operator=(const PlantExportView&) = delete;

    void Connect(Args&& args) noexcept;

    // 이었고 앞의 내보내기가 끝났는지다.
    bool CanOpen() const noexcept;

    // 내보내기 창을 연다. onlyNode가 0이 아니면 그 Export 노드만 체크한다. 열지 못하면 알림을
    // 띄운다.
    void Open(Guid onlyNode) noexcept;

    void Update() noexcept;

    bool NeedsFrames() const noexcept {
        return dialog_ && dialog_->NeedsFrames();
    }

    // 세션을 멈춘 뒤에 부른다. 두 번 불러도 된다.
    void Release() noexcept;

    // 도는 내보내기를 멈추게 한다. 기다리지 않는다.
    void Interrupt() noexcept;

    // 마지막 내보내기의 실패와 경고다.
    Span<const nodegraph::GraphDiagnostic> Notes() const noexcept {
        return notes_.items.View();
    }

    // Notes가 바뀔 때마다 는다.
    uint64 NotesRevision() const noexcept {
        return notesRevision_;
    }

    void ClearNotes() noexcept;

    // --- 시험용
    PlantExportDialog* Dialog() const noexcept {
        return dialog_.Get();
    }

private:
    Result<void> TryOpen(Guid onlyNode) noexcept;
    void HandleWritten(Span<const PlantExportItem> items, bool isCancelled) noexcept;
    Result<void> KeepNotes(Span<const PlantExportItem> items, bool isCancelled) noexcept;
    void Notify(Span<const PlantExportItem> items, bool isCancelled) noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<PlantExportDialog> dialog_;
    nodegraph::GraphDiagnosticList notes_;
    uint64 notesRevision_ = 0;
};

} // namespace rocks::plant
