#pragma once

#include "SaveContentRow.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {
class Text;
struct EditorApprovedDrop;
} // namespace rocks

namespace rocks::ui {
class CheckBox;
class CustomDialog;
class Element;
class MessageDialog;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class SaveContentList;
class ShellAssetEditing;
class ShellMissingReferences;
struct MissingReferencesAnswer;

// Save Content 물음의 단추 번호다(CustomDialog 결과·단추 순서 — self-test도 이 번호로 누른다).
enum class SaveContentButton : uint8 {
    Save,
    DontSave,
    Cancel
};

// 물음에 넣을 것이다(UE SaveDirtyPackages의 bSaveMapPackages·bSaveContentPackages).
enum class SaveContentScope : uint8 {
    Assets,
    Level,
    LevelAndAssets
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
// SaveDirtyPackages·SPackagesDialog). 에셋 편집 세션의 dirty 패키지와 dirty 레벨을 머리 줄이 있는
// 목록(SaveContentList)으로 보이고 Save Selected·Don't Save·Cancel을 묻는다. 나가기·프로젝트 바꾸기
// 사슬(ShellExitPrompts)과 레벨 바꾸기(ShellLevels)가 부른다.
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

    // 끊긴 참조 때문에 저장이 거부된 에셋을 물을 창이다(60장 — null이면 뗀다). 없으면 그 거부도
    // 저장 실패로 알린다. 이 객체보다 오래 살거나 null로 뗀다.
    void SetMissingReferences(ShellMissingReferences* missing) noexcept {
        missing_ = missing;
    }

    ShellMissingReferences* MissingReferences() const noexcept {
        return missing_;
    }

    // 행의 종류 이름과 아이콘을 찾을 등록부다(null이면 비운다). 이 객체보다 오래 살거나 null로
    // 뗀다.
    void SetKinds(const AssetKindRegistry* kinds) noexcept {
        kinds_ = kinds;
    }

    // 레벨 행을 저장하는 함수다(ShellLevels::SaveLevel — 실패를 스스로 알리고 거짓을 돌려준다).
    // 비우면 레벨 행을 내지 않는다. 함수가 가리키는 것은 비울 때까지 산다.
    using SaveLevelCallback = Delegate<bool()>;
    void SetLevelSaving(SaveLevelCallback&& save) noexcept {
        saveLevel_ = Move(save);
    }

    // 지금 물으면 레벨 행이 나오는지다: 열린 레벨이 dirty고 저장할 수 있다. 읽기 전용 레벨은 저장할
    // 수 없어 ShellLevels가 따로 묻는다.
    bool OffersLevel() const noexcept;

    // dirty 패키지가 있는지다(나가기 guard가 묻기 전에 본다). 목록을 얻지 못하면 참이다(묻는
    // 쪽으로 — 조용히 버리지 않는다).
    bool HasDirty() const noexcept;

    // dirty 패키지 행을 out 끝에 붙인다(레벨이 맨 앞, 그다음 DirtyPackages 순서). 오류: 할당 실패,
    // 경로 해석 오류.
    Result<void> CollectRows(Array<SaveContentRow>& out,
                             SaveContentScope scope = SaveContentScope::Assets) const noexcept;

    // ids 패키지를 차례로 저장하고 첫 실패에서 멈춘다(그 패키지와 원인을 failure에 쓴다 — 앞에서
    // 저장한 것은 저장된 채다). 앞의 것이 함께 저장한 패키지는 다시 저장하지 않는다. ids에 없는데
    // 함께 저장된 패키지는 ShellAssetEditing::ReportAlsoSaved로 알린다. 오류는 그 실패의 오류다.
    //
    // refused가 있고 물을 창이 걸렸으면 끊긴 참조 때문에 거부된 것은 실패로 보지 않고 거기 담은 뒤
    // 이어서 저장한다(그 원인도 failure에 쓴다). 부르는 쪽이 끝에 AskMissing으로 한 번에 묻는다.
    // approvedDrops는 그 답이 버려도 된다고 한 참조다.
    Result<void> SaveSelected(Span<const AssetId> ids, SaveContentFailure* failure,
                              Array<AssetId>* refused = nullptr,
                              Span<const EditorApprovedDrop> approvedDrops = {}) noexcept;

