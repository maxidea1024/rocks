#pragma once

#include "MeshEditorWindow.h"

#include <EditorBackend/Documents/DocumentListener.h>
#include <Inspector/InspectorAssetContext.h>
#include <Inspector/InspectorLayoutBuilder.h>

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class JsonValue;
class JsonWriter;
class SkeletalMesh;
class StaticMesh;
struct MeshMaterialSlot;
struct MeshSourceData;
struct SectionSlot;
template <class S>
class StructRefArray;

} // namespace rocks

namespace rocks::ui {

class Button;
class EditableTextBox;
class Element;
class MessageDialog;

} // namespace rocks::ui

namespace rocks::editor {

class EditCommands;
class EditDocument;
class InspectorObjectEntryBox;

// 메시 편집기 창의 Details 상태다(Docs/Design/MeshEditor 8.2절 — UE FPersonaMeshDetails·
// FStaticMeshDetails + FMeshMaterialsLayout). 창이 만들어 쥐고, 세부 공장에 인스턴스 배치
// (AssetDetailsArgs::instanceLayouts — 메시 타입, Customize)로 건다. MX2b1은 Material Slots
// 범주(머리 행·슬롯 행 — 8.3절)와 범주 순서(8.4절)다.
//
// 값 맞추기: 문서 revision마다 지금 모양(슬롯 수·슬롯 사용·덧씌움 줄 보임·LOD마다 섹션 수)을 다시
// 구한다. 모양이 바뀌면 보기 다시 짓기를 요청하고, 그대로면 살아 있는 행 요소의 값만 맞춘다(이름
// 칸은 초점이 있고 편집 중이면 그대로). 원본 LOD의 묶음 슬롯 이름은 원본 정체(위상과 묶음 이름
// 속성의 bulk 내용)로 기억해 이름·머티리얼 바꾸기에 원본을 다시 열지 않는다.
//
// 쓰기: 모두 EditFields 한 번(UE Transaction 제목 — 8.3절 6 표)이다. 같은 값이면 기록이 없다.
// 명령이 Success가 아니면 Warning 로그다.
//
// 수명: SharedPtr::TryMake로 만든다. Start부터 Release까지 문서·편집 명령을 빌린다. Release는 세부
// 내용 release 뒤에 창이 부른다. 행 요소는 그 뒤에도 격자가 다음 배치까지 쥐므로 행 delegate는 이
// 객체를 약하게 잡는다: Release 뒤나 이 객체가 사라진 뒤에 불리면(초점을 잃은 이름 칸의 확정 등)
// 아무것도 하지 않는다. 소유 스레드(편집기 UI 스레드) 전용이다.
//
// 사용 예(창):
//   auto layout = SharedPtr<MeshDetailsLayout>::TryMake(allocator, allocator);
//   if (auto started = layout.Value()->Start({.kind = kind, .document = document,
//                                             .commands = commands, .mesh = mesh});
//       !started) { return started; }
//   layouts_[0] = {.type = meshType, .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::
//                      CreateRaw(layout.Value().Get(), &MeshDetailsLayout::Customize)};
class MeshDetailsLayout final : public EnableSharedFromThis<MeshDetailsLayout>,
                                private DocumentListener {
public:
    // 지우기 경고의 답이다(참이면 지운다).
    using ConfirmReply = Delegate<void(bool)>;
    // 지우기 경고를 묻는 hook이다(시험 — 비었으면 MessageDialog OkCancel).
    using ConfirmHook = Delegate<void(ConfirmReply&&)>;

    struct StartArgs {
        MeshEditorKind kind = MeshEditorKind::Static;
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
    };

    explicit MeshDetailsLayout(Allocator& allocator) noexcept;
    ~MeshDetailsLayout() noexcept;

    MeshDetailsLayout(const MeshDetailsLayout&) = delete;
    MeshDetailsLayout& operator=(const MeshDetailsLayout&) = delete;

    // 문서 구독을 건다. 오류: 문서·편집 명령·메시가 없음 InvalidArgument, 이미 시작함
    // AlreadyExists, 구독 오류.
    Result<void> Start(const StartArgs& args) noexcept;
    // 문서 구독을 풀고 열린 지우기 경고를 닫는다(두 번째는 아무것도 하지 않는다).
    void Release() noexcept;

    // 인스턴스 배치 함수다(짓기마다 — 8.2절 4).
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;

    void SetConfirmDeleteHook(ConfirmHook&& hook) noexcept {
        confirmDelete_ = Move(hook);
    }

    // ---- 행이 부르는 동작(시험도 부른다 — 8.3절 6 표) ----

    // 끝에 기본 슬롯 하나를 더한다.
    void AddSlot() noexcept;
    // 슬롯 slot을 지운다(CanDeleteSlot이 거짓이면 Warning — 단추가 꺼져 있다). 창에서 처음이면
    // 경고를 묻고, 답하기 전에 문서가 바뀌었으면 Warning 뒤 지우지 않는다(번호가 다른 슬롯일 수
    // 있다).
    void DeleteSlot(uint32 slot) noexcept;
    // 슬롯 이름을 text로(빈 글 = None).
    void RenameSlot(uint32 slot, StringView text) noexcept;
    // 머티리얼을 바꾼다(이름 채우기 — 8.3절 8).
    void SetSlotMaterial(uint32 slot, ObjectHandle material) noexcept;
    void SetSlotOverlay(uint32 slot, ObjectHandle material) noexcept;
    // 되돌리기 화살표: 머티리얼이 있으면 null을 쓴다.
    void ResetSlot(uint32 slot) noexcept;
    void CopySlot(uint32 slot) noexcept;
    void PasteSlot(uint32 slot) noexcept;
    void CopyList() noexcept;
    void PasteList() noexcept;

    // ---- 읽기(행·시험) ----

    uint32 SlotCount() const noexcept;
    // 슬롯을 쓰는 섹션이 있는지다(마지막 모양 — 8.5절 사용 표).
    bool IsSlotUsed(uint32 slot) const noexcept;
    // 슬롯을 지울 수 있는지다: 쓰는 섹션이 없고 모든 LOD의 원본을 읽었다(읽지 못한 LOD가 있으면
    // 쓰는지 알 수 없다).
    bool CanDeleteSlot(uint32 slot) const noexcept;
    // 덧씌움 줄이 보이는지다(CVar 또는 값 — 8.3절 5).
    bool IsOverlayShown(uint32 slot) const noexcept;
    // 원본을 연 수다(시험 — 이름 바꾸기가 원본을 다시 열지 않음).
    uint32 SourceLoads() const noexcept {
        return sourceLoads_;
    }

private:
    // 묶음 슬롯 이름을 정하는 원본 정체다: 위상과 묶음 속성 MaterialSlotName의 bulk 내용(이름은
    // 위상과 다른 bulk라 이름만 바뀐 원본은 위상이 같다)이다.
    struct SourceKey {
        bool SameContent(const SourceKey& other) const noexcept {
            return groups == other.groups && hasNames == other.hasNames &&
                   topology.SameContent(other.topology) && names.SameContent(other.names);
        }

        BulkDataRef topology{};
        BulkDataRef names{};
        bool hasNames = false;
        uint32 groups = 0;
    };

    // 한 원본 LOD의 기억한 묶음 슬롯 이름이다.
    struct LodNames {
        explicit LodNames(Allocator& allocator) noexcept : names(allocator) {
        }

        bool loaded = false;
        // 거짓이면 이 원본을 읽지 못했다(원본이 바뀔 때까지 다시 열지 않는다).
        bool readable = false;
        SourceKey key{};
        Array<String> names;
    };

    // 행 모양이다(바뀌면 다시 짓는다).
    struct Shape {
        explicit Shape(Allocator& allocator) noexcept
            : used(allocator), overlay(allocator), sections(allocator) {
        }

        bool operator==(const Shape& other) const noexcept;

        uint32 slots = 0;
        // 모든 LOD의 원본을 읽어 used가 완전한지다.
        bool usageKnown = true;
        Array<bool> used;
        Array<bool> overlay;
        Array<uint32> sections;
    };

    // 슬롯 행의 살아 있는 요소다(마지막으로 만든 것 — 약한 참조).
    struct SlotWidgets {
        WeakPtr<InspectorObjectEntryBox> material;
        WeakPtr<InspectorObjectEntryBox> overlay;
        WeakPtr<ui::EditableTextBox> name;
        WeakPtr<ui::Button> remove;
        // 마지막으로 맞춘 문서 값이다(칸 글이 이것과 다르면 편집 중이다).
        Name shownName;
    };

    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;

    // 지금 모양을 out에 구한다(사용 표 — 원본 LOD마다 ResolveSectionSlots). resolved가 있으면
    // LOD마다 섹션 슬롯도 남긴다(지우기 번호 고침).
    Result<void> ReadShape(Shape& out, Array<Array<SectionSlot>>* resolved) noexcept;
    // 원본 정체를 구한다.
    Result<SourceKey> KeyOf(const MeshSourceData& data) const noexcept;
    // 원본 LOD lod의 묶음 슬롯 이름을 기억에서 주거나(정체가 같으면) 원본을 열어 읽는다. 원본을
    // 읽지 못하면 Warning 뒤 readable이 거짓인 항목이다(오류는 할당 실패·준비 안 됨뿐이다).
    Result<const LodNames*> GroupNames(uint32 lod, const MeshSourceData& data) noexcept;
    // 지금 값으로 살아 있는 요소를 맞춘다.
    void SyncWidgets() noexcept;
    // 이름 칸 box의 확정이다. box가 슬롯의 살아 있는 칸이 아니면(다시 지어 번호가 다른 슬롯일 수
    // 있다) 쓰지 않는다.
    void CommitSlotName(uint32 slot, const WeakPtr<ui::EditableTextBox>& box,
                        StringView text) noexcept;
    // 지우기 경고의 답이다(revision은 물을 때 문서 revision).
    void AnswerDelete(uint32 slot, uint64 revision, bool accepted) noexcept;
    // 지금 상태를 다시 읽어 지울 수 있으면 지운다.
    void RemoveSlot(uint32 slot) noexcept;

    // 행 공장이다(MeshDetailsSlots.cpp).
    Result<void> AddRows(InspectorLayoutBuilder& layout) noexcept;
    Result<SharedPtr<ui::Element>> MakeHeaderValue(Allocator& allocator,
                                                   const InspectorRowUi& ui) noexcept;
    Result<SharedPtr<ui::Element>> MakeSlotValue(Allocator& allocator, const InspectorRowUi& ui,
                                                 uint32 slot) noexcept;
    Result<SharedPtr<ui::Element>> MakeNoMaterials(Allocator& allocator,
                                                   const InspectorRowUi& ui) noexcept;

    // 슬롯의 지금 머티리얼·덧씌움이다(에셋 칸이 읽는다 — 없는 슬롯은 빈 값).
    struct Materials {
        ObjectHandle material{};
        ObjectHandle overlay{};
    };
    Materials SlotMaterials(uint32 slot) const noexcept;

    // 메시 값을 읽는다(읽기 Borrow 동안 fn(view) — 실패는 그 오류).
    struct MeshView {
        StructRefArray<MeshMaterialSlot>* slots = nullptr;
        StaticMesh* staticMesh = nullptr;
        SkeletalMesh* skeletalMesh = nullptr;
    };
    using MeshVisitor = Delegate<Result<bool>(const MeshView&)>;
    Result<bool> VisitMesh(bool write, const MeshVisitor& visit) const noexcept;
    // EditFields 한 번이다(fields는 도구 이름 — 8.3절 6). apply는 쓰기 Borrow 안에서 불린다
    // (바꿨으면 참).
    void Edit(Span<const StringView> fields, StringView title, const MeshVisitor& apply) noexcept;
    // 종류별 UE 제목이다.
    StringView Title(StringView skeletal, StringView staticMesh) const noexcept;
    // material 대표 객체의 에셋 이름(논리 경로 끝)을 out에 쓴다.
    Result<void> AssetNameOf(ObjectHandle material, String& out) const noexcept;
    // 슬롯 하나의 JSON 객체를 쓴다.
    Result<void> WriteSlotJson(JsonWriter& writer, const MeshMaterialSlot& slot) noexcept;
    // 클립보드 글의 슬롯 하나(JSON 객체)에서 머티리얼·덧씌움을 읽는다(키가 없으면 has가 거짓).
    struct PastedSlot {
        bool hasMaterial = false;
        bool hasOverlay = false;
        ObjectHandle material{};
        ObjectHandle overlay{};
    };
    Result<void> ReadPastedSlot(JsonValue value, PastedSlot& out) noexcept;
    // 붙여넣기 쓰기(앞에서부터 slots 수만큼).
    void ApplyPasted(Span<const PastedSlot> slots, uint32 first, StringView title) noexcept;
    void Warn(StringView action, ErrorCode error) const noexcept;

    Allocator& allocator_;
    MeshEditorKind kind_ = MeshEditorKind::Static;
    EditDocument* document_ = nullptr;
    EditCommands* commands_ = nullptr;
    ObjectHandle mesh_{};
    bool started_ = false;
    uint64 requests_ = 0;
    InspectorAssetContext assets_{};
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    Shape shape_;
    Array<LodNames> lodNames_;
    Array<SlotWidgets> slotWidgets_;
    ConfirmHook confirmDelete_{};
    // 열린 지우기 경고다(답할 때까지 쥔다).
    SharedPtr<ui::MessageDialog> dialog_;
    bool deleteWarningConsumed_ = false;
    uint32 sourceLoads_ = 0;
};

} // namespace rocks::editor
