#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {
class Text;
}

namespace rocks::ui {
class CheckBox;
class CustomDialog;
class Element;
class MessageDialog;
class TextShaper;
class VerticalStack;
enum class CheckState : uint8;
} // namespace rocks::ui

namespace rocks::editor {

class ShellAssetEditing;

// Save Content 물음의 단추 번호다(CustomDialog 결과·단추 순서 — self-test도 이 번호로 누른다).
enum class SaveContentButton : uint8 {
    Save,
    DontSave,
    Cancel
};

// Save Content 물음의 행 하나다(dirty 에셋 패키지).
struct SaveContentRow {
    AssetId id{};
    // 에셋 이름과 경로다(색인 경로가 먼저, 색인에 없으면 집합의 첫 저장 경로).
    String name;
    String path;
    // 이 행보다 먼저 저장해야 하는 dirty 패키지다(EditorPackageSet::PendingSaves — 저장하면 함께
    // 저장된다, Docs/Design/MeshEditor 10.11절 5).
    Array<AssetId> first;
};

// 저장이 처음 실패한 패키지와 그 원인이다(SaveSelected).
struct SaveContentFailure {
    AssetId id{};
    ErrorCode error = ErrorCode::None;
    AssetDiagnostic diagnostic{};
};

// 저장하지 못한 까닭의 글이다. name은 저장하려던 에셋, first는 그보다 먼저 저장해야 하는데 저장하지
// 못한 에셋의 경로다(없으면 비운다).
Text SaveContentFailureText(StringView name, StringView first,
                            const SaveContentFailure& failure) noexcept;

// Save Content 물음이다(Docs/Design/RocksStrata 33.10절 10 ST8d2c — UE FEditorFileUtils::
// SaveDirtyPackages·SPackagesDialog). 에셋 편집 세션의 dirty 패키지(레벨 밖)를 고르기 칸 행으로
// 보이고 Save Selected·Don't Save·Cancel을 묻는다. 나가기·프로젝트 바꾸기 사슬(ShellExitPrompts)이
// 레벨 물음 다음에 부른다.
//
// 사용 예:
//   ShellSaveContent content(allocator, assetEditing, shaper);
//   content.AttachWindow(root);
//   content.Confirm(ShellSaveContent::Continuation::CreateLambda([] { /* 나가기 */ }));
//
// 수명: 에셋 편집 세션은 이 객체보다 오래 산다. 창(anchor)은 DetachWindow까지 산다. UI 스레드
// 전용이다.
class ShellSaveContent final {
public:
    // 물음 답 뒤에 할 일이다.
    using Continuation = Delegate<void()>;

    ShellSaveContent(Allocator& allocator, ShellAssetEditing& editing,
                     SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ShellSaveContent() noexcept;

    ShellSaveContent(const ShellSaveContent&) = delete;
    ShellSaveContent& operator=(const ShellSaveContent&) = delete;

    // 대화상자를 띄울 부품(주 창 트리 안)이다. 창 집합이 부서지기 전에 DetachWindow를 부른다
    // (열린 대화상자는 닫는다 — 답 없이 닫힌 것으로 본다).
    void AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept;
    void DetachWindow() noexcept;

    // dirty 패키지가 있는지다(나가기 guard가 묻기 전에 본다). 목록을 얻지 못하면 참이다(묻는
    // 쪽으로 — 조용히 버리지 않는다).
    bool HasDirty() const noexcept;

    // dirty 패키지 행을 out 끝에 붙인다(DirtyPackages 순서). 오류: 할당 실패, 경로 해석 오류.
    Result<void> CollectRows(Array<SaveContentRow>& out) const noexcept;

    // ids 패키지를 차례로 저장하고 첫 실패에서 멈춘다(그 패키지와 원인을 failure에 쓴다 — 앞에서
    // 저장한 것은 저장된 채다). 앞의 것이 함께 저장한 패키지는 다시 저장하지 않는다. ids에 없는데
    // 함께 저장된 패키지는 ShellAssetEditing::ReportAlsoSaved로 알린다. 오류는 그 실패의 오류다.
    Result<void> SaveSelected(Span<const AssetId> ids, SaveContentFailure* failure) noexcept;

    // dirty 패키지를 묻는다. 없으면 바로 next를 부른다. Save Selected는 고른 행을 저장하고(실패는
    // 오류 대화상자 뒤 next를 부르지 않는다) 모두 성공하면 next, Don't Save는 next, Cancel·닫기는
    // 부르지 않는다. 물음이 이미 열려 있으면 Info 뒤 무시, 창이 없으면 Error 뒤 취소한다.
    void Confirm(Continuation&& next) noexcept;

    // 물음이 열려 있는지다.
    bool IsPrompting() const noexcept;

    // 열린 물음과 그 행 고르기 칸이다(self-test — 열려 있지 않으면 null·0).
    ui::CustomDialog* Dialog() const noexcept;
    usize RowCount() const noexcept {
        return checks_.Size();
    }

    ui::CheckBox* RowCheck(usize index) const noexcept;

    // 저장 실패 대화상자를 띄운다("Packages Failed To Save" — 창이 없으면 Error 로그만). 폴더 Save
    // All(ShellFolderSaving)도 쓴다.
    void ShowFailure(const SaveContentFailure& failure) noexcept;

private:
    Result<SharedPtr<ui::Element>> BuildContent() noexcept;
    Result<void> AddRow(ui::VerticalStack& column, const SaveContentRow& row) noexcept;
    // index번 행을 켜거나 껐다: 켜면 먼저 저장해야 하는 행도 켜고, 끄면 그 행이 먼저 저장돼야 하는
    // 행도 끈다(사용자가 끈 것을 조용히 저장하지 않는다).
    void HandleRowToggled(usize index, ui::CheckState state) noexcept;
    void HandleClosed(int32 result) noexcept;
    void SaveChosen(Continuation&& next) noexcept;

    Allocator& allocator_;
    ShellAssetEditing& editing_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Element> anchor_;
    SharedPtr<ui::CustomDialog> prompt_;
    SharedPtr<ui::MessageDialog> failureDialog_;
    // 열린 물음의 행과 고르기 칸이다(같은 순서).
    Array<SaveContentRow> rows_;
    Array<SharedPtr<ui::CheckBox>> checks_;
    Continuation pending_;
};

} // namespace rocks::editor
