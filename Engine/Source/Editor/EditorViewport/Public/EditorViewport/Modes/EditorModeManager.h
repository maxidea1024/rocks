#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorViewport/Modes/EditorModeBlock.h>
#include <EditorViewport/Modes/EditorModeDesc.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <EditorViewport/Modes/EditorModeItem.h>
#include <EditorViewport/Modes/EditorModeToken.h>

namespace rocks::editor {

class EditorModeListener;
enum class EditorViewportGizmoMode : uint8;
struct PanelServices;

// 편집기 창 하나의 편집 모드 목록과 활성 모드다(Docs/Design/RocksStrata/51-EditorModes.ko.md
// STD330 — UE FEditorModeRegistry와 FEditorModeTools). 기능 모듈이 모드를 등록하고, 콤보와 명령이
// 켠다. 활성 모드는 하나다. 레벨 편집기의 것은 LevelEditorModuleApi::Modes()로 얻는다.
//
// 사용 예(기능 모듈 Startup):
//   auto token = levelEditor->Modes().Register(
//       {.id = "Terrain",
//        .displayName = Loc("TerrainEditor.Mode.Name", "Terrain"),
//        .icon = TerrainModeIcon,
//        .command = TerrainModeCommand,
//        .order = 300,
//        .make = ...,
//        .lease = context.Lease()});
//   if (!token) {
//       return Result<void>::Failure(token.Error());
//   }
//
//   token_ = Move(token.Value());   // Shutdown: token_.Reset();
//
// 수명: 토큰과 관찰자보다 오래 산다. 남은 등록이 있으면 소멸자가 Fatal이다. 셸 UI 스레드
// 전용이다.
class ROCKS_EDITORVIEWPORT_API EditorModeManager {
public:
    // allocator는 목록과 모드 객체에 쓴다(이 객체보다 오래 산다).
    explicit EditorModeManager(Allocator& allocator) noexcept;
    ~EditorModeManager() noexcept;

    EditorModeManager(const EditorModeManager&) = delete;
    EditorModeManager& operator=(const EditorModeManager&) = delete;

    // 모드를 등록한다. 객체는 처음 켤 때 만든다. 오류: 빈 id·이름·명령·make InvalidArgument, 같은
    // id나 명령 AlreadyExists(Selection 포함), 모드 전환이나 알림 중 Busy, 할당 실패.
    Result<EditorModeToken> Register(EditorModeDesc&& desc) noexcept;

    // 목록이다(순서대로 — 0번은 Selection).
    usize Count() const noexcept {
        return entries_.Size() + 1;
    }

    EditorModeItem At(usize index) const noexcept;

    // id 모드를 켠다. 이미 켜졌으면 아무 일도 없다. 앞 모드를 끝낸 뒤 켠다. 모드의 함수 안에서
    // 부르면(EditorModeCall) 그 함수가 끝난 뒤에 하고 여기서는 성공을 돌려준다. 그때의 실패는
    // 관찰자가 받는다. 오류: 모르는 id NotFound, 전환·알림 중 Busy, 열린 레벨이나 셸 재료가 없음
    // NotReady(Selection은 된다), 객체 만들기 실패(앞 모드를 그대로 둔다), Enter 실패(Selection이
    // 된다).
    Result<void> Activate(StringView id) noexcept;

    // 편집하던 World가 곧 사라진다. 활성 모드를 바로 끝내고 미뤄 둔 전환을 버린다. 모드의 함수나
    // 전환 안에서 부르면 Fatal이다(끝난 World를 모드가 계속 만진다).
    void LeaveForWorldEnd() noexcept;

    // 활성 모드의 id다(Selection이면 SelectionModeId).
    StringView ActiveId() const noexcept;
    // 활성 모드다(Selection이면 null). 묻기만 하는 함수(const)는 이것으로 부르고, 입력과 Tick은
    // EditorModeCall로 부른다.
    EditorMode* Active() const noexcept;

    // Enter에 넘길 셸 재료를 묻는 함수를 단다(레벨 편집기 — 셸이 실행 중이 아니면 null).
    void SetServices(Delegate<const PanelServices*()>&& services) noexcept;
    // 그 셸 재료다. 셸이 실행 중이 아니면 null이다. 모드가 꺼져 있을 때도 셸 재료가 필요한 기능
    // 모듈이 부를 때마다 새로 묻는다.
    const PanelServices* Services() const noexcept;

