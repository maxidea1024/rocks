#pragma once

#include "AnimationCompositionSectionCommands.h"
#include "AnimationCompositionSegmentCommands.h"
#include "AnimationCompositionSlotCommands.h"
#include "AnimationCompositionWorkspace.h"

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <ToolElements/Time/TrackItem.h>

namespace rocks::ui {

class CommandList;
class CommandSet;
class Element;
struct KeyEvent;
class MenuBuilder;
struct PointerEvent;
struct TrackHit;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCurveCommands;
class AnimationEventCommands;
class EditorCommands;
class ShellAssetBrowsing;

// 이 편집기의 명령 셋에 Zoom to Fit, 미리 보기의 재생, "Apply to Asset"을 정의한다. 오류: 명령
// 정의의 오류.
Result<void> DefineAnimationCompositionCommands(ui::CommandSet& set, Allocator& allocator) noexcept;

// 컴포지션 타임라인의 단축키, 오른쪽 메뉴, 이름 팝업, 두 번 누르기다(Docs/Design/
// AnimationComposition 13.14.6절 — UE FAnimTimelineTrack_Montage, SMontageEditor). 단축키는 트랙이
// 초점을 가졌을 때만 듣는다. 메뉴 항목이 창보다 오래 남을 수 있어 약하게 가리킨다. UI 스레드
// 전용이다.
//
// 사용 예:
//   auto commands = SharedPtr<AnimationCompositionCommands>::TryMake(allocator, allocator);
//   (void)commands.Value()->Start({.workspace = Move(workspace), .shell = &shell,
//                                  .browsing = &browsing, .openAsset = ...});
//   ...
//   commands.Value()->Release();   // edits와 트랙을 놓기 전에
class AnimationCompositionCommands final
    : public EnableSharedFromThis<AnimationCompositionCommands> {
public:
    using AssetHandler = Delegate<void(AssetId)>;

    // 포인터는 Release까지 산다. shell은 Start 동안만 읽지만 그 셋과 단축키는 이 객체보다 오래
    // 산다. 공용 편집 셋이 없으면 그 명령이 없다(Warning).
    struct StartArgs {
        AnimationCompositionWorkspace workspace{};
        const EditorCommands* shell = nullptr;
        // Replace Animation의 목록이다. null이면 그 항목이 꺼진다.
        ShellAssetBrowsing* browsing = nullptr;
        // 세그먼트의 클립을 연다, Asset Browser에서 보인다. 없으면 그 항목이 꺼진다.
        AssetHandler openAsset{};
        AssetHandler browseAsset{};
        // 자식의 부모를 연다, Asset Browser에서 보인다. 없으면 그 항목이 꺼진다.
        AssetHandler openParent{};
        AssetHandler browseParent{};
        // 번호의 커브를 Curve Editor에서 연다. 없으면 Edit Curve가 없다.
        Delegate<void(uint32)> editCurve{};
    };

    explicit AnimationCompositionCommands(Allocator& allocator) noexcept;
    ~AnimationCompositionCommands() noexcept;

    AnimationCompositionCommands(const AnimationCompositionCommands&) = delete;
    AnimationCompositionCommands& operator=(const AnimationCompositionCommands&) = delete;

    // 타임라인에 키, 오른쪽 클릭, 두 번 누르기, 줄의 메뉴를 단다. 오류: 재료가 모자람
    // InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> Start(StartArgs&& args) noexcept;
    // 처리기를 떼고 열린 메뉴와 물음을 닫는다. 그 뒤에는 모든 명령이 꺼진다. StartArgs의 처리기
    // 안에서 불러도 된다(창을 닫는 Open Asset).
    void Release() noexcept;

    // command는 공용 편집 명령이나 이 편집기의 명령이다.
    bool CanRun(Guid command) const noexcept;
    // 꺼진 명령이면 아무것도 하지 않는다. fromMenu면 메뉴를 연 자리에 붙인다.
    void Run(Guid command, bool fromMenu) noexcept;

    // ---- 시험 ----

    AnimationCompositionSegmentCommands& Segments() noexcept {
        return segments_;
    }

    AnimationCompositionSectionCommands& Sections() noexcept {
        return sections_;
    }

    AnimationCompositionSlotCommands& Slots() noexcept {
        return slots_;
    }

    // Start 전에는 null이다.
    AnimationEventCommands* Events() const noexcept {
        return events_.Get();
    }

    // Start 전에는 null이다.
    AnimationCurveCommands* Curves() const noexcept {
        return curves_.Get();
    }

private:
    // 고른 것 가운데 복사할 수 있는 종류다. 섹션은 세지 않는다.
    enum class CopiedKind : uint8 {
        None,
        Segments,
        Events,
        // 클립보드의 글은 한 종류라 함께 복사하지 않는다.
        Both,
    };

    // 트랙의 자리에 여는 것이다.
    enum class Popup : uint8 {
        Menu,
        NewSection,
        RenameSection,
    };

    // 마지막으로 오른쪽을 누른 자리다. 누른 뒤 에셋이 바뀔 수 있어 번호로 적는다.
    struct MenuSpot {
        // 창 좌표다.
        Vec2 position{};
        uint32 user = 0;
        double time = 0.0;
        ui::TrackItemId item = ui::TrackItemId::None;
        // 슬롯 줄의 번호다. 머리 줄이나 빈 곳이면 비어 있다.
        Optional<uint32> track{};
        // 이벤트 트랙 줄의 번호다. 다른 줄이면 비어 있다.
        Optional<uint32> eventTrack{};
        // 커브 줄의 번호다. 다른 줄이면 비어 있다.
        Optional<uint32> curve{};
    };

    Result<SharedPtr<ui::CommandList>> MakeList(const ui::CommandSet& set,
                                                const EditorCommands& shell,
                                                Span<const Guid> commands, bool isMenu) noexcept;
    Result<void> MakeLists(const EditorCommands* shell) noexcept;
    Result<void> StartEvents() noexcept;
    Result<void> StartCurves(Delegate<void(uint32)>&& editCurve) noexcept;
    // 이벤트와 커브의 명령이 알리는 곳이다. workspace_.onNotice에 전한다.
    Delegate<void(const Text&)> MakeNotice() noexcept;
    void AttachHandlers() noexcept;
    Text DescribeCommand(Guid command) const noexcept;
    CopiedKind FindCopiedKind() const noexcept;
    void Paste(bool fromMenu) noexcept;

    bool OnKey(const ui::KeyEvent& key) noexcept;
    void OnRightClick(const ui::PointerEvent& event, double time, const ui::TrackHit& hit) noexcept;
    void OnDoubleClick(const ui::PointerEvent& event, const ui::TrackHit& hit) noexcept;

    void RemoveSelected() noexcept;
    void ZoomToSelection() noexcept;
    // 고른 섹션 하나의 이름을 묻는다.
    void AskSectionName(bool fromMenu) noexcept;
    // 섹션의 이름 상자 아래(창 좌표)다.
    Vec2 SectionPosition(uint32 number) const noexcept;
    void OpenPopup(Popup popup, Vec2 position, uint32 user) noexcept;

    // ---- 메뉴(AnimationCompositionCommandsMenu.cpp) ----

    Result<SharedPtr<ui::Element>> MakePopup() noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeNamePopup() noexcept;
    void AddSectionItems(ui::MenuBuilder& menu, uint32 number) noexcept;
    void AddSegmentItems(ui::MenuBuilder& menu, uint32 number) noexcept;
    // 고른 이벤트의 항목이다.
    void AddEventItems(ui::MenuBuilder& menu) noexcept;
    // 이벤트 트랙의 빈 곳이다.
    void AddEventTrackItems(ui::MenuBuilder& menu) noexcept;
    void AddTrackItems(ui::MenuBuilder& menu) noexcept;
    void AddNewSection(ui::MenuBuilder& menu) noexcept;
    void AddCommand(ui::MenuBuilder& menu, Guid command, const Text& label = {}) noexcept;
    // handler가 묶이지 않았거나 asset이 null이면 꺼진다.
    void AddAssetEntry(ui::MenuBuilder& menu, TextLiteral label, Text&& toolTip,
                       AssetHandler AnimationCompositionCommands::* handler,
                       AssetId asset) noexcept;
    // 자식의 Parent 묶음이다.
    void AddParentItems(ui::MenuBuilder& menu) noexcept;
    void AddRevert(ui::MenuBuilder& menu, uint32 number) noexcept;
    void AddSectionTime(ui::MenuBuilder& menu, uint32 number, bool isFrame) noexcept;
    void AddReplace(ui::MenuBuilder& menu, uint32 number) noexcept;
    Result<void> FillReplace(ui::MenuBuilder& menu, uint32 number) noexcept;
    void CommitName(StringView name) noexcept;

    Allocator& allocator_;
    AnimationCompositionWorkspace workspace_{};
    ShellAssetBrowsing* browsing_ = nullptr;
    AssetHandler openAsset_{};
    AssetHandler browseAsset_{};
    AssetHandler openParent_{};
    AssetHandler browseParent_{};
    AnimationCompositionSegmentCommands segments_;
    AnimationCompositionSectionCommands sections_;
    AnimationCompositionSlotCommands slots_;
    // 메뉴 항목이 약하게 가리킨다. 놓은 뒤에도 다음 Start까지 남는다. 그 안에서 놓을 수 있다.
    SharedPtr<AnimationEventCommands> events_;
    SharedPtr<AnimationCurveCommands> curves_;

    // 셋이 없으면 null이다.
    SharedPtr<ui::CommandList> keys_;
    SharedPtr<ui::CommandList> editorKeys_;
    SharedPtr<ui::CommandList> menuCommands_;

    Popup popup_ = Popup::Menu;
    MenuSpot spot_{};
    // 이름을 묻는 섹션이다. 새 섹션이면 비어 있고 newTime_에 만든다.
    Optional<uint32> named_;
    double newTime_ = 0.0;
};

} // namespace rocks::editor
