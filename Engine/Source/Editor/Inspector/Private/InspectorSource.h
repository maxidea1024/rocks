#pragma once

#include "InspectorBuilder.h"
#include "InspectorNode.h"

#include <Core/Containers/HashSet.h>
#include <Core/Math/Rotator.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorAssetContext.h>
#include <Inspector/InspectorClassLayout.h>
#include <EditorBackend/Documents/FieldSuggestions.h>
#include <EditorBackend/InspectorDefaultsProvider.h>
#include <Inspector/InspectorEditGate.h>
#include <Inspector/InspectorTargets.h>
#include <Inspector/InspectorPreferences.h>
#include <Inspector/InspectorRowCompanion.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorViewState.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <ReflectionText/TextValue.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class PropertyGrid;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
struct InspectorButtonRow;
struct InspectorElements;

// quaternion 행의 멤버 수다(x·y·z·w — 29장 ST6d2b 회전 편집).
inline constexpr uint32 InspectorRotationMemberCount = 4;

// 비율 행의 멤버 수다(x·y·z — 29장 ST6d2c2 배율 잠금).
inline constexpr uint32 InspectorRatioMemberCount = 3;

// 리플렉션 격자 원본이다(Docs/Design/RocksStrata 29장 STD108·STD118 — UE SDetailsView의 원본 몫과
// IPropertyRowGenerator). 대상(InspectorTargets)을 받아 기준 타입(대상 타입들의 가장 깊은 공통
// 조상 — UE FObjectPropertyNode::SetBestBaseClass)의 노출 필드로 마디 표를 짓고(InspectorBuilder),
// 마디마다 모든 대상의 값을 읽어 같음·다름·읽기 실패를 둔다. Element 없이 쓸 수 있다(헤드리스 —
// 시험이 창 없이 행·읽기·쓰기를 본다). 쓰기는 편집 명령으로만 간다(STD110 — 끌기는 한 번에
// 하나). 값 칸은 등록부 공장이 만들고(MakeValueElement) 다시 읽기 뒤 SyncCells로 다시 보인다
// (통지 연결은 InspectorView). 소유 스레드(문서 스레드) 전용이고, 대상 문서·편집 명령보다 오래 살지
// 않는다.
//
// 사용 예:
//   InspectorSource source(allocator);
//   const ObjectHandle selected[] = {component};
//   if (auto set = source.SetTargets({.document = &document, .objects = selected}); set) {
//       for (uint32 index = 0; index < source.RootCount(); ++index) { ... }
//   }
class InspectorSource final : public ui::PropertyGridSource {
public:
    explicit InspectorSource(Allocator& allocator) noexcept;
    ~InspectorSource() override;

    InspectorSource(const InspectorSource&) = delete;
    InspectorSource& operator=(const InspectorSource&) = delete;

    // 대상을 바꾸고 표를 다시 지은 뒤 값을 읽는다(29.4절 1). 문서가 담지 않거나 타입을 얻지 못하는
    // handle은 빼고 Warning, InspectorMaxTargets를 넘는 대상은 버리고 Warning 한 번이다. 남은
    // 대상이 없으면 빈 원본이다. 마디가 InspectorMaxNodes에 이르면 자르고 Warning이다. 오류: 기준
    // 타입 조회·표 짓기 오류(원본은 빈 원본이 된다), 할당 실패.
    Result<void> SetTargets(const InspectorTargets& targets) noexcept;

    // 대상과 표를 비운다(빈 Inspector).
    void ClearTargets() noexcept;

    // 문서가 이미 사라졌을 때 대상과 표를 비운다(레벨 닫힘 통지 — 29장 ST6 리뷰). 명령·문서를
    // 부르지 않는다: 진행 중인 끌기는 명령 쪽이 문서 닫기 때 취소했고(CancelDocumentDrags), 회전·
    // 비율 끌기의 열린 Transaction은 문서 기록부와 함께 사라졌다. 끌기가 있었으면 Warning.
    void ForgetDocument() noexcept;

    // 값 마디마다 모든 대상의 값을 다시 읽어 다름·읽기 실패를 고친다(표는 그대로 — STD113의 값
    // 몫). 읽기 실패는 한 번 읽기에 Warning 한 줄(첫 행·행 수 — 같은 첫 행·오류는 한 번만)이다.
    void ReadValues() noexcept;
    // 기준값 제공자의 되돌리기 안인지다(보기는 그동안 바로 다시 읽지 않는다 — 표를 쓰는 중이다).
    bool IsResetting() const noexcept {
        return resetting_;
    }

    // 공장이 만든 살아 있는 값 칸을 다시 보인다(STD113 — ReadValues 뒤). focus는 초점 잎
    // 요소(없으면 null)다. 그 요소를 담은 칸과 끌기 중인 행의 칸은 건너뛴다(사용자가 편집 중인
    // 글자를 덮지 않는다 — UE와 같다). 격자가 버린 칸은 목록에서 뺀다. 실패한 칸은 다시 보이기 한
    // 번에 Warning 한 줄(첫 행·칸 수)이다.
    void SyncCells(const ui::Element* focus) noexcept;
    // 초점 때문에 SyncCells가 건너뛴 채 남은 칸이 있는지다. 초점이 떠나면 보기가 다시 읽는다.
    bool HasSkippedCells() const noexcept;

    // 다시 보일 수 있는 값 칸 수다(격자가 아직 쥔 칸 — 시험).
    usize LiveCellCount() const noexcept;

    // 대상 중 문서가 더는 담지 않는 것(지워진 대상)이 있는지다(29.4절 1).
    bool HasMissingTargets() const noexcept;

    // 지워진 대상을 빼고 표를 다시 짓는다(남은 대상이 없으면 빈 원본 — 29.4절 1). 오류는
    // SetTargets와 같다.
    Result<void> DropMissingTargets() noexcept;

    // 배치가 정한 고급 행 펼침(InspectorLayoutBuilder::SetShowAdvanced)을 grid에 놓는다(29장 ST6d7
    // — 표를 다시 지은 뒤 한 번, 그 밖에는 아무 일도 없다). grid는 새 표를 읽은(Refresh) 뒤여야
    // 한다. 펼침 기억은 바꾸지 않는다. 배치가 펼치라고 한 묶음(InspectorCustomGroup::expandOnBuild)
    // 도 이때 펼치고, 이것은 기억한다.
    void ApplyShowAdvanced(ui::PropertyGrid& grid) noexcept;

    // 마지막 ReadValues가 지을 때와 다른 컨테이너 원소 수(또는 같음·다름)를 보았는지다(29장 ST6b3b
    // 세부 3 — 표를 다시 지어야 한다, STD113). Rebuild·SetTargets가 끈다.
    bool StructureChanged() const noexcept {
        return structureChanged_;
    }

    // 같은 대상으로 표를 다시 짓는다(원소 수가 바뀐 뒤 — 펼침은 키가 같아 이어진다). 오류는
    // SetTargets와 같다.
    Result<void> Rebuild() noexcept;

    Span<const ObjectHandle> Targets() const noexcept {
        return targets_.View();
    }

    // 대상 문서다(대상이 없으면 null).
    EditDocument* Document() const noexcept {
        return document_;
    }

    // 값을 바꿀 수 있는지다: 편집 명령 목록이 있고 대상 문서가 읽기 전용이 아니다(쓸 수 없는
    // 콘텐츠의 에셋 창 — Docs/Design/RocksStrata 29장 29.4절 4, MaterialEditor 5.7절 ME1b4 세부 4).
    // 거짓이면 모든 행이 읽기 전용이다. 문서 읽기 전용은 부를 때마다 본다.
    bool CanEdit() const noexcept;

    // 기준 타입이다(대상이 없으면 빈 lease — HasBaseType 거짓).
    bool HasBaseType() const noexcept;
    TypeId BaseType() const noexcept;

    // persistId가 같은 마디의 키다(없으면 0 — 시험·펼침 복원).
    uint64 FindKey(StringView persistId) const noexcept;

    // 단일 속성 보기의 행 키다(29장 ST6d3c): 기준 타입의 맨 위 필드(실효 이름 — toolName, 비면
    // name)가 field인 행이 값 칸 있는 행(값·값 struct·Optional이고 그 값 공장이 등록부에 있음)이면
    // 그 키, 없는 필드·숨긴 필드·범주·컨테이너·Instanced·공장 없는 행이면 0이다.
    uint64 FindTopFieldRow(StringView field) const noexcept;