    // 편집할 수 없는 까닭을 묻는 함수를 단다(레벨 편집기). 비면 늘 None이다.
    void SetBlockQuery(Delegate<EditorModeBlock()>&& query) noexcept;
    EditorModeBlock Block() const noexcept;
    bool CanEdit() const noexcept {
        return Block() == EditorModeBlock::None;
    }
    // 까닭이 바뀌었을 수 있음을 알린다(레벨 편집기 — Tryout 시작·끝). 관찰자의 OnUpdateRequested가
    // 불린다.
    //
    // 모드도 부른다: 입력과 Tick 밖에서 표시나 NeedsTick이 바뀌었을 때다. viewport를 다시 그리고
    // Tick 여부를 다시 본다.
    void RequestUpdate() noexcept;

    // 활성 모드가 부른다: 모든 viewport의 gizmo를 mode로 바꾸고 바꾸기 전의 것을 기억한다. 고른
    // 것에 따라 쓸 만한 gizmo가 다를 때다(지형 spline의 segment는 접선 손잡이가 Scale에 있다).
    // 사용자는 그 뒤에도 마음대로 바꾼다. 끌기 중인 viewport는 그대로다. 모드가 바뀌면 기억한 것을
    // 잊는다.
    //
    // 사용 예:
    //   modes.TakeGizmoMode(EditorViewportGizmoMode::Scale);   // segment를 처음 골랐다
    //   modes.ReturnGizmoMode();                               // 점을 다시 골랐다
    void TakeGizmoMode(EditorViewportGizmoMode mode) noexcept;
    // TakeGizmoMode가 기억한 모드로 되돌린다. 기억한 것이 없는 viewport는 그대로다.
    void ReturnGizmoMode() noexcept;

    // 관찰자를 더한다. 알림은 더한 순서대로다. 오류: 이미 더한 것 AlreadyExists, 할당 실패.
    Result<void> AddListener(EditorModeListener& listener) noexcept;
    void RemoveListener(EditorModeListener& listener) noexcept;

private:
    friend class EditorModeCall;
    friend class EditorModeToken;

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : id(allocator) {
        }

        // 코드 lease다. 맨 먼저 선언해 모드 객체와 make가 부서진 뒤에 놓는다.
        ModuleLease lease{};
        uint64 handle = 0;
        String id;
        Text displayName{};
        ui::VectorImageKey icon{};
        Guid command{};
        int32 order = 0;
        Delegate<Result<UniquePtr<EditorMode>>(Allocator&)> make{};
        UniquePtr<EditorMode> mode{};
    };

    // 등록을 놓는다(EditorModeToken).
    void Release(uint64 handle) noexcept;
    Entry* FindHandle(uint64 handle) const noexcept;
    // 지금 바꾼다. next가 null이면 Selection이다.
    Result<void> Switch(Entry* next) noexcept;
    // 가장 바깥 EditorModeCall이 끝났다. 미뤄 둔 전환을 한다.
    void ApplyPending() noexcept;
    // 관찰자마다 call을 부른다(부르는 동안 떼도 된다).
    template <typename Call>
    void Notify(const Call& call) noexcept;

    Allocator& allocator_;
    // 순서대로 둔다. Entry 주소는 등록이 남은 동안 그대로다.
    Array<UniquePtr<Entry>> entries_;
    Text selectionName_;
    Entry* active_ = nullptr;
    uint64 nextHandle_ = 1;
    // 모드의 함수를 부르는 깊이다(EditorModeCall).
    uint32 calls_ = 0;
    // 전환이나 알림 중이다.
    bool switching_ = false;
    uint32 notifying_ = 0;
    // 미뤄 둔 전환과 그 대상이다(0은 Selection).
    bool pending_ = false;
    uint64 pendingHandle_ = 0;
    Delegate<const PanelServices*()> services_;
    Delegate<EditorModeBlock()> blockQuery_;
    // 뗀 자리는 알림이 끝날 때까지 null이다.
    Array<EditorModeListener*> listeners_;
};

} // namespace rocks::editor
