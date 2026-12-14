#pragma once

#include "AutosaveRestoreRow.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>

namespace rocks::ui {

class CheckBox;
class CustomDialog;
class Element;
class MessageDialog;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class ShellAutosave;
class ShellLevels;

// 시작 때 자동 저장 복구 창이다(Docs/Design/RocksStrata/32-AutosaveShell.ko.md STD144·STD145 — UE
// PackageRestore "Restore Packages"). 지난 세션이 남긴 자동 저장 항목이 있으면 첫 프레임 뒤 주 창
// 위 모달 CustomDialog "Restore Assets"로 행(고르기 칸·논리 경로·지역 자동 저장 시각·"New asset")과
// 단추 Restore Selected·Skip Restore를 보인다.
//
// - Restore Selected: 고른 항목을 사본으로 열고 나머지를 버린다(ShellAutosave::ApplyRestore). 연
//   항목 중 레벨이 있으면 첫 레벨을 레벨 편집기로 연다. 실패한 항목은 메시지 창 "Failed to restore
//   assets"로 알린다(항목은 남아 다음 실행이 다시 묻는다).
// - Skip Restore: 모두 버린다(ShellAutosave::SkipRestore).
// - 창 X·Escape: 결정을 미룬다(아무것도 버리지 않는다 — 다음 실행이 다시 묻는다).
//
// 보기 시험(preview)은 서비스를 부르지 않고 행만 보인다(self-test 캡처 — 32장 세부 6).
//
// 스레드: 셸 UI 스레드 전용이다. 수명: autosave·levels·anchor는 이 객체보다 오래 산다. 창 집합이
// 부서지기 전에 Detach한다(열린 창은 결정 없이 닫는다).
//
// 사용 예(셸):
//   AutosaveRestoreWindow restore(allocator, shaper, autosave.Get(), &levels);
//   restore.Attach(*content.root);
//   // 프레임 갱신마다: restore.Tick();
class AutosaveRestoreWindow final {
public:
    // 내용 글의 줄바꿈 폭과 경로 칸 최소 폭이다(UE 복구 창 열 비율과 비슷하게).
    static constexpr float WrapWidth = 560.0f;
    static constexpr float PathColumnWidth = 320.0f;
    // 창 단추 번호다(CustomDialog 닫힘 결과).
    static constexpr int32 RestoreButton = 0;
    static constexpr int32 SkipButton = 1;

    // autosave·levels는 없을 수 있다(autosave가 없으면 Tick이 열지 않는다 — 보기 시험만).
    AutosaveRestoreWindow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                          ShellAutosave* autosave, ShellLevels* levels) noexcept;
    ~AutosaveRestoreWindow() noexcept;

    AutosaveRestoreWindow(const AutosaveRestoreWindow&) = delete;
    AutosaveRestoreWindow& operator=(const AutosaveRestoreWindow&) = delete;

    // 창을 열 자리(주 창 안 요소)를 단다·뗀다(뗄 때 열린 창은 결정 없이 닫는다 — 미룸).
    void Attach(ui::Element& anchor) noexcept;
    void Detach() noexcept;

    // 프레임 갱신이다: 처음 한 번, 지난 세션 항목이 있으면 서비스 행으로 창을 연다(실패는 Error —
    // 결정은 미룬다).
    void Tick() noexcept;

    // rows로 창을 연다(이미 열려 있으면 AlreadyExists, 행이 없으면 InvalidArgument, 자리가 없으면
    // NotReady, 그 밖은 창 만들기 오류). preview면 단추가 아무것도 부르지 않는다.
    Result<void> Open(Array<AutosaveRestoreRow>&& rows, bool preview) noexcept;

    bool IsOpen() const noexcept;

    // 복구 결정이 끝났는지다(38장 세부 1 — 시작 레벨이 기다린다): 창이 닫혀 있고, 자동 저장이
    // 없거나(물을 것이 없다) 첫 Tick이 지났다(열 항목이 없었거나 열지 못했거나 사용자가
    // Restore·Skip·창 닫기로 닫았다).
    bool IsSettled() const noexcept {
        return !IsOpen() && (tried_ || autosave_ == nullptr);
    }

    // 행 수와 고르기 상태다(시험·self-test — 범위 밖은 거짓·NotFound).
    usize RowCount() const noexcept {
        return rows_.Size();
    }

    bool IsSelected(usize index) const noexcept;
    Result<void> SetSelected(usize index, bool selected) noexcept;

    // 단추를 누른 것처럼 창을 닫는다(RestoreButton·SkipButton, 그 밖은 미룸). 열려 있지 않으면
    // NotReady다.
    Result<void> Choose(int32 result) noexcept;

    ui::CustomDialog* Dialog() const noexcept {
        return dialog_.Get();
    }

    // 마지막 Restore Selected 결과와 실패 메시지 창이다(없으면 null — 시험).
    const AutosaveRestoreReport& LastReport() const noexcept {
        return report_;
    }

    ui::MessageDialog* FailureDialog() const noexcept {
        return failure_.Get();
    }

private:
    Result<SharedPtr<ui::Element>> BuildContent() noexcept;
    // row가 null이면 열 머리 행이다.
    Result<void> AddRow(ui::VerticalStack& column, const AutosaveRestoreRow* row) noexcept;
    void HandleClosed(int32 result) noexcept;
    void ApplyChosen() noexcept;
    // 실패 메시지 창을 띄운다(띄우지 못하면 Warning — 원인은 이미 로그에 있다).
    void ShowFailure(const Text& message) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ShellAutosave* autosave_;
    ShellLevels* levels_;
    ui::Element* anchor_ = nullptr;
    Array<AutosaveRestoreRow> rows_;
    Array<SharedPtr<ui::CheckBox>> checks_;
    SharedPtr<ui::CustomDialog> dialog_;
    SharedPtr<ui::MessageDialog> failure_;
    AutosaveRestoreReport report_;
    bool preview_ = false;
    bool tried_ = false;
    // Detach가 닫는 중이다(닫힘 콜백이 결정하지 않는다).
    bool detaching_ = false;
};

} // namespace rocks::editor
