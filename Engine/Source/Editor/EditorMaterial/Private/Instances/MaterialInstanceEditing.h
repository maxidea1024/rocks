#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../MaterialDependencies.h"
#include "MaterialInstanceDocument.h"
#include "MaterialInstanceLayers.h"
#include "MaterialInstanceRow.h"
#include "MaterialInstanceRowEdit.h"
#include "MaterialInstanceSettings.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/InspectorDefaultsProvider.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

class EditorPackageSet;
class MaterialCookCatalog;

} // namespace rocks

namespace rocks::editor {

class AppliedAssetReader;
class MaterialFunctionInstanceStandIn;
class MaterialInstanceObject;
struct MaterialInstanceRows;

// 머티리얼 인스턴스를 속성처럼 고치게 한다(Docs/Design/MaterialEditor 15.5절). 인스턴스는 덮은
// 값만 배열로 가지므로 Inspector가 바로 보일 수 없다. 이 클래스는 부모의 파라미터마다 줄을 만들고,
// 줄과 속성의 대리 객체를 자기 문서에 두고, 고친 값을 인스턴스에 쓴다.
//
// 흐름:
//   - 대리 편집이 확정될 때마다 바뀐 줄과 속성을 에셋 편집 하나로 쓴다. 되돌리기는 에셋 기록이
//     한다.
//   - 값을 끄는 동안에는 Flush가 지금 값을 열린 Transaction에 쓴다. 놓으면 undo 하나가 남고
//     취소하면 끌기 전 값이다. 끄는 동안 에셋의 다른 명령은 그 Transaction에 막힌다.
//   - 끈 줄은 부모의 값을 보인다. 창이 열려 있는 동안 앞 값을 기억해 다시 켜면 돌려준다.
//   - 부모를 바꾸면 이름과 종류와 호출이 같은 새 파라미터로 override를 옮긴다(같은 undo). 옮길 곳이
//     없는 override는 남고 UnknownOverrideCount가 센다.
//   - 에셋이 다른 길로 바뀌거나(undo·redo) 부모·함수가 바뀌면 줄을 다시 만든다. 부른 쪽이
//   프레임마다
//     Flush를 부른다.
//   - 함수 인스턴스도 고친다(15.7절). 임시 인스턴스(StandIn)에서 줄과 물려받은 값을 읽고 함수
//     인스턴스에 쓴다. 속성은 부모 함수와 미리보기 메시뿐이다.
//   - 레이어 스택은 줄이 아니라 Layers로 읽고 EditLayers로 고친다(15.8절). 레이어의 파라미터는 다른
//     파라미터와 같은 줄이다.
//   - 머티리얼 창은 레이어 노드를 임시 인스턴스로 보인다. Start에 LayerWriter를 주면 스택만 그
//     함수로 쓰고 나머지는 읽기 전용이다. 부모와의 링크도 없다.
//   - 쓰지 못한 편집은 Error 로그와 SetOnRejected 통지를 내고 화면을 인스턴스의 값으로 되돌린다.
//
// 수명: packages·catalog·commands와 Start에 준 문서보다 먼저 부순다. 소유 스레드 전용이다.
//
// 사용 예(인스턴스 창):
//   MaterialInstanceEditing editing(allocator, packages, catalog, commands);
//   if (auto started = editing.Start(document, instance); !started) { return started; }
//   ObjectHandle settings = editing.Settings();
//   (void)details.SetTargets({.document = &editing.Document(), .commands = &editing.Commands(),
//                             .objects = {&settings, 1}, .defaults = &editing});
//   ... 프레임마다 editing.Flush();
class MaterialInstanceEditing final : public InspectorDefaultsProvider,
                                      private TransactionListener,
                                      private DocumentListener {
public:
    using ChangeHandler = Delegate<void()>;
    // 쓰지 못한 편집의 이름과 원인이다. 부모가 자기 자신이나 자기 자식이면 CycleDetected다.
    using RejectedHandler = Delegate<void(StringView title, ErrorCode error)>;
    // 고친 스택을 인스턴스 대신 다른 곳에 쓴다(undo 하나).
    using LayerWriter =
        Delegate<Result<void>(StringView title, const MaterialLayerStackView& stack)>;

    // applied가 있으면 다른 창이 적용하지 않은 머티리얼과 함수를 적용한 판으로 읽는다. 적용하면
    // 줄을 다시 만든다(Docs/Design/MaterialEditor 15.1절 MED118). 이 객체보다 오래 산다.
    MaterialInstanceEditing(Allocator& allocator, EditorPackageSet& packages,
                            const MaterialCookCatalog& catalog, EditCommands& commands,
                            AppliedAssetReader* applied = nullptr) noexcept;
    ~MaterialInstanceEditing() noexcept override;

    MaterialInstanceEditing(const MaterialInstanceEditing&) = delete;
    MaterialInstanceEditing& operator=(const MaterialInstanceEditing&) = delete;

    // document(에셋 문서)의 instance(MaterialInstance나 MaterialFunctionInstance)에 잇고 첫 줄을
    // 만든다. 부모를 읽지 못해도 시작한다(ListError). 오류: 두 번째 호출 AlreadyExists, 에셋
    // Registry에 Name pool이 없음 InvalidArgument, 할당·구독 실패. 실패하면 시작하지 않은 상태다.
    //
    // layers를 주면 EditLayers만 쓸 수 있고 그 결과를 layers에 넘긴다. document는 layers가 고치는
    // 문서다. 그 문서가 바뀌면 다시 읽는다.
    Result<void> Start(EditDocument& document, ObjectHandle instance,
                       LayerWriter&& layers = {}) noexcept;

    // 레이어 스택만 고치는가다(Start에 layers를 줌).
    bool EditsOnlyLayers() const noexcept {
        return layerWriter_.IsBound();
    }

    // EditLayers를 부를 수 없는가다.
    bool AreLayersReadOnly() const noexcept;

    // 대리 객체의 문서와 명령이다(Start 성공 뒤).
    EditDocument& Document() const noexcept {
        return *document_;
    }

    EditCommands& Commands() const noexcept {
        return *proxyCommands_;
    }

    // 속성 객체(MaterialInstanceObject)다. 문서가 있는 동안 같다.
    ObjectHandle Settings() const noexcept {
        return document_->Settings();
    }

    // 함수 인스턴스를 대신하는 임시 객체다(머티리얼 인스턴스면 null). Flush가 다시 채운다.
    MaterialFunctionInstanceStandIn* StandIn() const noexcept {
        return standIn_.Get();
    }

    // 지금 줄이다. 값 칸이 없는 줄도 있다. 줄이 바뀌면(SetOnRowsChanged) 다시 읽는다.
    Span<const MaterialInstanceRow> Rows() const noexcept;
    // row의 값 객체(MaterialParameterObject)다. 칸이 없으면 null이다.
    ObjectHandle RowObject(usize row) const noexcept {
        return document_->RowObject(row);
    }

    // 어느 파라미터도 가리키지 않는 override의 수다.
    usize UnknownOverrideCount() const noexcept {
        return unknownOverrides_;
    }

    // 레이어 스택이다. 줄을 다시 만들 때 함께 읽고, 바뀌면 SetOnRowsChanged를 부른다. 함수
    // 인스턴스에는 스택이 없다.
    const MaterialInstanceLayers& Layers() const noexcept {
        return layers_;
    }

    // 줄을 만들지 못한 원인이다. 만들었으면 None이다.
    ErrorCode ListError() const noexcept {
        return listError_;
    }

    // 인스턴스의 값이나 줄이 바뀔 때마다 커진다(처음 1). 끄는 중의 값과 다른 창의 편집도 든다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 값을 끄는 중인가다.
    bool IsDragging() const noexcept;

    // 덮지 않은 속성도 보이는가다(MaterialInstanceObject::showInherited).
    void SetShowInherited(bool showInherited) noexcept;

    // 미룬 일을 한다. 끄는 중이면 지금 값을 쓰고, 아니면 밖에서 바뀐 것을 다시 읽는다.
    void Flush() noexcept;
    bool HasPending() const noexcept;

    // 미룬 일이 생길 때마다 부른다. 그 안에서 Flush를 부르지 않는다.
    void SetOnPending(ChangeHandler&& handler) noexcept {
        onPending_ = Move(handler);
    }

    // 줄이나 줄의 모습이 바뀌어 값 객체를 새로 만들었을 때 부른다. 앞의 RowObject는 사라졌다.
    void SetOnRowsChanged(ChangeHandler&& handler) noexcept {
        onRowsChanged_ = Move(handler);
    }

    void SetOnRejected(RejectedHandler&& handler) noexcept {
        onRejected_ = Move(handler);
    }

    // target의 값이 부모의 값과 다른지다. 덮지 않은 값과 부모 참조는 거짓이다.
    bool Differs(ObjectHandle target, const PropertyPath& path) noexcept override;

    // targets의 값을 부모의 값으로 바꾼다. 덮은 상태는 그대로다(UE와 같다). undo 하나다. 오류:
    // 읽기 전용 PermissionDenied, 끌기·통지 중 Busy, 모르는 객체 NotFound, 쓰기 거절.
    Result<void> Reset(Span<const ObjectHandle> targets,
                       const PropertyPath& path) noexcept override;

    // rows를 모두 덮거나 덮지 않게 한다(undo 하나). 오류는 WriteRows와 같다.
    Result<void> SetOverridden(Span<const usize> rows, bool isOverridden,
                               StringView title) noexcept;

    // 여러 줄의 값을 쓴다(undo 하나). 끄는 줄의 앞 값은 기억한다. 오류: 읽기 전용 PermissionDenied,
    // 끌기·통지 중 Busy, 없는 번호 InvalidArgument, 에셋을 열지 못함, 쓰기 거절(통지도 한다).
    Result<void> WriteRows(Span<const MaterialInstanceRowEdit> edits, StringView title) noexcept;

    // change가 고친 스택으로 인스턴스의 스택을 덮는다(undo 하나). change는 지금 유효 스택의 사본을
    // 받고, 바꾼 것이 없으면 거짓을 준다. 그러면 아무것도 하지 않고 거짓을 준다. 부모와 같아졌으면
    // 덮지 않는다. 사라진 레이어와 함수가 바뀐 자리의 파라미터 override는 지운다.
    //
    // 사용 예:
    //   auto moved = editing.EditLayers("Move Layer", Change::CreateLambda(
    //       [=](MaterialLayerStackView& stack) noexcept {
    //           return MoveMaterialLayer(stack, from, gap);
    //       }));
    //
    // 오류: 레이어 노드가 없음 NotFound, Layers().error, change의 오류, 함수 에셋을 열지 못함,
    // 나머지는 WriteRows와 같다.
    Result<bool> EditLayers(StringView title,
                            const Delegate<Result<bool>(MaterialLayerStackView&)>& change) noexcept;

    // 덮은 스택과 레이어 파라미터의 override를 모두 버린다(undo 하나). 스택을 덮지 않았으면
    // 아무것도 하지 않는다. 깨진 스택도 버린다. 오류는 WriteRows와 같다.
    Result<void> ResetLayers() noexcept;

    // 어느 파라미터도 가리키지 않는 override를 지운다. 오류는 WriteRows와 같다.
    Result<void> RemoveUnknownOverrides() noexcept;

private:
    // 끈 줄의 앞 값이다.
    struct RememberedValue {
        explicit RememberedValue(Allocator& allocator) noexcept : row(allocator) {
        }

        // 어느 줄인지 가리는 것만 쓴다(kind·key·parameter의 종류와 키).
        MaterialInstanceRow row;
        MaterialInstanceRowValue value;
    };

    // 에셋을 먼저 연 쓰기 하나다.
    struct PreparedWrite;
    // 스택 쓰기 하나다.
    struct LayerWrite;

    void OnTransactionEvent(const TransactionEvent& event) noexcept override;
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;

    // 바뀐 대리 값을 write에 모은다. 다시 켠 줄에 기억한 값을 준다.
    Result<void> CollectChanges(PreparedWrite& write) noexcept;
    // 바뀐 대리 값을 에셋에 쓴다. 열린 끌기가 있으면 거기에 쓰고 닫는다. 실패하면 알리고 화면을
    // 인스턴스의 값으로 되돌린다.
    Result<void> WriteChanged(StringView title) noexcept;
    // 끄는 중인 값을 열린 Transaction에 쓴다(첫 변경 때 연다).
    void WriteLive() noexcept;
    void CancelLive() noexcept;
    // 쓰기 전에 실패할 수 있는 것을 한다: 에셋을 열고 새 부모를 본다.
    Result<void> Prepare(PreparedWrite& write) noexcept;
    // write를 transaction 안에서 쓴다. 0이면 새로 연다. 끝나면 닫거나, 실패하면 취소한다.
    Result<void> Write(PreparedWrite& write, StringView title, uint64 transaction) noexcept;
    Result<void> WriteInside(const PreparedWrite& write, StringView title,
                             uint64 transaction) noexcept;
    // 쓴 값을 맞춘 값으로 두고, 다시 읽을 것을 정한다.
    void Accept(const PreparedWrite& write) noexcept;
    Result<uint64> Begin(StringView title) noexcept;
    Result<void> Finish(uint64 transaction, bool isWritten) noexcept;
    // 부모를 바꾼 뒤 이름이 같은 새 파라미터로 override를 옮긴다.
    Result<void> MoveOverrides(StringView title, uint64 transaction) noexcept;
    // parent를 부모로 두면 사슬이 돌거나 너무 길어지는지 본다.
    Result<void> CheckParent(ObjectHandle parent) const noexcept;
    // instance의 fields를 apply로 고친다.
    Result<void> Edit(Span<const StringView> fields, StringView title, uint64 transaction,
                      const Delegate<Result<bool>(ObjectHandle, uint32)>& apply) noexcept;
    // 밖에서 부른 편집을 지금 할 수 있는지 본다(읽기 전용·끌기·통지).
    Result<void> BeginEdit() noexcept;
    // 미룬 것을 맞추고 쉬는 중인지 본다. 아니면 Busy다.
    Result<void> CatchUp() noexcept;
    Result<void> Apply(PreparedWrite& write, StringView title) noexcept;
    // stack을 layerWriter_에 넘기고 다시 읽는다. 실패하면 알린다.
    Result<void> SendLayers(const MaterialLayerStackView& stack, StringView title) noexcept;
    // write를 자기 Transaction 하나로 쓰고 다시 읽는다. 실패하면 알린다.
    Result<void> WriteLayers(const LayerWrite& write, StringView title) noexcept;
    Result<void> WriteLayersInside(const LayerWrite& write, StringView title,
                                   uint64 transaction) noexcept;
    // 이 인스턴스가 가진 override 필드의 이름을 모두 더한다.
    Result<void> ListOverrideFields(Array<StringView>& out) const noexcept;
    // 물려받은 속성의 path 값을 보이는 속성에 쓴다.
    Result<void> CopyInherited(const PropertyPath& path) noexcept;

    // 줄과 값을 읽을 MaterialInstance다. 함수 인스턴스면 그 임시 인스턴스를 먼저 채운다. isWhole이
    // 거짓이면 이 인스턴스의 값만 옮긴다.
    Result<ObjectHandle> OpenSource(bool isWhole) noexcept;
    // OpenSource의 객체가 기대는 에셋을 읽는 길이다.
    AppliedAssetReader* SourceReader() const noexcept;
    // 대신 읽는 함수 인스턴스다(머티리얼 인스턴스면 null).
    ObjectHandle SourceFunction() const noexcept;
    // 지금 부모의 줄을 만든다. 실패해도 listed.assets는 그때까지 읽은 것이다.
    Result<void> ListRows(MaterialInstanceRows& listed) noexcept;
    // 줄을 다시 만들고 값을 읽는다. 다른 쪽이 에셋을 잡고 있으면 거짓이다(다음에 다시 한다).
    bool ReadRows() noexcept;
    // listed의 줄로 바꾼다. 화면이 달라져야 하면 참이다. 오류: MaterialInstanceDocument::Replace.
    Result<bool> TakeRows(MaterialInstanceRows& listed) noexcept;
    // 레이어 스택을 다시 읽는다. 바뀌었으면 참이다. 오류: ReadMaterialInstanceLayers.
    Result<bool> ReadLayers() noexcept;
    // 줄은 그대로 두고 값만 다시 읽는다.
    bool ReadValues() noexcept;
    Result<void> ReadSettings() noexcept;
    // 인스턴스의 속성을 out에 읽는다. 덮지 않은 속성은 inherited의 값이다.
    Result<void> ReadOwnSettings(const MaterialInstanceObject& inherited,
                                 MaterialInstanceObject& out) noexcept;
    // 맞춘 속성만 인스턴스에서 다시 읽는다.
    Result<void> ReadStoredSettings() noexcept;
    // 줄의 값을 값 객체에 보인다.
    void ShowRows() noexcept;
    // 대리 값이 바뀌었음을 화면에 알린다.
    void NoteShown() noexcept;

    void Remember(const MaterialInstanceRow& row) noexcept;
    // row의 기억한 값이다. 없으면 거짓이다. 기억은 남는다(쓰기가 거절되거나 undo한 뒤 다시 켤 수
    // 있다).
    bool Recall(const MaterialInstanceRow& row, MaterialInstanceRowValue& out) const noexcept;
    void Reject(StringView title, ErrorCode error) noexcept;
    void MarkPending(bool rows) noexcept;
    void Stop() noexcept;

    Allocator& allocator_;
    EditorPackageSet& packages_;
    const MaterialCookCatalog& catalog_;
    EditCommands& assetCommands_;
    AppliedAssetReader* applied_;
    // 에셋 문서다.
    EditDocument* owner_ = nullptr;
    ObjectHandle instance_{};
    UniquePtr<MaterialFunctionInstanceStandIn> standIn_;
    // MaterialInstanceObject의 parent와 functionParent 필드다.
    Guid parentField_{};
    Guid functionParentField_{};
    UniquePtr<ObjectRegistry> objects_;
    UniquePtr<MaterialInstanceDocument> document_;
    UniquePtr<EditDocuments> proxyDocuments_;
    UniquePtr<EditCommands> proxyCommands_;
    MaterialDependencies dependencies_;
    MaterialSettingMemory memory_;
    Array<RememberedValue> remembered_;
    MaterialInstanceLayers layers_;
    usize unknownOverrides_ = 0;
    // 지금 그래프가 profile을 쓰는가다(줄을 만들 때 함께 읽는다).
    bool usesSubsurfaceProfile_ = false;
    bool usesSpecularProfile_ = false;
    bool usesToonProfile_ = false;
    ErrorCode listError_ = ErrorCode::None;
    uint64 revision_ = 1;
    // 자기 편집을 쓰는 중이다(그 통지는 다시 만들 까닭이 아니다).
    bool writing_ = false;
    // 줄을 다시 만들어야 한다. 값만 다시 읽을 때는 valuesPending_이다.
    bool rowsPending_ = false;
    bool valuesPending_ = false;
    // 끌기 중에 연 에셋 Transaction이다(없으면 0).
    uint64 live_ = 0;
    // 끄는 동안 쓴 값이 줄의 보임이나 속성을 바꿨다. 놓을 때 줄을 다시 만든다.
    bool liveChangesRows_ = false;
    // 이 끌기는 놓을 때 한 번에 쓴다(Transaction을 열지 못했거나 값이 거절됐다).
    bool liveBlocked_ = false;
    // 열린 대리 편집의 이름이다.
    String liveTitle_;
    LayerWriter layerWriter_{};
    ChangeHandler onPending_{};
    ChangeHandler onRowsChanged_{};
    RejectedHandler onRejected_{};
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