    // SaveSelected가 거부된 것으로 돌려준 에셋을 묻는다. 비우고 저장하면 다시 저장하고, 모두
    // 저장했으면 next를 부른다. 새로 거부된 것이 있으면 다시 묻는다. 취소했거나 비운 채로 저장할
    // 수 없는 에셋이 남으면 next를 부르지 않는다. 묻지 못하면 failure를 저장 실패로 알린다.
    void AskMissing(Span<const AssetId> refused, const SaveContentFailure& failure,
                    Continuation&& next) noexcept;

    // dirty 패키지를 묻는다. 없으면 바로 next를 부른다. Save Selected는 고른 행을 저장하고(실패는
    // 오류 대화상자 뒤 next를 부르지 않는다) 모두 성공하면 next, Don't Save는 next, Cancel·닫기는
    // 부르지 않는다. Save Selected로 저장할 때 끈 행은 다음 물음에서도 꺼져 있다(UE). 물음이 이미
    // 열려 있으면 Info 뒤 무시, 창이 없으면 Error 뒤 취소한다. 레벨을 고르면 에셋보다 먼저
    // 저장하고, 실패하면 거기서 멈춘다.
    void Confirm(Continuation&& next, SaveContentScope scope = SaveContentScope::Assets) noexcept;

    // Save Content나 끊긴 참조 물음이 열려 있는지다.
    bool IsPrompting() const noexcept;

    // 열린 물음과 그 목록이다(시험·self-test — 열려 있지 않으면 null·0). 행 번호는 CollectRows
    // 순서다.
    ui::CustomDialog* Dialog() const noexcept;
    SaveContentList* List() const noexcept;
    usize RowCount() const noexcept;

    // 저장 실패 대화상자를 띄운다("Packages Failed To Save" — 창이 없으면 Error 로그만). 폴더 Save
    // All(ShellFolderSaving)도 쓴다.
    void ShowFailure(const SaveContentFailure& failure) noexcept;

private:
    Result<SharedPtr<ui::Element>> BuildContent(Array<SaveContentRow>&& rows) noexcept;
    // 종류 이름, 아이콘, 파일 경로를 채운다. 찾지 못한 것은 비워 둔다(물음은 그대로 연다).
    void DescribeRow(SaveContentRow& row) const noexcept;
    Result<void> AppendRow(AssetId id, Array<SaveContentRow>& out) const noexcept;
    void HandleClosed(int32 result) noexcept;
    void SaveChosen(Continuation&& next) noexcept;
    // ids를 저장하고, 끊긴 참조 때문에 거부된 것이 있으면 묻는다. 모두 저장했으면 next를 부른다.
    void SaveAssets(Span<const AssetId> ids, Span<const EditorApprovedDrop> approvedDrops,
                    Continuation&& next) noexcept;
    void HandleMissingAnswer(const MissingReferencesAnswer& answer) noexcept;
    bool IsContentOpen() const noexcept;

    Allocator& allocator_;
    ShellAssetEditing& editing_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Element> anchor_;
    SharedPtr<ui::CustomDialog> prompt_;
    SharedPtr<ui::MessageDialog> failureDialog_;
    const AssetKindRegistry* kinds_ = nullptr;
    // 마지막으로 연 물음의 목록이다(행을 쥔다).
    SharedPtr<SaveContentList> list_;
    // 지난 Save Selected에서 끈 패키지다.
    Array<AssetId> unchecked_;
    Continuation pending_;
    SaveLevelCallback saveLevel_;
    ShellMissingReferences* missing_ = nullptr;
    // 끊긴 참조 물음의 답을 기다리는 다음 할 일이다.
    Continuation pendingMissing_;
};

} // namespace rocks::editor
