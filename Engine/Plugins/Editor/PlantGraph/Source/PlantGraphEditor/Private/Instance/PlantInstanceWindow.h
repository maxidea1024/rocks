#pragma once

#include "../Export/PlantExportView.h"
#include "../Graph/PlantGraphMessages.h"
#include "../Session/PlantGraphSession.h"
#include "../Session/PlantPlanSources.h"
#include "../Window/PlantEditorWindow.h"
#include "PlantInstanceEditing.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <Object/AssetId.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::ui {

class CommandSet;
class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class EditDocument;
class EditorAssetSession;
class EditorNotifications;
class EditorViewportModuleApi;
class MessageLogListView;
class ShellExtensions;
struct AssetEditorArgs;
struct PanelSelfCheckContext;

} // namespace rocks::editor

namespace rocks::plant {

class PlantGraphNavigator;
class PlantGraphNodeRegistry;
class PlantInstanceLayout;

// 창 하나를 지을 재료다. 포인터가 가리키는 것은 창 내용의 Release까지 산다.
struct PlantInstanceWindowArgs {
    const editor::AssetEditorArgs* editor = nullptr;
    // 세부 정보의 내용을 만드는 곳이다.
    editor::ShellExtensions* extensions = nullptr;
    // 그래프 편집기와 같은 명령 셋이다.
    SharedPtr<ui::CommandSet> commandSet;
    const PlantGraphNodeRegistry* nodes = nullptr;
    // 식물 계산을 나눌 worker다. null이면 한 스레드로 계산한다.
    WorkerScheduler* scheduler = nullptr;
    // 그래프를 여는 곳이다. 없으면 Open Graph가 꺼진다.
    editor::AssetKindRegistry* kinds = nullptr;
    // 없으면 Preview Scene Settings 탭이 없다.
    editor::EditorViewportModuleApi* viewports = nullptr;
    // 내보낸 결과를 알리는 곳이다. 없으면 알리지 않는다.
    editor::EditorNotifications* notifications = nullptr;
    // Messages의 줄이 그래프의 창을 여는 것이다. 없으면 열지 않는다.
    const PlantGraphNavigator* navigator = nullptr;
};

// 식물 그래프 인스턴스 편집기의 창 내용이다(Docs/Design/Foliage 21.9절): 왼쪽 미리보기, 오른쪽 값의
// 목록, 그 아래 Messages다. 그래프의 첫 Export 노드를 이 인스턴스의 값으로 계산해 보인다.
//
// 사용 예(편집기 공장):
//   auto window = SharedPtr<PlantInstanceWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build(args); !built) { ... }
//   content.element = SharedPtr<ui::Element>(window.Value()->Docks());
//   content.release = ...;   // window->Release()
//
// 수명은 PlantGraphWindow와 같다. UI 스레드 전용이다.
class PlantInstanceWindow final : public PlantEditorWindow {
public:
    explicit PlantInstanceWindow(Allocator& allocator) noexcept;
    ~PlantInstanceWindow() noexcept override;

    // 오류: 재료가 모자람 InvalidArgument, 탭과 세션 만들기의 오류. 실패하면 지은 것을 놓는다.
    // 그래프가 없거나 열지 못하는 것은 오류가 아니다.
    Result<void> Build(const PlantInstanceWindowArgs& args) noexcept;

    // 도는 계산이 끝나기를 기다리고 미리보기를 놓는다. 두 번 불러도 된다.
    void Release() noexcept;

    void Update() noexcept override;
    bool NeedsFrames() const noexcept override;
    bool SelfCheck(const editor::PanelSelfCheckContext& context) noexcept override;

    const PlantGraphSession* Session() const noexcept {
        return session_.Get();
    }

    const PlantExportView& Exporting() const noexcept {
        return exporting_;
    }

    const PlantGraphMessages* Messages() const noexcept {
        return messages_.Get();
    }

private:
    Result<void> BuildDetails(const PlantInstanceWindowArgs& args) noexcept;
    Result<void> BuildMessages(const PlantInstanceWindowArgs& args) noexcept;
    Result<void> BuildDocks(const PlantInstanceWindowArgs& args) noexcept;
    Result<void> BuildCommands(const PlantInstanceWindowArgs& args) noexcept;
    Result<void> BuildSession(const PlantInstanceWindowArgs& args) noexcept;

    Result<void> MakePlan(PlantGraphPlan& plan, Array<PlantGraphProblem>& problems) noexcept;
    // 쓰는 메시나 그림이 바뀌었으면 다시 계산하게 한다.
    void FollowAssets() noexcept;
    // 인스턴스나 그래프가 바뀌었으면 다시 계산하고 값의 줄을 맞춘다.
    void FollowValues() noexcept;
    void ShowProblems() noexcept;
    void Regenerate() noexcept;
    bool CanOpenGraph() const noexcept;
    void OpenGraph() noexcept;

    const PlantGraphNodeRegistry* nodes_ = nullptr;
    editor::EditorAssetSession* assets_ = nullptr;
    editor::EditDocument* document_ = nullptr;
    editor::AssetKindRegistry* kinds_ = nullptr;
    AssetId asset_{};
    PlantInstanceEditing editing_;
    SharedPtr<PlantInstanceLayout> layout_;
    // 내용이 배치를 빌리므로 내용보다 먼저 만든다.
    editor::InspectorInstanceLayout layouts_[1];
    editor::AssetDetailsContent details_;
    UniquePtr<PlantGraphMessages> messages_;
    SharedPtr<editor::MessageLogListView> messagesView_;
    UniquePtr<PlantPlanSources> sources_;
    UniquePtr<PlantGraphSession> session_;
    PlantExportView exporting_;
    // 명령 목록이 창보다 오래 살 수 있어 함께 쥔다. Release 뒤에는 거짓이다.
    SharedPtr<bool> isOpen_;
    uint64 assetRevision_ = 0;
    uint64 shownProblems_ = 0;
    uint64 shownNotes_ = 0;
    // 끌기가 끝나면 줄을 다시 짓는다.
    bool areRowsStale_ = false;
    bool isValueDragged_ = false;
    bool released_ = false;
};

} // namespace rocks::plant