    // 행의 복사 글자다(클립보드 복사와 같은 단일 값 표기 — struct 행은 "(X=1,Y=2,Z=3)" 꼴). 단일
    // 속성 보기가 값 바뀜을 견준다. 오류: 복사할 수 없는 행(없는 키·섞인 값·읽기 실패) Unsupported,
    // 읽기·형식 오류.
    Result<void> CopyText(uint64 key, String& out) const noexcept;

    // key 행의 값 연결이다(없는 키도 handle은 만든다 — IsValid가 거짓).
    FieldHandle Handle(uint64 key) noexcept {
        return FieldHandle(*this, key);
    }

    // FieldHandle의 몫이다(29장 STD109·STD110 — 오류·결과 규칙은 FieldHandle 주석).
    const FieldSchema* FieldOf(uint64 key) const noexcept;
    Result<void> PathMetasOf(uint64 key, Array<const FieldEditorMeta*>& out) const noexcept;
    ValueType TypeOf(uint64 key) const noexcept;
    Optional<InspectorSliderRange> RowSliderRange(uint64 key) const noexcept;
    bool RowAcceptsAsset(uint64 key, AssetId asset) const noexcept;
    // 색인에 있는 asset의 대표 형이 base를 만족하는지다(RestrictFieldAsset).
    bool IsAssetOfType(AssetId asset, TypeId base) const noexcept;
    // RowAcceptsAsset을 부르는 조건이다(InspectorAssetTarget::accepts).
    Delegate<bool(AssetId)> RowAssetGate(uint64 key) const noexcept;
    Result<CommandResult> EditContainer(uint64 key, ContainerOp op) noexcept;
    Result<InspectorShape> ShapeOf(uint64 key) const noexcept;
    Result<uint32> PropertyBagCountOf(uint64 key) const noexcept;
    Result<CommandResult> SetOptional(uint64 key, bool set) noexcept;
    Result<CommandResult> SetInstancedType(uint64 key, TypeId type) noexcept;
    Result<void> StructChoices(uint64 key, Array<InspectorTypeChoice>& out) const noexcept;
    Result<void> ClassChoices(uint64 key, Array<InspectorTypeChoice>& out) const noexcept;
    Result<Text> ClassName(uint64 key, TypeId type) const noexcept;
    Result<void> ValueOptions(uint64 key, Array<String>& out) const noexcept;
    // 글 값 행의 필드에 문서가 제안하는 목록이다(없으면 null).
    const FieldSuggestions* SuggestionsOf(uint64 key) const noexcept;
    // 마디가 후보 콤보 행인지다(String·Name 값 마디이고 필드에 후보 함수가 있거나, 배치가 후보를 준
    // String·Name·Guid 값 마디 — LZ5e3, ST6d16).
    static bool HasValueOptions(const InspectorNode& node) noexcept;
    // 원소 수·모양이 바뀌었으면 표를 다시 짓는다(실패는 Warning).
    void RebuildIfChanged() noexcept;
    // 마디의 필드 공장이다(Localization 8.4절 LZ5e5b3 — 그 필드 자신의 값·struct·Optional 행만,
    // 원소 행은 아니다. 등록부가 없거나 공장이 없으면 null).
    InspectorValueFactory FieldFactoryOf(const InspectorNode& node) const noexcept;
    // 마디의 값 칸 공장이다(필드 공장, 없으면 등록부의 값 형식 공장 — 없으면 null).
    InspectorValueFactory FactoryOf(const InspectorNode& node) const noexcept;
    // 마디가 엔티티 참조(SoftEntityId) 행인지다(29장 ST6d16 — 필드, 원소, Map 값).
    static bool IsEntityReference(const InspectorNode& node) noexcept;
    Result<InspectorReferenceValue> ReadReference(uint64 key) const noexcept;
    Result<CommandResult> WriteReference(uint64 key, ObjectHandle object) noexcept;
    // struct 공장이 멤버 행을 보이지 않게 등록했는지다(InspectorStructCellOptions).
    bool HidesMembers(const InspectorNode& node) const noexcept;
    Result<void> ObjectChoices(uint64 key, Array<InspectorObjectChoice>& out) const noexcept;
    Result<ObjectHandle> SelectedObject(uint64 key) const noexcept;
    Result<CommandResult> SelectReferenced(uint64 key) noexcept;
    // 이름 줄이 보일 객체다(47장 47.1절 — UE ComponentsAndActorsUseNameArea): World 문서면 대상이
    // 모두 속한 Actor, 아니면 하나뿐인 대상이다. 하나로 정해지지 않으면 null이다.
    ObjectHandle NamedObject() const noexcept;
    // NamedObject의 이름 Text다(29장 ST6d3a — Outliner 행과 같은 규칙: Actor면 label 값, 비었거나
    // Actor가 아니면 형식 표시 이름 Text — Docs/Design/Localization 6.2절 LZ5a3b2). 그 객체가
    // 없으면 WrongContext, 그 밖은 Actor 읽기·TypeDisplayName 오류, 할당 실패 OutOfMemory.
    Result<Text> TargetName() const noexcept;
    // 대상이 속한 Actor들을 겹치지 않게 out에 더한다(World 문서가 아니거나 Actor에 속하지 않은
    // 대상이 있으면 더하지 않는다). 이름 줄이 여럿의 이름을 한꺼번에 바꿀 때 쓴다. 오류: 할당 실패.
    Result<void> NamedActors(Array<ObjectHandle>& out) const noexcept;
    // 이름 줄 아이콘의 타입과 그 등록부다: NamedObject의 타입, 여럿이면 대상의 기준 타입(UE
    // BuildObjectNameArea의 공통 클래스). World 문서가 아니거나 읽지 못하면 등록부가 null이다
    // (아이콘이 없다).
    TypeRegistry* NamedType(TypeId& type) const noexcept;
    Result<void> AssetChoices(uint64 key, Array<InspectorAssetChoice>& out) const noexcept;
    Result<AssetId> SelectedAsset(uint64 key) const noexcept;
    Result<void> BrowseToAsset(uint64 key) const noexcept;
    bool PicksAssets(uint64 key) const noexcept;
    Result<AssetId> AssetOfObject(uint64 key, ObjectHandle object,
                                  bool& representative) const noexcept;
    Result<ObjectHandle> OpenAssetObject(uint64 key, AssetId asset) const noexcept;
    Result<void> SuggestAssetPath(uint64 key, StringView suffix, String& folder,
                                  String& name) const noexcept;
    Result<bool> AcceptsAsset(uint64 key, AssetId asset) const noexcept;
    Result<void> AssetDisplayName(uint64 key, AssetId asset, String& out) const noexcept;
    Result<void> AssetReference(uint64 key, String& out) const noexcept;
    Result<AssetId> ParseAsset(uint64 key, StringView text) const noexcept;
    bool CanEditAsset(uint64 key) const noexcept;
    Result<void> EditAsset(uint64 key) const noexcept;
    // 지금 에셋 문맥이다(FieldHandle::AssetBrowsing).
    const InspectorAssetContext& AssetContext() const noexcept {
        return assets_;
    }

