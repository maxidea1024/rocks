#pragma once

#include "PlantExportRow.h"
#include "PlantExportRun.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class CustomDialog;

} // namespace rocks::ui

namespace rocks::plant {

// 내보내기 창을 여는 재료다. 가리키는 것은 창이 일을 마칠 때까지 산다. from과 onlyNode는 여는
// 동안만 읽는다.
struct PlantExportDialogArgs {
    const ui::Element* from = nullptr;
    SharedPtr<ui::TextShaper> shaper{};
    editor::EditorAssetSession* assets = nullptr;
    PlantGraphSession* session = nullptr;
    WorkerScheduler* scheduler = nullptr;
    AssetId graph{};
    // 0이 아니면 처음에 그 Export 노드만 체크한다.
    Guid onlyNode{};
};

// 식물 그래프에서 내보낼 것을 고르고 내보내는 창이다(Docs/Design/Foliage 21.7절). 열면 모든 Export
// 노드와 Bark Sheet 노드를 계산해 무엇을 쓸지 보이고, Export를 누르면 체크한 것만 쓴다. 모달이라
// 도는 동안 그래프를 고칠 수 없다.
//
// 사용 예:
//   auto dialog = SharedPtr<PlantExportDialog>::TryMake(allocator, allocator);
//   if (auto opened = dialog.Value()->Open(args, Move(onWritten)); !opened) { ... }
//   ...
//   dialog->Update();                    // 프레임마다, NeedsFrames가 참인 동안
//   ...
//   session.Stop();
//   dialog->Release();                   // 그래프 창을 닫을 때
//
// 도는 중에 취소하거나 창의 X를 누르면 하던 에셋을 마친 뒤 닫힌다. 모달이 먼저 사라지면 쓰는
// 중인 그래프와 메시를 고칠 수 있다.
//
// 수명: SharedPtr로 만들고 한 번만 연다. UI 스레드 전용이다.
class PlantExportDialog final : public EnableSharedFromThis<PlantExportDialog> {
public:
    // 내보내기가 끝날 때마다 부른다. items는 부르는 동안만 산다.
    using WrittenCallback = Delegate<void(Span<const PlantExportItem> items, bool isCancelled)>;

    // 단추의 차례다.
    static constexpr int32 ExportButton = 0;
    static constexpr int32 CancelButton = 1;

    explicit PlantExportDialog(Allocator& allocator) noexcept;
    ~PlantExportDialog() noexcept;

    PlantExportDialog(const PlantExportDialog&) = delete;
    PlantExportDialog& operator=(const PlantExportDialog&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번째면 AlreadyExists, 창을 만들거나 열지 못함.
    Result<void> Open(const PlantExportDialogArgs& args, WrittenCallback&& onWritten) noexcept;

    void Update() noexcept;

    // 아직 할 일이 있는지다. 창이 닫혀 있고 이것이 거짓이면 버려도 된다.
    bool NeedsFrames() const noexcept {
        return run_ && run_->IsRunning();
    }

    bool IsOpen() const noexcept;

    // 도는 것을 멈추게 한다. 기다리지 않는다. 세션을 멈추기 전에 부르면 세션이 빨리 멈춘다.
    void Interrupt() noexcept;

    // 일을 멈추고 창을 닫는다. 세션을 멈춘 뒤에 부른다. 두 번 불러도 된다.
    void Release() noexcept;

    // --- 시험용
    ui::CustomDialog* Dialog() const noexcept {
        return dialog_.Get();
    }
    Span<const PlantExportRow> Rows() const noexcept {
        return rows_.View();
    }
    ui::TextLabel* Summary() const noexcept {
        return summary_.Get();
    }

private:
    Result<SharedPtr<ui::Element>> MakeContent() noexcept;
    Result<void> ShowSummary(const Text& text) noexcept;
    // 도는 것의 결과를 줄에 옮긴다.
    Result<void> ShowItems() noexcept;
    Result<PlantExportRow*> RowFor(const PlantExportItem& item) noexcept;
    Result<void> ShowEnd() noexcept;
    void Start() noexcept;
    void Cancel() noexcept;
    void Closed() noexcept;
    // 도는 중이면 멈추게 하고 거짓이다.
    bool CanClose() noexcept;
    // 단추를 지금 할 수 있는 것에 맞춘다.
    void RefreshButtons() noexcept;
    void Report(const Result<void>& shown) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::CustomDialog> dialog_;
    SharedPtr<ui::TextLabel> summary_;
    SharedPtr<ui::VerticalStack> list_;
    Array<PlantExportRow> rows_;
    UniquePtr<PlantExportRun> run_;
    WrittenCallback onWritten_;
    AssetId graph_{};
    Guid onlyNode_{};
    // 지금 도는 것에서 결과를 보인 항목의 수다.
    usize ended_ = 0;
    // 쓰는 중이거나 썼다. 아니면 검사다.
    bool isWriting_ = false;
};

} // namespace rocks::plant
