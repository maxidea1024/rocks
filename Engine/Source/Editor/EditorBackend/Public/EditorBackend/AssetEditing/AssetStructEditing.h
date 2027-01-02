#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetStructPlace.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/DocumentId.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/InspectorDefaultsProvider.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace detail {
class GraphNodeDocument;
struct AssetStructWrite;
} // namespace detail

// 에셋 객체의 배열에 든 struct 여러 줄을 객체처럼 함께 편집하게 한다(Docs/Design/IkRig 6.11절 — UE
// UIKRigStructWrapperBase). Inspector의 행은 경로 하나를 모든 객체가 함께 쓰므로, 줄마다 경로가
// 다른 것을 여러 개 골라 보일 수 없다. 이 클래스는 줄마다 대리 객체(GraphNodeObject)를 자기 문서에
// 만들어 보이고, 고친 값을 원래 에셋에 쓴다.
//
//   - 대리 값을 고칠 때마다 에셋 명령 하나로 쓴다. 여러 줄을 함께 고쳐도 실행 취소 한 단계다.
//   - 끄는 동안에는 Flush가 지금 값을 열린 Transaction 하나에 쓴다. 놓으면 한 단계가 남고, 취소하면
//     에셋도 끌기 전 값이다. 그동안 에셋의 다른 명령은 Busy다.
//   - 에셋이 다른 길로 바뀌면(실행 취소, 다른 창) 다음 Flush가 다시 읽는다.
//   - 에셋이 쓰기를 거절하면 로그를 남기고 대리 값을 에셋 값으로 되돌린다.
//   - 되돌리기 화살표의 기준은 struct의 기본값이다. 이름 칸에는 화살표가 없다.
//
// struct는 InstancedStruct에 담을 수 있는 것이어야 한다(강한 참조가 없다). 줄을 담은 최상위
// 필드에도 강한 참조가 없어야 한다.
//
// 수명: documents·commands보다 먼저 부순다. 소유 스레드 전용이다.
//
// 사용 예(고른 목표의 솔버 설정):
//   AssetStructEditing settings(allocator, documents, commands);
//   if (auto started = settings.Start(asset.Id()); !started) { return started; }
//   if (auto shown = settings.Show(places); shown) {
//       (void)details.retarget.Execute({.document = &settings.Document(),
//                                       .commands = &settings.Commands(),
//                                       .objects = settings.Targets(), .defaults = &settings});
//   }
//   ... 프레임마다 settings.Flush();
class ROCKS_EDITORBACKEND_API AssetStructEditing final : public InspectorDefaultsProvider,
                                                         private TransactionListener {
public:
    AssetStructEditing(Allocator& allocator, EditDocuments& documents,
                       EditCommands& commands) noexcept;
    ~AssetStructEditing() noexcept override;

    AssetStructEditing(const AssetStructEditing&) = delete;
    AssetStructEditing& operator=(const AssetStructEditing&) = delete;

    // document의 객체를 편집한다. 오류: 두 번째 호출 AlreadyExists, 문서가 없음 NotFound, 에셋의
    // Registry에 Name pool이 없음 InvalidArgument, 할당 실패. 실패하면 시작하지 않은 상태다.
    Result<void> Start(DocumentId document) noexcept;

    bool IsStarted() const noexcept {
        return document_ != nullptr;
    }

    // places를 보인다. 없는 줄과, 찾은 첫 줄과 struct가 다른 줄은 건너뛴다. 지금 보이는 것과 같은
    // 목록이면 아무것도 하지 않는다. 다른 목록이면 앞의 Targets는 사라진다. 오류: 시작하지 않음
    // NotReady, 대리 편집 중 Busy, 읽기·할당 실패. 실패하면 지금 보이는 것이 그대로다.
    Result<void> Show(Span<const AssetStructPlace> places) noexcept;

    // 보이는 줄의 대리 객체다. 다음 Show까지 유효하다.
    Span<const ObjectHandle> Targets() const noexcept;
    // target이 나타내는 줄의 자리다. 보이지 않는 객체면 비었다.
    Optional<AssetStructPlace> FindPlace(ObjectHandle target) const noexcept;

    // 대리 객체의 문서와 명령이다(Start 성공 뒤).
    EditDocument& Document() const noexcept;

    EditCommands& Commands() const noexcept {
        return *proxyCommands_;
    }

    // 미룬 일을 한다. 끄는 중이면 지금 값을 에셋에 쓰고, 아니면 에셋에서 바뀐 줄을 다시 읽는다.
    void Flush() noexcept;
    // 미룬 일이 있는지다. 끄는 동안에는 늘 참이다.
    bool HasPending() const noexcept;

    // --- InspectorDefaultsProvider ---

    bool Differs(ObjectHandle target, const PropertyPath& path) noexcept override;
    // 오류: 읽기 전용 PermissionDenied, 대리 편집 중 Busy, 보이지 않는 객체 NotFound, 에셋 명령의
    // 거절.
    Result<void> Reset(Span<const ObjectHandle> targets,
                       const PropertyPath& path) noexcept override;

private:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override;

    void Stop() noexcept;
    EditDocument* Owner() const noexcept;
    bool IsShowing(Span<const AssetStructPlace> places) const noexcept;

    // 대리 값이 에셋과 달라진 줄을 모은다. 읽지 못한 줄은 다시 읽게 하고 거짓이다.
    bool CollectWrites(Array<detail::AssetStructWrite>& out) noexcept;
    // writes를 열린 Transaction에 쓴다. isLast면 닫는다. 실패하면 모두 되돌린다.
    Result<void> WriteAll(Span<detail::AssetStructWrite> writes, StringView title,
                          bool isLast) noexcept;
    Result<void> WriteObject(Span<detail::AssetStructWrite> writes, usize first,
                             StringView title) noexcept;
    // done이 실패면 열린 Transaction을 취소한다.
    Result<void> CloseLive(Result<void> done) noexcept;
    void WriteChanged(StringView title) noexcept;
    void WriteLive() noexcept;
    bool IsLiveOpen() const noexcept;
    void MarkAllStale() noexcept;
    void ReadBaselines() noexcept;

    Allocator& allocator_;
    EditDocuments& owners_;
    EditCommands& commands_;
    DocumentId owner_{};
    UniquePtr<ObjectRegistry> objects_;
    UniquePtr<detail::GraphNodeDocument> document_;
    UniquePtr<EditDocuments> documents_;
    UniquePtr<EditCommands> proxyCommands_;
    // Show가 받은 목록과, 그 가운데 보이는 것이다(대리 객체와 같은 차례).
    Array<AssetStructPlace> requested_;
    Array<AssetStructPlace> shown_;
    // 마지막으로 맞춘 에셋 문서의 revision이다.
    uint64 seenRevision_ = 0;
    // 끄는 동안 열어 둔 에셋 Transaction이다.
    uint64 live_ = 0;
    String liveTitle_;
    // 이번 끌기는 놓을 때 한 번에 쓴다.
    bool isLiveBlocked_ = false;
    bool isPending_ = false;
};

} // namespace rocks::editor