    // key 행 값의 에셋이다(객체 참조는 값 객체가 든 패키지 에셋 — 대상마다 다르거나 비면
    // NotFound).
    Result<AssetId> CurrentAsset(uint64 key) const noexcept;
    Result<InspectorValueState> ReadField(uint64 key, FieldValue& out) const noexcept;
    bool CanWrite(uint64 key) const noexcept;
    Result<CommandResult> WriteField(uint64 key, const FieldValue& value) noexcept;
    Result<void> ReadEachField(uint64 key, Array<FieldValue>& out) const noexcept;
    // key 행의 대상 객체마다 path를 풀어 읽는다(규칙은 FieldHandle::ReadTarget 주석).
    Result<InspectorValueState> ReadTarget(uint64 key, StringView path,
                                           FieldValue& out) const noexcept;
    // 규칙은 FieldHandle::Path·Targets·EditTargets 주석이다.
    PropertyPath PathOf(uint64 key) const noexcept;
    Span<const ObjectHandle> TargetsOfRow(uint64 key) const noexcept;
    bool HasTargetOfType(uint64 key, TypeId type) const noexcept;
    Result<CommandResult> EditTargets(uint64 key, Span<const Guid> fields,
                                      const Delegate<Result<bool>(ObjectHandle, uint32)>& apply,
                                      StringView title) noexcept;
    Result<CommandResult> WriteText(uint64 key, Span<const TextEditRequest> requests) noexcept;
    Result<CommandResult> BeginDrag(uint64 key) noexcept;
    Result<CommandResult> StepDrag(uint64 key, const FieldValue& value, bool commit) noexcept;
    Result<CommandResult> CancelDrag(uint64 key) noexcept;
    // struct 행 key의 자식 중 필드 도구 이름이 member인 행의 키다(없으면 0 — ST6b3a 세부 2).
    uint64 MemberKey(uint64 key, StringView member) const noexcept;
    // 멤버 행 key를 담은 struct 행의 키다(없으면 0).
    uint64 ParentKey(uint64 key) const noexcept;
    uint32 TargetCount(uint64 key) const noexcept;
    // 필드 공장을 뺀 이 행의 공장이다(없으면 null).
    InspectorValueFactory TypeFactory(uint64 key) const noexcept;
    // 행의 짝이다(29장 STD418 — 규칙은 FieldHandle::SetCompanion 주석).
    Result<void> SetCompanion(uint64 key, UniquePtr<InspectorRowCompanion> companion) noexcept;
    InspectorRowCompanion* Companion(uint64 key) const noexcept;
    // title이 비면 행 제목("Edit {Name}" — 구획 행 "Set {이름}")이다(붙여넣기는 "Paste ..." —
    // ST6d2c1).
    Result<CommandResult> WriteMembers(uint64 key, Span<const InspectorMemberValue> values,
                                       StringView title = {}) noexcept;
    // struct 멤버를 C++ 값으로 읽고 고친다(29장 ST6d23 — 규칙은 FieldHandle::VisitMember 주석).
    Result<void> VisitMember(uint64 key, StringView member, TypeId type,
                             const InspectorMemberVisitor& visitor) const noexcept;
    Result<CommandResult> EditMember(uint64 key, StringView member, TypeId type,
                                     const InspectorMemberEditor& editor,
                                     StringView title) noexcept;
    Result<CommandResult> BeginMemberEdit(uint64 key, StringView title) noexcept;
    Result<CommandResult> EndMemberEdit(uint64 key, bool keep) noexcept;
    // quaternion 행 회전 편집이다(29장 ST6d2b — 규칙은 FieldHandle::SetRotationAxis 주석).
    // quaternion 행의 축별 Euler 각이다(규칙은 FieldHandle::ReadRotationAxes 주석).
    Result<void> ReadRotationAxes(uint64 key,
                                  Optional<double> (&out)[InspectorRotationAxisCount]) noexcept;
    Result<CommandResult> SetRotationAxis(uint64 key, InspectorRotationAxis axis,
                                          double degrees) noexcept;
    Result<CommandResult> BeginRotationDrag(uint64 key) noexcept;
    Result<CommandResult> StepRotationDrag(uint64 key, InspectorRotationAxis axis, double degrees,
                                           bool commit) noexcept;

    // 플랫폼별 값 행의 몫이다(29장 ST6d8 — 규칙은 FieldHandle 주석).
    Result<void> PlatformChoices(uint64 key, Array<String>& out) const noexcept;
    bool CanAddPlatform(uint64 key) const noexcept;
    bool CanRemovePlatform(uint64 key) const noexcept;
    Result<CommandResult> AddPlatform(uint64 key, StringView platform) noexcept;
    Result<CommandResult> RemovePlatform(uint64 key) noexcept;

    Result<TypeLease> AcquireEnum(uint64 key) const noexcept;
    Result<Name> MakeName(uint64 key, StringView text) const noexcept;
    Result<void> NameText(uint64 key, Name name, String& out) const noexcept;

    // 값 칸 공장 등록부와 UI 문맥이다(29장 STD112 — 보기가 준다, null이면 MakeValueElement가
    // NotReady). 등록부는 원본보다 오래 산다.
    void SetValueEditors(const InspectorValueEditors* editors, InspectorUiContext context) noexcept;

    // 에셋 참조 행의 에셋 문맥이다(29장 ST6b3d 세부 5 — 보기가 준다, 비면 에셋 후보·고르기가
    // NotReady). 문맥의 세션·브라우저 연결은 원본보다 오래 산다.
    void SetAssetContext(InspectorAssetContext context) noexcept {
        assets_ = context;
    }

    // 보기 기억이다(29장 ST6c1 세부 8 — 보기가 준다, null이면 펼침을 기억하지 않고 격자 기본을
    // 쓴다). 상태는 원본보다 오래 산다.
    void SetViewState(InspectorViewState* state) noexcept {
        state_ = state;
    }

    // 진행 중인 끌기의 행 키다(없으면 0).
    uint64 DragKey() const noexcept {
        return dragKey_;
    }

    // 마지막으로 값을 읽은 문서 revision이다(명령 header의 expectedRevision — 29.4절 5).
    uint64 ReadRevision() const noexcept {
        return readRevision_;
    }

    // PropertyGridSource다(29.4절 — 범주 → 묶음 → 값·struct 마디).
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    bool Describe(uint64 key, ui::PropertyGridItem& out) const noexcept override;
    // 값 칸은 등록부 공장이 만든다(struct 행은 struct 공장, 없으면 빈 칸 — 29장 STD112). 오류:
    // 등록부 없음 NotReady, 없는 키 NotFound, 범주·묶음 행 Unsupported, 공장 오류.
    Result<SharedPtr<ui::Element>> MakeValueElement(const ui::PropertyGridItem& item,
                                                    Allocator& allocator) noexcept override;
    // 비율 행의 이름 뒤 배율 잠금 버튼이다(29장 ST6d2c2 — 같은 행의 배율 칸이 만든 버튼, 설정이
    // 없거나 다른 행이면 빈 값).
    Result<SharedPtr<ui::Element>> MakeNameExtension(const ui::PropertyGridItem& item,
                                                     Allocator& allocator) noexcept override;
    // 배열 머리 단추·원소 메뉴다(29장 ST6b3b 세부 3 — EditContainer 뒤 원소 수가 바뀌었으면 바로
    // 다시 짓는다, 격자가 hook 뒤 Refresh한다). 실패는 Warning이다.
    void OnArrayAdd(uint64 key) noexcept override;
    void OnArrayClear(uint64 key) noexcept override;
    void OnArrayInsert(uint64 key) noexcept override;
    void OnArrayDelete(uint64 key) noexcept override;
    void OnArrayDuplicate(uint64 key) noexcept override;
    // 쓸 수 있는 배열 원소 행이고 원소 수가 상한 미만이다(Duplicate는 PathElementDuplicable
    // — ST6b3b4, Set·Map 원소는 거짓 — 격자도 메뉴에 두지 않는다).
    bool CanArrayDuplicate(uint64 key) const noexcept override;
    bool CanArrayInsert(uint64 key) const noexcept override;

    // 인라인 토글 누름이다(29장 ST6c1 세부 5): 식이 enabled가 되는 bool 값을 모든 대상에 쓴다(이미
    // 그 값이면 쓰지 않는다). 토글 행이 아니거나 쓸 수 없으면·명령 결과가 Success가 아니면 Warning.
    void OnEditConditionChanged(uint64 key, bool enabled) noexcept override;
    // 펼침 기억이다(세부 8 — 보기 상태가 없으면 기억하지 않고 기본 펼침).
    void OnExpansionChanged(const ui::PropertyGridItem& item, bool advanced,
                            bool expanded) noexcept override;
    bool InitialExpansion(const ui::PropertyGridItem& item, bool advanced,
                          bool defaultExpanded) const noexcept override;
    // 구획이다(29장 ST6d32 — 구획 표가 있는 등록부와 보기 기억이 있을 때만). 기준 타입, 그 안에
    // 보이는 컴포넌트 타입과 그 조상의 표를 쓴다.
    bool OffersSections() const noexcept override;
    Result<void> ListSections(Array<ui::PropertyGridSection>& out) noexcept override;
    bool IsInSection(uint64 categoryKey, StringView section) const noexcept override;
    Result<void> SelectedSections(Array<String>& out) const noexcept override;
    void OnSectionsSelected(Span<const String> sections) noexcept override;
    // 되돌리기 화살표다(29장 ST6c2 세부 5): 되돌릴 수 있고 쓸 수 있으며 다른 행이면 모든 대상에
    // ResetToDefault다(바뀐 원소 수는 바로 다시 짓는다). 그 밖·명령 결과가 Success가 아니면
    // Warning.
    void OnResetToDefault(uint64 key) noexcept override;
    // 초점이 떠난 행의 칸을 SyncCells가 건너뛰었으면 보기를 깨워 다음 프레임에 다시 읽는다.
    void OnRowFocusLeft(uint64 key) noexcept override;
    // 단일 값 복사·붙여넣기다(세부 7 — ReflectionText 단일 값 표기, 클립보드는 SetPlatform).
    void OnCopy(uint64 key) noexcept override;
    void OnPaste(uint64 key) noexcept override;
    bool CanCopy(uint64 key) const noexcept override;
    bool CanPaste(uint64 key) const noexcept override;
    // 사용자 정의 행의 이름 칸·한 행 전체다(29장 ST6d4 — 배치 공장, 다른 행은 기본).
    Result<SharedPtr<ui::Element>> MakeNameElement(const ui::PropertyGridItem& item,
                                                   Allocator& allocator) noexcept override;
    Result<SharedPtr<ui::Element>> MakeWholeRowElement(const ui::PropertyGridItem& item,
                                                       Allocator& allocator) noexcept override;
    // 배치가 준 범주 머리 내용이다(29장 ST6d6 — SetCategoryHeader, 없으면 빈 값).
    Result<SharedPtr<ui::Element>> MakeCategoryHeader(const ui::PropertyGridItem& item,
                                                      Allocator& allocator) noexcept override;
    // 두 번 누르기를 받는 사용자 정의 행(InspectorCustomRow::onDoubleClicked)이 있는지다.
    bool TakesDoubleClicks() const noexcept;
    // key 행이 두 번 눌렸다: 그 행이나 가장 가까운 조상의 기록이 받으면 부른다(없으면 아무 일도
    // 없다).
    void DoubleClick(uint64 key) noexcept;
    // 사용자 정의 행의 메뉴 항목을 더한다(29장 ST6d6 — 다른 행은 없음).
    void CustomMenuItems(uint64 key, ui::MenuBuilder& menu) noexcept override;

