#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetEditingListener.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AssetEditing;
class EditorWorldServices;

// 에셋 패키지 변경을 편집 World 서비스에 넘긴다(Docs/Design/RocksStrata/40-PeerRequests.ko.md
// 40.19절 2 — 지형 TNR23 2, UE ULandscapeLayerInfoObject의 OnLayerInfoObjectDataChanged 자리).
// 에셋 편집 기반(AssetEditing)의 기록부 통지와 패키지 닫기 통지를 받아
// EditorWorldServices::NotifyPackagesChanged로 넘긴다.
//
// - 기록부의 Finalized·UndoApplied·RedoApplied·Canceled·Unrecorded 통지는 packages가 있으면 그
//   목록을 넘긴다. 값만 바꾼 undo·redo는 contentChanged가 거짓이므로(18.7절) packages로 거른다.
//   packages가 비었어도 contentChanged가 참이면 "모름"(빈 목록)으로 넘긴다(목록 복사 실패 —
//   기록부가 Warning을 남긴다).
// - 패키지 닫기(닫기·다시 읽기·삭제 — AssetEditingListener::OnPackagesClosed)는 그 ids를
//   NotifyPackagesClosed로 넘긴다(집합 Close 도중이라 다음 바깥 호출에서 전달된다).
//
// 한계: 값만 바꾼 통지(contentChanged 거짓)에서 기록부가 목록을 복사하지 못하면 빈 목록과 구별할
// 수 없어 넘기지 않는다(기록부 Warning — 40.19절 2).
//
// 기록부를 거치지 않는 집합 변경(재임포트의 RebuildOpened·직접 MarkDirty)은 넘기지 않는다(40.19절
// 2 범위 밖). 소유 스레드(게임 스레드) 전용이다.
//
// 사용 예(셸 — 에셋 편집 기반을 시작한 뒤):
//   EditorWorldAssetNotices notices(assetEditing, worldServices);
//   if (auto started = notices.Start(); !started) { /* 변경 알림 없이 계속 — 원인은 Error */ }
//
// 수명: editing·services는 이 객체보다 오래 산다. 소멸자가 두 구독을 뗀다(AssetEditing의 통지
// 안에서 부수면 Fatal — AssetEditing 규칙).
class ROCKS_EDITORBACKEND_API EditorWorldAssetNotices final : private TransactionListener,
                                                              private AssetEditingListener {
public:
    EditorWorldAssetNotices(AssetEditing& editing, EditorWorldServices& services) noexcept;
    ~EditorWorldAssetNotices() noexcept;

    EditorWorldAssetNotices(const EditorWorldAssetNotices&) = delete;
    EditorWorldAssetNotices& operator=(const EditorWorldAssetNotices&) = delete;

    // 기록부 구독과 문서·패키지 구독을 건다. 오류: 이미 시작했으면 InvalidArgument, 구독 추가의
    // 오류(할당 실패 OutOfMemory — 하나만 걸렸으면 떼고 돌려준다).
    Result<void> Start() noexcept;

    // Start가 성공해 두 구독이 걸렸는지다.
    bool IsStarted() const noexcept {
        return started_;
    }

private:
    // TransactionListener: 패키지가 닿은 통지를 넘긴다.
    void OnTransactionEvent(const TransactionEvent& event) noexcept override;

    // AssetEditingListener: 문서 닫기는 패키지 변경이 아니다.
    void OnDocumentClosing(AssetDocument& document) noexcept override;
    void OnPackagesClosed(Span<const AssetId> ids) noexcept override;

    AssetEditing& editing_;
    EditorWorldServices& services_;
    bool started_ = false;
};

} // namespace rocks::editor
