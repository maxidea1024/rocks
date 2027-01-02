#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/WorldEditing/EditorWorldAssetNotices.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>

// 에셋 패키지 변경을 편집 World 서비스에 넘긴다(Docs/Design/RocksStrata/40-PeerRequests.ko.md
// 40.19절 2).
namespace rocks::editor {

namespace {

// 패키지 내용을 바꿀 수 있는 통지 종류인지다(Started·HistoryChanged·StepRecorded는 아니다 —
// StepRecorded의 변경은 그 Transaction의 Finalized·Canceled가 넘긴다).
bool ChangesPackages(TransactionEventKind kind) noexcept {
    switch (kind) {
    case TransactionEventKind::Finalized:
    case TransactionEventKind::Canceled:
    case TransactionEventKind::UndoApplied:
    case TransactionEventKind::RedoApplied:
    case TransactionEventKind::Unrecorded:
        return true;
    case TransactionEventKind::Started:
    case TransactionEventKind::HistoryChanged:
    case TransactionEventKind::StepRecorded:
        return false;
    }

    return false;
}

PackagesChangeCause CauseOf(TransactionEventKind kind) noexcept {
    const bool isRestored = kind == TransactionEventKind::UndoApplied ||
                            kind == TransactionEventKind::RedoApplied ||
                            kind == TransactionEventKind::Canceled;
    return isRestored ? PackagesChangeCause::Restored : PackagesChangeCause::Edited;
}

} // namespace

EditorWorldAssetNotices::EditorWorldAssetNotices(AssetEditing& editing,
                                                 EditorWorldServices& services) noexcept
    : editing_(editing), services_(services) {
}

EditorWorldAssetNotices::~EditorWorldAssetNotices() noexcept {
    if (started_) {
        editing_.History().RemoveListener(*this);
        editing_.RemoveListener(*this);
    }
}

Result<void> EditorWorldAssetNotices::Start() noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto listened = editing_.History().AddListener(*this); !listened) {
        return listened;
    }

    if (auto listened = editing_.AddListener(*this); !listened) {
        editing_.History().RemoveListener(*this);
        return listened;
    }

    started_ = true;
    return Result<void>::Success();
}

void EditorWorldAssetNotices::OnTransactionEvent(const TransactionEvent& event) noexcept {
    if (!ChangesPackages(event.kind)) {
        return;
    }

    if (!event.packages.IsEmpty()) {
        services_.NotifyPackagesChanged(event.packages, CauseOf(event.kind));
        return;
    }

    // 목록을 복사하지 못한 내용 변경이다 — "모름"으로 넘긴다.
    if (event.contentChanged) {
        services_.NotifyPackagesChanged({}, CauseOf(event.kind));
    }
}

void EditorWorldAssetNotices::OnDocumentClosing(AssetDocument& document) noexcept {
    (void)document;
}

void EditorWorldAssetNotices::OnPackagesClosed(Span<const AssetId> ids) noexcept {
    if (!ids.IsEmpty()) {
        services_.NotifyPackagesClosed(ids);
    }
}

} // namespace rocks::editor