    // 복사·붙여넣기 클립보드다(보기가 준다 — 시험은 가짜 클립보드).
    void SetPlatform(ui::Platform platform) noexcept {
        platform_ = platform;
    }

    // 클래스 배치 등록부다(29장 ST6d 세부 2 — null이면 배치 없음). 다음 SetTargets부터 쓰고,
    // 원본보다 오래 살아야 한다.
    void SetClassLayouts(const InspectorClassLayouts* layouts) noexcept {
        layouts_ = layouts;
    }

    // 이 보기의 인스턴스 배치다(29장 ST6d4 — 빌린다, 보기를 놓을 때까지 살아야 한다). 다음
    // SetTargets부터 쓴다.
    void SetInstanceLayouts(Span<const InspectorInstanceLayout> layouts) noexcept {
        instanceLayouts_ = layouts;
    }

    // 다시 짓기 요청을 받는다(29장 ST6d4 — 보기가 준다, 배치의 RefreshRequest가 이 신호를 약하게
    // 가리킨다). wake는 요청마다 불린다(보기가 다음 프레임 다시 읽기를 건다 — 다시 읽기가 표를 다시
    // 짓는다). 인자 canRunNow가 거짓이면(사용자 정의 delegate 안 — 표를 쓰는 중) 바로 다시 읽지
    // 말고 미루기만 한다. 오류: 할당 실패.
    Result<void> SetRefreshWake(Delegate<void(bool)>&& wake) noexcept;

    // 사용자 설정이다(29장 ST6d2c2·31장 세부 12 — 배율 잠금, null이면 잠금 버튼·비율 맞춤 없음).
    // 원본보다 오래 살아야 한다.
    void SetPreferences(InspectorPreferences* preferences) noexcept {
        preferences_ = preferences;
    }

    // 행 편집 상태 hook이다(31장 세부 14 c1 — null이면 필드 메타·편집 명령만). 원본보다 오래 살아야
    // 한다.
    void SetEditGate(InspectorEditGate* gate) noexcept {
        editGate_ = gate;
    }

    // 버튼과 되돌리기의 실패를 보일 셸 알림이다(Docs/Design/ScriptRuntime/55-EI13.ko.md b3-D7,
    // WholeValueRevert.ko.md 3.9절 — null이면 Warning 로그만). 원본보다 오래 살아야 한다.
    void SetNotifications(EditorNotifications* notifications) noexcept {
        notifications_ = notifications;
    }

    // 버튼 줄의 index번째 버튼을 누른다(버튼 요소가 부른다). 대상은 그 줄의 객체 전부다. 실패와
    // 거부는 알림과 Warning 로그다. 함수가 선택을 바꾸면 돌아올 때 이 원본이 없을 수 있다.
    void PressButton(SharedPtr<InspectorButtonRow> row, usize index) noexcept;

    // 다름·되돌리기 hook이다(31장 STD132 — null이면 기준 객체 비교·ResetToDefault 명령). 원본보다
    // 오래 살아야 한다.
    void SetDefaultsProvider(InspectorDefaultsProvider* defaults) noexcept {
        defaults_ = defaults;
    }

private:
    // 다름·되돌리기를 정하는 hook이다(null이면 기준 객체와 견준다).
    InspectorDefaultsProvider* Defaults() const noexcept {
        return targetDefaults_ != nullptr ? targetDefaults_ : defaults_;
    }

    // 사용자 정의 행 기록을 배치들에서 옮기고 짓는 쪽 뷰를 만든다(29장 ST6d4 — 보임 delegate를
    // 묻는다). layouts의 번호가 뷰의 source다.
    Result<void> TakeCustoms(Span<InspectorLayoutBuilder* const> layouts,
                             Array<InspectorBuildCustom>& out) noexcept;
    // 사용자 정의 행 하나가 보이는지다(visible이 비면 참, 묶음 자식은 묶음도 보여야 한다).
    bool CustomShown(uint32 custom) const noexcept;
    // 다시 읽기의 사용자 정의 몫이다: 보임이 지을 때와 다르거나 다시 짓기 요청이 있으면 구조
    // 바뀜이다.
    void ReadCustoms() noexcept;
    // 사용자 정의 마디의 기록이다(아니면 null).
    const InspectorLayoutBuilder::Custom* CustomOf(uint64 key) const noexcept;
    // key가 사용자 정의 행이면 그 되돌리기를 부르고 참이다(reset이 없거나 숨었거나 꺼졌으면
    // Warning). 다른 행이면 거짓이다(29장 ST6d5).
    bool ResetCustom(uint64 key) noexcept;
    // 사용자 정의 행 key의 메뉴 항목 index다(다시 지어 없어졌으면 null).
    const InspectorRowMenuItem* MenuItemOf(uint64 key, usize index) const noexcept;
    // 그 항목을 지금 실행할 수 있는지다(행 활성과 항목 enabled).
    bool CanRunMenuItem(uint64 key, usize index) const noexcept;
    // 그 항목을 실행한다(실행할 수 없으면 Warning).
    void RunMenuItem(uint64 key, usize index) noexcept;
    // 제 대상을 가진 경로 행마다 대상 묶음을 만들어 customs에 잇는다. 남은 대상이 없는 행은
    // 숨긴다(Warning은 FillGroup이 남긴다). 오류는 할당·타입 조회 오류다.
    Result<void> ResolveRowTargets(Array<InspectorBuildCustom>& customs) noexcept;
    // 사용자 정의 행 항목 서술이다(Describe 뒤 — 이름·검색 글자·활성·값 폭).
    void DescribeCustom(const InspectorNode& node, ui::PropertyGridItem& out) const noexcept;
    // 사용자 정의 행이 켜져 있는지다(editsTargets와 enabled). CustomCall 안에서 부른다.
    bool IsRowOn(const InspectorCustomRow& row) const noexcept;
    // 공장을 불러 요소를 만든다(required면 빈 결과가 InvalidArgument).
    Result<SharedPtr<ui::Element>> MakeCustomElement(const InspectorRowFactory& factory,
                                                     Allocator& allocator,
                                                     bool required) const noexcept;
    // 사용자 정의 delegate 호출 구간이다(기록 묶음의 사본을 쥐고 깊이를 센다 — 그 안에서 다시
    // 지어도 실행 중인 delegate를 옮기거나 지우지 않는다).
    class CustomCall;
    // 기록을 놓는다(호출 구간이 쥔 묶음은 그 구간이 끝날 때 사라진다).
    void ReleaseCustoms() noexcept;

    // 마지막 짓기의 기록이다(없으면 빈 목록).
    Span<const InspectorLayoutBuilder::Custom> Customs() const noexcept {
        if (!customs_) {
            return {};
        }

        return customs_->View();
    }

