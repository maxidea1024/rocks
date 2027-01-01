#pragma once

#include <EditorFramework/Import/ImportFileDialog.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>

#include <Object/AssetId.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>

namespace rocks {

struct AssetDiagnostic;
struct AssetImportSourceStatus;
struct AssetImportStatus;
struct EditorPackageInfo;

} // namespace rocks

namespace rocks::editor {

class ShellAssetEditing;

// 에셋 창 재임포트의 셸 구현이다(Docs/Design/MeshEditor 10.13절). 차례는 원본 확인 → (없으면) 파일
// 물음 → 진행 창 → EditorAssetSession::ReimportOpen → 알림이나 실패 창이다.
//
// 수명: 셸 에셋 편집 세션은 이 객체보다 오래 산다. 창 내용 요소는 약하게 잡는다.
// ShellAssetEditors가 창 항목마다 하나 쥐고, 내용을 놓을 때 Release를 부른다.
//
// 사용 예:
//   ShellAssetReimport reimport(allocator, editing, id, type, Move(showError));
//   args.reimport = &reimport;            // 편집기 공장
//   reimport.SetElement(content.element); // 창에 붙을 요소(언어·시스템 모달)
//   ...
//   reimport.Release();                   // 내용의 release 바로 뒤
class ShellAssetReimport final : public AssetWindowReimport {
public:
    // 실패 창을 연다: 이 창 위에 title과 message를 띄운다.
    using ErrorPresenter =
        Delegate<void(const ui::Element& from, const Text& title, const Text& message)>;

    // type은 에셋 대표 객체의 타입이다(파일 물음이 그 타입을 만드는 임포터의 형식만 보인다).
    ShellAssetReimport(Allocator& allocator, ShellAssetEditing& editing, AssetId id, TypeId type,
                       ErrorPresenter&& showError) noexcept;
    ~ShellAssetReimport() noexcept;

    ShellAssetReimport(const ShellAssetReimport&) = delete;
    ShellAssetReimport& operator=(const ShellAssetReimport&) = delete;

    void SetElement(const SharedPtr<ui::Element>& element) noexcept;
    // 파일 열기 대화상자를 바꾼다(시험 — 비우면 OS 대화상자).
    void SetPresenter(ImportFileDialog::Presenter&& presenter) noexcept;
    // 더는 시작하지 않고 열린 물음의 결과를 버린다.
    void Release() noexcept;

    bool CanReimport() const noexcept override;
    bool IsBusy() const noexcept override;
    Result<void> Request(AssetReimportMode mode, DoneCallback&& done = {}) noexcept override;
    Result<void> Import(const AssetWindowImport& import,
                        DoneCallback&& done = {}) noexcept override;
    Result<void> SourceFile(String& out, bool& exists) const noexcept override;

private:
    // 이 창에서 임포트할 수 있는 상태면 그 패키지다. 임포트할 수 없는 세션이거나, 재임포트
    // 중이거나, 읽기 전용이면 null이다.
    const EditorPackageInfo* WritablePackage() const noexcept;
    // 기록이 이 에셋의 것인지다(패키지 세대가 바뀔 때만 다시 읽는다).
    bool OwnsRecord(const EditorPackageInfo& info) const noexcept;
    // 기록이 없고 이 타입을 채우는 임포터가 있어 처음 넣을 수
    // 있는지다(Docs/Design/AssetSystem 7.1절 32).
    bool CanFill(const EditorPackageInfo& info) const noexcept;
    // status에서 재임포트가 여는 파일 하나를 고른다(고정 역할 원본, 없으면 null).
    const AssetImportSourceStatus* MainSource(const AssetImportStatus& status) const noexcept;
    Result<void> EnsureDialog() noexcept;
    // 새 파일을 묻는다. directory는 처음 보일 폴더(모르면 빈 문자열)다. 여는 데 실패하면 실패
    // 창이고 거짓이다.
    bool AskFile(StringView directory, const Text& title) noexcept;
    void OnPicked(const Result<bool>& chosen, Span<const String> files) noexcept;
    // 재임포트한다. import.source가 비면 기록된 원본이다. 고쳤으면 참이다.
    bool Run(const AssetWindowImport& import) noexcept;
    // 청한 쪽에 끝났음을 알린다. 콜백이 창을 닫을 수 있으므로 부른 뒤에는 이 객체를 쓰지 않는다.
    void Finish(bool reimported) noexcept;
    void NotifySuccess(usize warnings) noexcept;
    void ShowFailure(const Text& reason) noexcept;
    // 지금 에셋 이름이다(논리 경로의 마지막 구성 요소 — 다음 색인 변경까지).
    StringView AssetName() const noexcept;

    // 파일 대화상자의 늦은 결과를 끊는 고리다(Release가 놓는다).
    struct Link {
        ShellAssetReimport* owner = nullptr;
    };

    Allocator& allocator_;
    ShellAssetEditing& editing_;
    AssetId id_{};
    TypeId type_{};
    ErrorPresenter showError_;
    ImportFileDialog::Presenter presenter_;
    // 도는 재임포트를 청한 쪽의 끝 알림이다.
    DoneCallback done_;
    WeakPtr<ui::Element> element_;
    SharedPtr<ImportFileDialog> dialog_;
    SharedPtr<Link> link_;
    bool running_ = false;
    // 지금(또는 마지막) 요청이 기록 없는 에셋에 처음 넣는 것인지다(글이 다르다).
    bool firstImport_ = false;
    bool released_ = false;
    bool progressWarned_ = false;
    // OwnsRecord의 답과 그때의 패키지 세대다.
    mutable uint64 checkedGeneration_ = 0;
    mutable bool checked_ = false;
    mutable bool owned_ = false;
};

} // namespace rocks::editor