    // ShowIf 판정 하나의 기억이다(세부 3·4 — 주인 경로는 showSteps_·showKeys_ 안 범위, 키 wire는 표
    // keyWires를 빌린다 — 다음 짓기까지 유효).
    struct ShowCheck {
        const FieldSchema* field = nullptr;
        uint32 stepStart = 0;
        uint32 stepCount = 0;
        uint32 keyStart = 0;
        uint32 keyCount = 0;
        uint32 group = 0;
        bool hidden = false;
    };

    // 대상 묶음 하나다(29장 ST6d 세부 3 — 객체 구획의 거른 객체와 공통 조상 lease, 그 묶음 마디의
    // 스키마를 지킨다).
    struct TargetGroup {
        Array<ObjectHandle> objects;
        TypeLease type;
    };

    // 묶음 group(0은 원본 대상)의 대상·공통 타입이다.
    Span<const ObjectHandle> TargetsOf(uint32 group) const noexcept;
    Span<const ObjectHandle> TargetsOf(const InspectorNode& node) const noexcept {
        return TargetsOf(node.group);
    }

    TypeId GroupType(uint32 group) const noexcept;
    // base를 type과의 가장 깊은 공통 조상으로 올린다(없으면 base를 비우고 거짓). 오류는 조상 조회
    // 오류다.
    Result<bool> WidenBase(TypeLease& base, const TypeLease& type) const noexcept;
    // type의 버튼을 보이는 대상인지다(b3-D8: 편집 명령이 없거나, World 밖의 Actor나 Component면
    // 거짓).
    bool ShowsButtons(const TypeLease& type) const noexcept;
    // type의 버튼 줄을 layout에 범주마다 하나씩 적는다(배치 함수보다 먼저 — 버튼이 범주의 맨 앞이
    // 된다). group은 누를 대상 묶음이다. 오류: 타입 조회, 할당 실패.
    Result<void> AddButtonRows(InspectorLayoutBuilder& layout, const TypeLease& type,
                               uint32 group) noexcept;
    // 객체 필드 묶음 하나의 배치다(47장 CT2 — 짓기 동안만 산다). layout이 type을 가리키므로 옮기지
    // 않는다(UniquePtr로 쥔다).
    struct ObjectLayout {
        ObjectLayout(Allocator& allocator, TypeLease&& groupType, Span<const ObjectHandle> objects,
                     ObjectRegistry& registry, const ObjectAccessContext& access,
                     StringView instance) noexcept
            : type(Move(groupType)), layout(allocator, type, objects, registry, access, instance) {
        }

        ObjectLayout(const ObjectLayout&) = delete;
        ObjectLayout& operator=(const ObjectLayout&) = delete;

        TypeLease type;
        InspectorLayoutBuilder layout;
        uint32 group = 0;
        usize field = 0;
    };

    // 배치가 준 objects를 거르고(중복·문서 밖·타입을 읽지 못함은 뺀다 — what 이름으로 Warning)
    // 공통 타입을 정해 group에 둔다. 남은 객체나 공통 타입이 없으면 Warning 뒤 거짓이다. 오류는
    // 할당·조상 조회 오류다.
    Result<bool> FillGroup(Span<const ObjectHandle> objects, StringView what,
                           TargetGroup& group) const noexcept;
    // 배치에 다시 짓기 신호와 행 공장 재료를 준다.
    void PrepareLayout(InspectorLayoutBuilder& layout) noexcept;
    // layout이 기록한 객체 필드 묶음을 확인해 묶음(groups_)과 그 배치를 만들고, 묶음 타입의 배치
    // 함수를 부른다(맞지 않는 묶음은 Warning 뒤 뺀다). 오류는 할당·타입 조회 오류다.
    Result<void> ResolveObjectFields(const InspectorLayoutBuilder& layout,
                                     const InspectorClassLayouts& registry,
                                     Array<UniquePtr<ObjectLayout>>& objects) noexcept;
    // 배치들(0은 보기 대상, 그다음은 객체 필드 묶음)이 기록한 객체 구획을 확인해 묶음(groups_)과
    // 짓는 쪽 구획으로 바꾼다(맞지 않는 구획·행은 Warning 뒤 뺀다). 오류는 할당 실패다.
    Result<void> ResolveSections(Span<InspectorLayoutBuilder* const> layouts,
                                 Array<InspectorBuildSection>& sections,
                                 Array<InspectorBuildSectionRow>& rows) noexcept;
    // 구획 행(또는 그 자식) node의 행 이름이다(구획 행이 아니면 빈 글자).
    StringView SectionName(const InspectorNode& node) const noexcept;
    // 구획 행이면 "{prefix}{행 이름}"을 out에 두고 참이다(아니면 거짓 — out은 그대로).
    Result<bool> SectionTitle(const InspectorNode& node, StringView prefix,
                              String& out) const noexcept;

    // 보임 질의다(세부 3 — user는 원본, 짓는 동안 ShowIf 판정을 기억한다).
    static bool QueryShown(void* user, uint32 group, const FieldSchema& field,
                           PropertyPath ownerPath) noexcept;
    bool FieldShown(uint32 group, const FieldSchema& field, PropertyPath ownerPath) noexcept;
    // 묶음 대상 가운데 하나라도 그 구체 클래스가 field를 숨기는지다(HideFields — EditorMetadata
    // 2.12절 규칙 8·9). 객체 바로 아래 필드에만 쓴다.
    bool HiddenByTargetClass(uint32 group, const FieldSchema& field) const noexcept;
    // program을 묶음 group 대상마다 ownerPath 주인에서 평가한다(오류는 평가 오류 — 호출자가
    // EnableIf면 켜짐, ShowIf면 보임으로 다룬다). diagnostic은 로그에 적을 필드 경로다.
    Result<EditConditionResult> EvaluateCondition(uint32 group, const FieldSchema& field,
                                                  const EditConditionProgram& program,
                                                  PropertyPath ownerPath,
                                                  StringView diagnostic) const noexcept;
    // ShowIf를 다시 판정하고(바뀌면 구조 바뀜) 마디마다 EnableIf·꺼짐을 고친다(세부 4).
    void ReadConditions() noexcept;
    // ShowIf 판정 check의 주인 경로다.
    PropertyPath ShowOwnerPath(const ShowCheck& check) const noexcept;
    // 필드 마디 경로에서 필드 단계를 뗀 주인 경로다(필드 마디 — 끝 단계가 선택자 없는 필드).
    PropertyPath OwnerPathOf(const InspectorNode& node) const noexcept;
    // 값 행의 검색 글자를 고친다(세부 7 — value는 첫 대상 값).
    void FormatValueText(InspectorNode& node, const FieldValue& value) noexcept;
    // 되돌릴 수 있는 행을 정한다(29장 ST6c2 세부 4 — 짓기 뒤 한 번, 조상 struct의 Atomic을 본다).
    void MarkResettable() noexcept;
    // 배치가 되돌리기와 복사를 뺀 필드 경로 행인지다(InspectorCustomRow::hidesValueActions).
    bool HidesValueActions(const InspectorNode& node) const noexcept;
    // 대상마다 노드 기준과 견줘 되돌릴 수 있는 마디의 differs를 고친다(세부 4 — ReadValues 끝).
    void ReadDefaults() noexcept;
    // 기본값을 문서가 정하는 대상이면(EditDocument::FindDefaultDifferences) group의 행에 다름을
    // 쓰고 참이다.
    Result<bool> ReadDocumentDefaults(ObjectHandle target, uint32 group) noexcept;
    // 행 hook 상태를 읽는다(31장 세부 14 c1 — ReadValues 끝, hook이 없으면 모두 지운다).
    void ReadEditGate() noexcept;
    // 필드 마디마다 대상 타입의 CanEdit에 묻는다(29장 ST6d14 — ReadValues 끝). 빌리지 못한 대상은
    // 건너뛴다(값 읽기가 알린다).
    void ReadTypeLocks() noexcept;
    // 배치의 체크 상자마다 상태를 묻는다(29장 ST6d14 — ReadConditions 앞).
    void ReadLayoutToggles() noexcept;
    // 배치의 체크 상자나 그 되돌리기를 지금 누를 수 있는지다: 편집 명령이 있고 필드 메타가 읽기
    // 전용이 아니며 필드의 EnableIf와 바깥 행이 켜져 있다. 타입의 CanEdit는 보지 않는다.
    bool CanUseLayoutToggle(const InspectorNode& node) const noexcept;
    // 배치의 체크 상자(reset이면 되돌리기)를 부른다. 배치의 것이 아니면 거짓이다.
    bool UseLayoutToggle(const InspectorNode& node, Optional<bool> enabled) noexcept;
    // 복사·붙여넣기를 받는 단일 값 행이다(세부 7 — 아니면 null).
    const InspectorNode* CopyNode(uint64 key) const noexcept;
    // 붙여넣기 범위 이름이다(구획 행 "Paste {이름}", 아니면 "Paste Property").
    Result<void> PasteTitle(const InspectorNode& node, String& out) const noexcept;
    // 읽지 못한 붙여넣기 글자를 알린다(앞부분과 이유).
    void WarnPasteText(const InspectorNode& node, StringView text,
                       StringView reason) const noexcept;
    // 복사·붙여넣기를 받는 struct 행이다(29장 ST6d2c1 — 벡터 모양·quaternion struct, 아니면 null).
    const InspectorNode* StructCopyNode(uint64 key) const noexcept;
    // struct 행의 모든 멤버가 읽혔고 대상마다 같은지다.
    bool StructMembersSettled(const InspectorNode& row) const noexcept;
    // struct 행의 모든 멤버를 쓸 수 있는지다.
    bool StructPastable(const InspectorNode& row) const noexcept;
    // struct 행의 복사 글자("(X=1,Y=2,Z=3)"·"(Pitch=..,Yaw=..,Roll=..)")를 out에 쓴다.
    Result<void> StructCopyText(const InspectorNode& row, String& out) const noexcept;
    // struct 행에 글자를 붙여넣는다(읽지 못하면 Warning — 쓰기는 멤버 Transaction 하나).
    void PasteStruct(const InspectorNode& row, StringView text) noexcept;
    // 단일 값 행 node의 텍스트 형식이다(enum은 lease가 지킨다).
    Result<void> ScalarTypeOf(const InspectorNode& node, TypeLease& lease,
                              reflection_text::TextScalarType& out) const noexcept;
    // 펼침 기억 키(persistId, 고급이면 끝 InspectorAdvancedExpansionSuffix)다.
    Result<void> ExpansionKey(const ui::PropertyGridItem& item, bool advanced,
                              String& out) const noexcept;

    // 컨테이너 path의 대상별 원소 수(keyed면 Set·Map 키 — wire와 첫 대상의 값)를 읽는다(모든
    // 대상의 수·키 byte가 같으면 same, 첫 대상 것은 out). 오류는 첫 실패 대상의 PathCount·
    // PathReadKeys·키 wire 오류다.
    Result<void> ReadElements(uint32 group, PropertyPath path, bool keyed, InspectorElements& out,
                              bool& same) const noexcept;
    // InspectorCounter 질의다(user는 원본 — 같은 수·키만 답한다).
    static bool CountElements(void* user, uint32 group, PropertyPath path, bool keyed,
                              InspectorElements& out) noexcept;
    // 배열 path의 대상별 원소 수를 요약한다(29장 ST6d7 — 필드 경로 행).
    void ReadArrayCounts(uint32 group, PropertyPath path, InspectorArrayCounts& out) const noexcept;
    // InspectorQueries 배열 질의다(user는 원본).
    static void QueryArray(void* user, uint32 group, PropertyPath path,
                           InspectorArrayCounts& out) noexcept;
    // 필드 경로 행의 활성을 묻고 지나는 배열의 원소 수를 다시 읽어 rowOff·pathStale·구조 바뀜을
    // 고친다.
    void ReadPathRows() noexcept;
    // 기록 custom이 필드 경로 행이고 배치의 enabled가 거짓인지다.
    bool PathRowOff(uint32 custom) const noexcept;
    // 머리 마디의 원소 수(Set·Map은 키도)를 다시 읽어 다름·읽기 실패·구조 바뀜을 고친다.
    void ReadContainer(InspectorNode& node) noexcept;
    // path 값의 대상별 모양을 읽는다(29장 ST6b3c 세부 3·4 — kind는 Optional·InstancedStruct).
    // 읽지 못한 대상이 있으면 out.state가 Unreadable이고 error가 첫 오류다.
    void ReadShape(uint32 group, PropertyPath path, ValueKind kind, bool structInner,
                   InspectorShape& out, TypeLease& lease, ErrorCode& error) const noexcept;
    // InspectorQueries 모양 질의다(user는 원본).
    static void QueryShape(void* user, uint32 group, PropertyPath path, ValueKind kind,
                           bool structInner, InspectorShape& out, TypeLease& lease) noexcept;
    // Optional·Instanced 마디의 모양을 다시 읽어 읽기 실패·구조 바뀜을 고친다.
    void ReadShapeNode(InspectorNode& node) noexcept;
    // FlattenStruct InstancedStruct 필드의 모양을 다시 읽어 지을 때와 다르면 구조 바뀜이다(31장
    // ST5g2).
    void ReadFlatShapes() noexcept;
    // 덮어쓰기 Map mapPath의 대상별 이름을 읽는다(29장 ST6d8 — 합집합과 해시). 오류는 첫 실패
    // 대상의 PathReadKeys·키 wire 오류다.
    Result<void> ReadPlatformNames(uint32 group, PropertyPath mapPath,
                                   InspectorPlatformNames& out) const noexcept;
    // InspectorQueries 플랫폼 질의다(user는 원본).
    static bool QueryPlatforms(void* user, uint32 group, PropertyPath mapPath,
                               InspectorPlatformNames& out) noexcept;
    // 머리 행마다 이름 목록을 다시 읽어 구조 바뀜·읽기 실패를 고친다.
    void ReadPlatformHeaders() noexcept;
    // 플랫폼별 값 행의 더하기·지우기를 할 수 있는지다(일부 대상에만 있는 덮어쓰기도 지운다).
    bool CanEditPlatforms(const InspectorNode& node) const noexcept;
    // 더하기·지우기를 받을 마디다(오류: 없는 키 NotFound, header와 다른 행 Unsupported, 쓸 수 없음
    // PermissionDenied, 끌기 중 Busy).
    Result<const InspectorNode*> PlatformCommandNode(uint64 key, bool header) const noexcept;
    // 지은 표에서 플랫폼 이름 목록을 한 번 읽어 둔다(더하기 단추를 켤지 — 메뉴는 늘 새로 읽는다).
    void LoadPlatformList() const noexcept;
    // kind(InstancedStruct·ClassReference) 행의 형 고르기 후보다(29장 ST6b3d 세부 3).
    Result<void> TypeChoices(uint64 key, ValueKind kind,
                             Array<InspectorTypeChoice>& out) const noexcept;
    // 객체 참조나 엔티티 참조 행 마디다(오류: 없는 키 NotFound, 그런 행이 아님 Unsupported).
    Result<const InspectorNode*> ReferenceNode(uint64 key) const noexcept;
    // 참조 행 node의 기대 형식 lease다(0이거나 엔티티 참조면 빈 lease).
    Result<TypeLease> ExpectedReference(const InspectorNode& node) const noexcept;
    // 에셋 참조 행 마디다(AssetId·SoftObjectReference, 에셋 문서의 객체 참조 — 오류: 없는 키
    // NotFound, 다른 행 Unsupported, 에셋 문맥 없음 NotReady).
    Result<const InspectorNode*> AssetNode(uint64 key) const noexcept;
    // 대상 문서가 에셋 문맥 세션의 편집 패키지 집합 기록부를 쓰는지다(에셋 문서 — 세부 6).
    bool InAssetRegistry() const noexcept;
    // 모양 명령(SetOptional·SetInstancedType)을 받을 kind 마디다(오류: 없는 키 NotFound, 다른 종류
    // Unsupported, 읽기 전용·읽지 못함·명령 없음 PermissionDenied, 끌기 중 Busy).
    Result<InspectorNode*> ShapeCommandNode(uint64 key, InspectorNodeKind kind) noexcept;
    // 행의 값 칸이다. MakeValueElement가 뒤에 붙는 요소를 더한다.
    Result<SharedPtr<ui::Element>> MakeValueCell(const ui::PropertyGridItem& item,
                                                 Allocator& allocator) noexcept;
    // 값 칸 value 뒤에 배치가 준 요소를 붙인 줄이다(29장 ST6d27). 공장이 빈 것을 주면 value다.
    Result<SharedPtr<ui::Element>> AddAfterValue(const InspectorRowFactory& factory,
                                                 const SharedPtr<ui::Element>& value,
                                                 Allocator& allocator) const noexcept;
    // 공장이 만든 칸을 다시 보일 칸으로 기억하고 그 Element를 돌려준다.
    Result<SharedPtr<ui::Element>> KeepCell(uint64 key, InspectorValueCell&& cell) noexcept;
    // key 원소 행의 머리 마디다(원소 행이 아니면 null).
    const InspectorNode* ContainerOf(const InspectorNode& node) const noexcept;
    // 원소 행 key에 원소를 하나 더 넣을 수 있는지다(배열 Insert·Duplicate).
    bool CanGrow(uint64 key) const noexcept;
    // 격자 hook 공용 몫이다(EditContainer → 바뀌었으면 Rebuild).
    void ContainerHook(uint64 key, ContainerOp op) noexcept;
    ObjectRegistry& Registry() const noexcept;
    const ObjectAccessContext& Access() const noexcept;
    Result<void> AcceptTargets(const InspectorTargets& targets) noexcept;
    // 마디 하나를 대상마다 읽는다(첫 값은 out). 실패한 대상이 있으면 그 오류다.
    Result<InspectorValueState> ReadNode(const InspectorNode& node, FieldValue& out) const noexcept;
    // PropertyBag 값 행을 대상마다 읽어(배치 TypeId·서술 수) bagCount·검색 글자를 채운다(리플렉션
    // B9n4b — 묶음은 aggregate라 FieldValue로 읽지 않는다). 실패한 대상이 있으면 그 오류다.
    Result<InspectorValueState> ReadBagNode(InspectorNode& node) noexcept;
    void WarnReadFailure(const InspectorNode& node, ErrorCode error, uint32 rows) noexcept;
    // 마디 하나만 다시 읽는다(끌기 중 갱신).
    void ReadOne(InspectorNode& node) noexcept;
    // 쓸 수 있는 값 마디다(오류는 FieldHandle::Set 주석).
    Result<InspectorNode*> WritableNode(uint64 key) noexcept;
    CommandHeader Header(uint64 expectedRevision, uint64 transactionId) noexcept;
    // "Edit {Name}"이다(UE FPropertyValueImpl — 행 표시 이름).
    Result<void> EditTitle(const InspectorNode& node, String& out) const noexcept;
    // 명령 결과를 알리고(Success 말고는 Warning) 값을 다시 읽는다(29.4절 5).
    void AfterCommand(const InspectorNode& node, const CommandResult& result,
                      StringView action) noexcept;
    // 행의 persistId field로 알린다. 명령이 문서 구독자를 부르는 동안 표가 다시 지어질 수
    // 있으면(원소 수를 바꾸는 여러 명령 — 화면에 붙지 않은 보기는 바로 다시 짓는다) 이 꼴을 쓴다.
    void AfterCommand(StringView field, const CommandResult& result, StringView action) noexcept;
    // 쓰기 전에 거부되었거나 기본값 제공자가 실패한 되돌리기를 로그와 셸 알림으로 알린다.
    void WarnResetRefused(const InspectorNode& node, const CommandResult& result) noexcept;
    // 진행 중인 끌기를 취소한다(대상을 바꾸거나 원본이 사라질 때 — Warning).
    void AbandonDrag() noexcept;
    // 확정(Commit·End)이 거부·실패한 끌기를 시작 값으로 되돌리고 지운 뒤 값을 다시 읽는다(끌기에
    // 갇히지 않게 — 29장 ST6 리뷰). 명령 쪽이 이미 끌기를 끝냈으면(TransactionMismatch) 지우기만
    // 한다.
    void DropFailedDrag() noexcept;
    // 멤버 쓰기 Transaction을 취소한다(멤버 쓰기가 Success가 아닐 때 — 실패는 Warning).
    void CancelMembers(const InspectorNode& node, uint64 transactionId) noexcept;
    void CancelMembers(StringView field, uint64 transactionId) noexcept;

    // quaternion 행과 그 멤버 마디(x·y·z·w 순)다(29장 ST6d2b).
    struct RotationRow {
        InspectorNode* row = nullptr;
        InspectorNode* members[InspectorRotationMemberCount] = {};
        ValueKind kind = ValueKind::Opaque;
    };

    // key가 quaternion 행이면 그 행이다(오류는 FieldHandle::SetRotationAxis 주석). writable이면 쓸
    // 수 있는 행만 받는다(읽기는 거짓).
    Result<RotationRow> RotationNode(uint64 key, bool writable = true) noexcept;
    // 행 대상마다 지금 회전의 Euler를 out에 둔다(대상 순서). 오류는 멤버 읽기·변환 오류다.
    Result<void> ReadRotations(const RotationRow& row, Array<Rotator<double>>& out) const noexcept;
    // 열린 Transaction transaction 안에서 대상마다 starts[i]의 axis만 degrees로 바꾼 quaternion을
    // 쓴다(skipSame이면 이미 그 각인 대상은 건너뛴다). 첫 Success가 아닌 결과에서 멈춘다. written은
    // 쓴 대상 수다.
    Result<CommandResult> WriteRotations(const RotationRow& row, uint64 transaction,
                                         Span<const Rotator<double>> starts,
                                         InspectorRotationAxis axis, double degrees,
                                         StringView title, bool skipSame, uint32& written) noexcept;
    // 끌기를 끝낸다(종류·시작 값 상태를 지운다).
    void ClearDrag() noexcept;
    // 행의 멤버까지의 경로다(29장 ST6d23). 키는 표의 것이라 다시 지을 때까지 유효하다.
    struct MemberLocation {
        PropertyPath View() const noexcept {
            return PropertyPath{Span<const PathStep>(steps, count), keys};
        }

        PathStep steps[MaxPropertyPathSteps];
        usize count = 0;
        Span<const PathKey> keys{};
    };

    // key 행(struct)의 멤버까지의 경로를 out에 둔다. 오류: 없는 행이나 멤버 NotFound, 멤버 행이
    // 없는 행 Unsupported, 멤버가 type struct가 아님 TypeMismatch, 경로가 너무 깊음
    // InvalidArgument, 스키마 조회 오류.
    Result<void> MemberPath(uint64 key, StringView member, TypeId type,
                            MemberLocation& out) const noexcept;
    // 대상 하나의 멤버 사본을 editor로 고쳐 넣는다(EditFields 안 — 참이면 바뀌었다).
    Result<bool> EditMemberOf(ObjectHandle target, uint32 index, PropertyPath path,
                              const InspectorMemberEditor& editor) const noexcept;
    // 끌기가 BeginTransaction 범위인지다(회전·비율·멤버 끌기 — 취소는 CancelTransaction).
    bool TransactionDrag() const noexcept;

    // 비율 행과 그 멤버 마디(x·y·z 순), 쓰는 멤버 번호다(29장 ST6d2c2).
    struct RatioRow {
        InspectorNode* row = nullptr;
        InspectorNode* members[InspectorRatioMemberCount] = {};
        uint32 axis = 0;
    };

    // 잠금이 켜져 있고 member가 비율 행의 멤버인지다(비율 쓰기로 간다).
    bool KeepsRatio(const InspectorNode& member) const noexcept;
    // member의 비율 행이다(오류: 멤버가 x·y·z 숫자 값 행이 아니면 Unsupported, 쓰기 오류는
    // WritableNode와 같다).
    Result<RatioRow> RatioNode(const InspectorNode& member) noexcept;
    // 행 대상마다 지금 x·y·z를 out에 이어 둔다(대상 순서 — 대상마다 InspectorRatioMemberCount개).
    // 오류는 멤버 읽기 오류, 숫자가 아니면 TypeMismatch다.
    Result<void> ReadRatios(const RatioRow& row, Array<double>& out) const noexcept;
    // 열린 Transaction transaction 안에서 대상마다 축을 value로, 다른 멤버를 시작 값 × value /
    // 시작 축으로 쓴다(시작 축 절댓값이 TransformScaleRatioEpsilon 이하면 다른 멤버는 시작 값 —
    // skipSame이면 이미 그 축 값인 대상은 건너뛴다). 첫 Success가 아닌 결과에서 멈춘다.
    Result<CommandResult> WriteRatios(const RatioRow& row, uint64 transaction,
                                      Span<const double> starts, double value, StringView title,
                                      bool skipSame) noexcept;
    // 잠금 확정 쓰기다(WriteField — Transaction 하나, 제목은 행 제목 "Set Scale").
    Result<CommandResult> WriteRatio(InspectorNode& member, const FieldValue& value) noexcept;
    // 잠금 끌기 시작·단계다(BeginDrag·StepDrag — 모든 대상이 시작 축 값으로 끝나면 기록 없이
    // 취소).
    Result<CommandResult> BeginRatioDrag(uint64 key, InspectorNode& member) noexcept;
    Result<CommandResult> StepRatioDrag(uint64 key, const FieldValue& value, bool commit) noexcept;

    // 끌기 종류다(값 — 명령 끌기 BeginInteractive, 회전·비율·멤버 — 멤버를 대상마다 쓰는
    // BeginTransaction 범위).
    enum class DragKind : uint8 {
        Value,
        Rotation,
        Ratio,
        Member,
    };

    // 행의 짝 하나다. 다시 지은 표에 키, 값 형식, 배열 안의 자리가 같은 행이 있으면 남는다.
    struct RowCompanion {
        uint64 key = 0;
        ValueType type{};
        uint64 place = 0;
        UniquePtr<InspectorRowCompanion> companion;
    };

    // 짝을 남긴 채 대상과 표를 비운다(ClearTargets의 몫과 다시 짓기).
    void ClearTable() noexcept;
    // targets가 지금 대상과 같은 문서의 같은 객체들인지다.
    bool ShowsSameTargets(const InspectorTargets& targets) const noexcept;
    // row를 담은 배열들의 원소 수와 맵·집합의 키를 섞은 값이다. 행의 키는 번호로 짓는다. 이 값이
    // 다르면 같은 키가 다른 원소일 수 있다.
    uint64 ElementPlace(const InspectorNode& row) const noexcept;
    void DropCompanions() noexcept;
    // 새 표에 자기 행이 없는 짝을 부순다.
    void DropLostCompanions() noexcept;
    void RefreshCompanions() noexcept;

    // 다시 보일 값 칸이다(격자가 쥔다 — 약한 참조).
    struct LiveCell {
        uint64 key = 0;
        WeakPtr<ui::Element> element;
        InspectorValueSync sync;
        bool syncsWhileFocused = false;
        // 마지막 다시 보이기가 초점 때문에 건너뛰었다.
        bool skipped = false;
    };

    // 범주 하나가 든 구획 하나다(ListSections가 채운다 — 이름은 등록부의 것).
    struct SectionLink {
        uint64 category = 0;
        StringView section{};
    };

    // type과 그 조상의 도구 이름을 names에 더한다.
    Result<void> CollectTypeNames(const TypeLease& type, Array<String>& names) const noexcept;

    Allocator& allocator_;
    Array<SectionLink> sectionLinks_;
    EditDocument* document_ = nullptr;
    EditCommands* commands_ = nullptr;
    uint64 readRevision_ = 0;
    uint64 requestId_ = 0;
    // 마지막 ReadValues가 원소 수 바뀜을 보았다(StructureChanged).
    bool structureChanged_ = false;
    // 이 표에서 읽은 플랫폼 이름 목록이다(29장 ST6d8 — 다시 지으면 잊는다): 아직 읽지 않음, 읽음,
    // 등록이 없음, 읽기 실패.
    enum class PlatformList : uint8 {
        Unknown,
        Ready,
        Missing,
        Failed,
    };
    mutable PlatformList platformListState_ = PlatformList::Unknown;
    // 덮어쓰기를 더한 머리 행 키다(다시 지은 뒤 펼친다 — ApplyShowAdvanced, 없으면 0).
    uint64 expandPlatform_ = 0;
    // 진행 중인 끌기의 행 키와 명령 끌기 번호다(없으면 0).
    uint64 dragKey_ = 0;
    uint64 dragTransaction_ = 0;
    // 진행 중인 끌기의 종류다(회전·비율이면 dragTransaction_은 BeginTransaction 번호). 회전 끌기는
    // 대상마다 시작 Euler(29장 ST6d2b), 비율 끌기는 대상마다 시작 x·y·z다(ST6d2c2).
    DragKind dragKind_ = DragKind::Value;
    Array<Rotator<double>> rotationStarts_;
    Array<double> ratioStarts_;
    // 멤버 편집 묶음이 쓴 것이 있는지, 실패한 쓰기가 있는지다(29장 ST6d23 — EndMemberEdit).
    bool memberWritten_ = false;
    bool memberFailed_ = false;
    InspectorPreferences* preferences_ = nullptr;
    // 보기의 기준과 지금 대상이 준 기준이다(대상의 것이 먼저다 — Defaults).
    InspectorDefaultsProvider* defaults_ = nullptr;
    InspectorDefaultsProvider* targetDefaults_ = nullptr;
    InspectorEditGate* editGate_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    const InspectorValueEditors* editors_ = nullptr;
    const InspectorClassLayouts* layouts_ = nullptr;
    Span<const InspectorInstanceLayout> instanceLayouts_{};
    // 다시 짓기 신호·보기 깨우기와 받은 요청이다(29장 ST6d4 — 요청은 실제로 다시 지을 때까지
    // 남는다).
    SharedPtr<InspectorRefreshSignal> refreshSignal_;
    Delegate<void(bool)> refreshWake_;
    bool refreshRequested_ = false;
    // 사용자 정의 delegate 호출 깊이다(그 안의 다시 짓기 요청은 보기가 미룬다).
    mutable uint32 customCallDepth_ = 0;
    bool resetting_ = false;
    // 알린 Warning 기억이다(InspectorBuilder::SetWarned).
    HashSet<uint64> warnedLayout_;
    // 마지막 짓기의 사용자 정의 행 기록과 그때의 보임이다(29장 ST6d4 — 칸 공장이 보기 수명 동안
    // 불린다 — 없으면 null). 표 마디가 번호로 가리킨다. 짓기마다 새 묶음이고, delegate를 부르는
    // 동안 CustomCall이 사본을 쥔다: 그 안에서 다시 지어도 실행 중인 delegate가 그 자리에 남는다.
    SharedPtr<Array<InspectorLayoutBuilder::Custom>> customs_;
    Array<uint8> customShown_;
    // 필드 경로 행마다 마지막으로 읽은 꺼짐이다(기록 번호 순 — 다른 기록은 0).
    Array<uint8> customOff_;
    // 배치가 정한 고급 펼침을 아직 격자에 놓지 않았는지, 놓는 중인지다(ApplyShowAdvanced).
    bool advancedPending_ = false;
    bool applyingAdvanced_ = false;
    // 마지막 짓기의 범주 머리 내용이다(29장 ST6d6 — 없으면 null). 공장이 도는 동안 다시 지어도
    // 살아 있도록 부르는 쪽이 사본을 쥔다.
    SharedPtr<Array<InspectorLayoutBuilder::CategoryHeader>> categoryHeaders_;
    InspectorUiContext ui_{};
    InspectorAssetContext assets_{};
    // 공장이 없다고 알린 값 종류다(종류마다 Warning 한 번).
    HashSet<uint32> warnedKinds_;
    Array<ObjectHandle> targets_;
    TypeLease base_;
    // 객체 구획 묶음이다(묶음 번호 g는 groups_[g - 1] — 표보다 늦게 소멸하도록 표 앞에 둔다).
    Array<TargetGroup> groups_;
    InspectorTable table_;
    // 읽기 실패 Warning을 한 번만 내려고 기억한 (첫 실패 행 키, 오류) 짝의 해시다.
    HashSet<uint64> warnedReads_;
    Array<LiveCell> cells_;
    Array<RowCompanion> companions_;
    // 마지막 짓기의 ShowIf 판정이다(세부 3).
    Array<ShowCheck> showChecks_;
    Array<PathStep> showSteps_;
    Array<PathKey> showKeys_;
    mutable Array<String> platformList_;
    InspectorViewState* state_ = nullptr;
    ui::Platform platform_{};
    // 기준 비교 실패 Warning을 한 번만 내려고 기억한 오류다(대상을 바꾸면 지운다).
    ErrorCode warnedDefaults_ = ErrorCode::None;
};

// 사용자 정의 delegate 호출 구간이다(원본 const 함수에서도 쓴다, 공장·Defaults가 함께 쓴다). 기록을
// 찾기 전에 만든다 — 구간 안에서 찾은 기록 포인터는 delegate가 표를 다시 지어도 구간 끝까지
// 유효하다.
class InspectorSource::CustomCall {
public:
    explicit CustomCall(const InspectorSource& source) noexcept
        : source_(source), customs_(source.customs_) {
        ++source_.customCallDepth_;
    }

    ~CustomCall() noexcept {
        --source_.customCallDepth_;
    }

    CustomCall(const CustomCall&) = delete;
    CustomCall& operator=(const CustomCall&) = delete;

private:
    const InspectorSource& source_;
    const SharedPtr<Array<InspectorLayoutBuilder::Custom>> customs_;
};

} // namespace rocks::editor
