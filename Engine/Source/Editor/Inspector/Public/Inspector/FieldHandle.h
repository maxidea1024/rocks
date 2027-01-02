#pragma once

#include <Inspector/InspectorAssetContext.h>
#include <Inspector/InspectorRowCompanion.h>
#include <Inspector/InspectorSliderRange.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class InspectorSource;
class ShellAssetBrowsing;
struct InspectorValueArgs;
struct InspectorValueCell;

// 여러 대상 값 읽기의 결과다(Docs/Design/RocksStrata 29.4절 3 — UE FPropertyAccess). Single이면
// 모든 대상의 값이 같고, Multiple이면 대상마다 값이 다르다(값 칸은 "Multiple Values" 모양).
enum class InspectorValueState : uint8 {
    Single,
    Multiple
};

// Optional·InstancedStruct 행의 모양 상태다(Docs/Design/RocksStrata 29장 ST6b3c 세부 3·4 — UE
// Optional 다중 선택 상태). Same은 모든 대상의 모양이 같음, Different는 대상마다 다름, Unreadable은
// 읽지 못한 대상이 있음이다.
enum class InspectorShapeState : uint8 {
    Same,
    Different,
    Unreadable
};

// 행 모양이다(FieldHandle::Shape — 원본이 표를 지을 때 읽은 것). state가 Same일 때 Optional은
// set(모든 대상이 set인지), InstancedStruct는 type(담긴 struct — 0이면 비어 있음)이 뜻이 있다.
struct InspectorShape {
    InspectorShapeState state = InspectorShapeState::Unreadable;
    bool set = false;
    TypeId type{};
};

// 형 고르기 후보 하나다(FieldHandle::StructChoices — InstancedStruct에 담을 struct, ClassChoices —
// ClassRef 클래스, 29장 ST6b3c 세부 4·ST6b3d 세부 3). displayName은 타입 표시 이름 Text다
// (TypeDisplayName — 보일 때 창 언어로 풀린다, Docs/Design/Localization 6.2절 LZ5a3b2). 후보 순서는
// 보이는 글자의 화면 언어 순이다(Localization 5.11절). 이동만 된다.
struct InspectorTypeChoice {
    TypeId type{};
    Text displayName{};
};

// 객체를 가리키는 행의 지금 값이다(FieldHandle::ReadReference). state가 Multiple이면 대상마다
// 가리키는 것이 다르고 나머지는 첫 대상의 값이다. object는 가리키는 객체(비었거나 풀리지 않으면
// null), isMissing은 값은 있지만 지금 풀리지 않는지다(엔티티 참조만 — 로드되지 않은 레벨의 객체나
// 지운 객체).
struct InspectorReferenceValue {
    InspectorValueState state = InspectorValueState::Single;
    ObjectHandle object{};
    bool isMissing = false;
};

// 객체 참조 후보 상한이다(FieldHandle::ObjectChoices — 넘으면 앞 이만큼만 두고 Warning 한 번,
// 29장 ST6b3d 세부 4. 가상 목록은 후속).
inline constexpr usize InspectorMaxObjectChoices = 4096;

// 객체 참조 후보 하나다(FieldHandle::ObjectChoices — 29장 ST6b3d 세부 4). displayName은 Actor면
// label(비면 타입 표시 이름), Component면 "{Actor 표시 이름}.{Component 타입 표시 이름}"이다.
struct InspectorObjectChoice {
    explicit InspectorObjectChoice(Allocator& allocator) noexcept : displayName(allocator) {
    }

    ObjectHandle object{};
    String displayName;
};

// 에셋 참조 후보 상한이다(FieldHandle::AssetChoices — 넘으면 앞 이만큼만 두고 Warning 한 번,
// 29장 ST6b3d 세부 5. 가상 목록은 후속).
inline constexpr usize InspectorMaxAssetChoices = 4096;

// 에셋 참조 후보 하나다(FieldHandle::AssetChoices — 29장 ST6b3d 세부 5). displayName은 논리 경로의
// 마지막 구성 요소(UE 에셋 고르기 목록의 에셋 이름), path는 논리 경로("/Game/Dir/Name")다.
struct InspectorAssetChoice {
    explicit InspectorAssetChoice(Allocator& allocator) noexcept
        : displayName(allocator), path(allocator) {
    }

    AssetId asset{};
    String displayName;
    String path;
};

// struct 멤버 하나의 새 값이다(FieldHandle::SetMembers — member는 멤버 필드 도구 이름, value는
// 호출 동안 산다).
struct InspectorMemberValue {
    StringView member{};
    const FieldValue* value = nullptr;
};

// quaternion 행 회전 편집의 축이다(Docs/Design/RocksStrata 29장 ST6d2b — UE 회전 행 칸 순서 X
// Roll·Y Pitch·Z Yaw, 값은 도).
enum class InspectorRotationAxis : uint8 {
    Roll,
    Pitch,
    Yaw,
};

// 회전 축 수다(InspectorRotationAxis 값이 0부터 이 수 앞까지의 번호다).
inline constexpr uint32 InspectorRotationAxisCount = 3;

// struct 멤버를 C++ 값으로 보는 함수다(FieldHandle::VisitMember). value는 멤버 값의 사본이고 부르는
// 동안만 유효하다. target은 대상 번호다.
using InspectorMemberVisitor = Delegate<void(const void* value, uint32 target)>;

// struct 멤버를 C++ 값으로 고치는 함수다(FieldHandle::EditMember). value는 대상 값의 사본이고, 참을
// 돌려주면 그 사본이 대상에 들어간다. 거짓이면 그 대상은 그대로다. 실패하면 그 대상은 쓰지 않는다.
using InspectorMemberEditor = Delegate<Result<bool>(void* value, uint32 target)>;

// Inspector 행 하나의 값 연결이다(Docs/Design/RocksStrata 29장 STD109 — UE IPropertyHandle). 원본과
// 행 키만 쥐고, 부를 때마다 원본이 지금 마디를 다시 찾는다(원본이 다시 지어 행이 없어졌으면
// NotFound). 값 칸 공장·사용자 정의는 이것만으로 값을 읽고 쓴다. 원본보다 오래 쓰지 않는다(값
// 칸은 원본이 만든 격자 행 안에 산다). 컨테이너·되돌리기는 ST6b3·ST6c2가 더한다.
//
// 쓰기는 편집 명령으로만 간다(STD110): Set은 SetProperty 하나(Transaction 제목 "Edit {Name}" — UE와
// 같다), 끌기는 BeginDrag → UpdateDrag… → CommitDrag(undo 하나) 또는 CancelDrag(시작 값으로
// 되돌림). 결과가 Success가 아니면 원본이 Warning을 내고(Conflict면 다시 읽는다) 명령 결과를
// 그대로 돌려준다. 성공한 쓰기 뒤 원본은 값을 다시 읽는다.
//
// 사용 예:
//   FieldValue value(allocator);
//   auto read = handle.Read(value);
//   if (read && read.Value() == InspectorValueState::Multiple) { /* "Multiple Values" */ }
//   value.float32 = 3.0f;
//   auto set = handle.Set(value);                                   // 확정
//   if (set && !set.Value().IsSuccess()) { /* 원본이 이미 Warning을 냈다 */ }
//   if (handle.BeginDrag()) { (void)handle.UpdateDrag(v1); (void)handle.CommitDrag(v2); }
class ROCKS_INSPECTOR_API FieldHandle {
public:
    FieldHandle() noexcept = default;
    FieldHandle(InspectorSource& source, uint64 key) noexcept : source_(&source), key_(key) {
    }

    // 원본에 이 키의 필드 행(단일 값·struct)이 있는지다.
    bool IsValid() const noexcept;

    uint64 Key() const noexcept {
        return key_;
    }

    // 잎 필드 스키마다(없는 행·범주 행은 null). 원본이 다시 지을 때까지 유효하다.
    const FieldSchema* Field() const noexcept;

    // 행 값의 경로에 있는 필드들의 편집 메타다(바깥부터 — struct 행 안의 멤버면 바깥 struct 필드의
    // 메타가 먼저). struct 필드의 범위는 안의 모든 숫자에 적용되므로(EditorMetadata 2.3절 5) 숫자
    // 칸은 Field()의 메타만이 아니라 이것을 모두 본다. out을 비우고 채운다. 포인터는 원본이 다시
    // 지을 때까지 유효하다. 오류: 없는 행·대상 없음 NotFound, 경로를 풀 수 없음(그 오류), 할당
    // 실패.
    Result<void> PathMetas(Array<const FieldEditorMeta*>& out) const noexcept;

    // 배치가 이 행에 준 끌기 범위다(InspectorCustomRow::slider — 없으면 빈 값, 필드 메타의 것은
    // PathMetas로 본다).
    Optional<InspectorSliderRange> RowSliderRange() const noexcept;
    // 배치가 이 행에 준 조건이 asset을 받는지다(InspectorCustomRow::acceptsAsset과
    // RestrictFieldAsset — 없으면 참).
    // 형식은 보지 않는다.
    bool RowAcceptsAsset(AssetId asset) const noexcept;
    // 행 값 형식이다(필드 행은 필드 값 형식, 배열 원소 행은 원소 형식 — 29장 ST6b3b 세부 3. 값 칸
    // 공장은 이것으로 고르고 읽는다). 없는 행·범주 행은 Opaque다. Field()는 원소 행에서도 컨테이너
    // 필드다(메타 — 범위·단위·노출).
    ValueType Type() const noexcept;

    // 컨테이너 구조를 바꾼다(18장 EditContainer — 29장 ST6b3b 세부 3). 컨테이너 머리 행 handle은
    // Add·Clear, 원소 행 handle은 Insert·Delete·Duplicate다(제목은 명령 기본 — "Add Element" 등).
    // 원소 수가 바뀌면 원본 StructureChanged가 켜진다(격자 hook이면 원본이 바로 다시 짓는다).
    // 오류: 없는 행 NotFound, 컨테이너·원소 행이 아니거나 op가 그 행에 맞지 않음 Unsupported,
    // 읽기 전용·명령 없음·정적 배열 PermissionDenied, 끌기 중 Busy. 명령 거부·실패는 결과로
    // 돌려준다(Warning은 Set과 같다).
    //
    // 사용 예(배열 머리에 원소 하나 더하기):
    //   auto added = source.Handle(numbersKey).EditContainer(ContainerOp::Add);
    Result<CommandResult> EditContainer(ContainerOp op) const noexcept;

    // Optional·InstancedStruct 행의 모양이다(29장 ST6b3c 세부 3·4 — 지을 때 읽은 것이고, 바뀌면
    // 원본 StructureChanged가 켜져 다시 짓는다). 오류: 없는 행 NotFound, Optional·InstancedStruct
    // 행이 아님 Unsupported.
    Result<InspectorShape> Shape() const noexcept;

    // PropertyBag 값 행의 서술 수다(Docs/Design/ReflectionExtensions.ko.md 28.6절 B9n4b — 마지막
    // 다시 읽기의 값, 대상마다 배치가 다르면 행이 미정이고 이 값은 첫 대상 것이다). 묶음 행은 읽기
    // 전용 요약만 보인다. 오류: 없는 행 NotFound, PropertyBag 값 행이 아님 Unsupported.
    Result<uint32> PropertyBagCount() const noexcept;

    // Optional 행을 켜거나 끈다(18장 SetOptional — 제목 "Set Optional"·"Clear Optional"). 켜기는
    // 모든 대상을 기본 값으로 set하고(UE "Set all to Value"), 끄기는 set인 대상만 unset으로 만든다.
    // 모든 대상이 이미 unset인데 끄기면 명령 없이 성공이다. 모양이 바뀌면 원본 StructureChanged가
    // 켜진다. 오류: 없는 행 NotFound, Optional 행이 아님 Unsupported, 읽기 전용·읽지 못함·명령 없음
    // PermissionDenied, 끌기 중 Busy. 명령 거부·실패는 결과로 돌려준다(Warning은 Set과 같다).
    //
    // 사용 예("Set to Value" 단추):
    //   auto set = handle.SetOptional(true);
    Result<CommandResult> SetOptional(bool set) const noexcept;

    // InstancedStruct 행의 형을 바꾼다(18장 SetInstancedType — 제목 "Set Struct"). type이 0이면
    // 비우고, 아니면 모든 대상을 그 struct 기본 값으로 만든다(같은 형이어도 — UE InitializeAs와
    // 같다). 모든 대상이 이미 비어 있는데 비우기면 명령 없이 성공이다. 모양이 바뀌면 원본
    // StructureChanged가 켜진다. 오류: InstancedStruct 행이 아님 Unsupported, 나머지는
    // SetOptional과 같다. 형 거부(미등록·담을 수 없음·Base 파생 아님)는 명령 결과다.
    //
    // 사용 예(형 콤보에서 고름):
    //   auto set = handle.SetInstancedType(choices[index].type);
    Result<CommandResult> SetInstancedType(TypeId type) const noexcept;

    // 플랫폼별 값(PerPlatformFloat·PerPlatformInt32·PerPlatformBool) 머리 행에 더할 수 있는 플랫폼
    // 이름이다(29장 ST6d8 — 등록부 SetPlatformNames 목록에서 이미 덮어쓴 이름을 뺀 것, byte 순서).
    // 부를 때마다 목록을 새로 읽는다. out은 먼저 비운다. 오류: 없는 행 NotFound, 머리 행이 아님
    // Unsupported, 목록 등록이 없음 NotReady, 목록 함수의 오류, 할당 실패.
    //
    // 사용 예(더하기 메뉴):
    //   Array<String> platforms(allocator);
    //   if (auto listed = handle.PlatformChoices(platforms); !listed) { ... }
    Result<void> PlatformChoices(Array<String>& out) const noexcept;

    // 머리 행에 덮어쓰기를 더할 수 있는지다: 쓸 수 있는 행이고 더할 이름이 남았다(목록은 행을 지은
    // 뒤 한 번 읽는다). 목록을 읽지 못했으면 참이다(PlatformChoices가 까닭을 준다).
    bool CanAddPlatform() const noexcept;
    // 덮어쓰기 행을 지울 수 있는지다(일부 대상에만 있는 이름도 지운다).
    bool CanRemovePlatform() const noexcept;

    // 머리 행에 플랫폼 platform의 덮어쓰기를 더한다(제목 "Add Platform Override"). 이름이 없는
    // 대상마다 그 대상의 기본값을 복사하고, 이미 있는 대상은 그대로 둔다. 모든 대상에 있으면 명령
    // 없이 성공이다. 성공하면 원본 StructureChanged가 켜지고 다시 지은 뒤 머리 행이 펼쳐진다. 오류:
    // 빈 이름 InvalidArgument, 없는 행 NotFound, 머리 행이 아님 Unsupported, 읽기 전용·꺼짐·읽지
    // 못함·명령 없음 PermissionDenied, 끌기 중 Busy, 대상 읽기 오류. 명령 거부·실패는 결과로
    // 돌려준다 (Warning은 Set과 같다).
    //
    // 사용 예:
    //   auto added = handle.AddPlatform("Android");
    Result<CommandResult> AddPlatform(StringView platform) const noexcept;

    // 덮어쓰기 행을 이름이 있는 모든 대상에서 지운다(제목 "Remove Platform Override"). 성공하면
    // 원본 StructureChanged가 켜진다. 오류: 덮어쓰기 행이 아님 Unsupported, 나머지는 AddPlatform과
    // 같다.
    Result<CommandResult> RemovePlatform() const noexcept;

    // InstancedStruct 행에 담을 수 있는 struct 후보를 보이는 이름 순(기본 문맥의 화면 언어 —
    // Localization 5.11절, 같으면 TypeId 순)으로 out에
    // 둔다(29장 ST6b3c 세부 4 — 등록된 struct 가운데 담을 수 있고 행 Base 자신이나 파생이고 필드
    // 메타 AllowedTypes·ExcludedTypes를 지키는 것, EditorMetadata 2.6절). out은 먼저 비운다. 오류:
    // 없는 행 NotFound, InstancedStruct 행이 아님 Unsupported, 형 목록·조회 오류, 타입 표시 이름
    // Text 오류(TypeDisplayName), 할당 실패.
    Result<void> StructChoices(Array<InspectorTypeChoice>& out) const noexcept;

    // ClassRef 행(필드·원소·Map 값)에 고를 수 있는 클래스 후보를 StructChoices와 같은 순서로 out에
    // 둔다(29장 ST6b3d 세부 3 — Base 파생, Abstract는 AllowAbstract일 때만, Deprecated·
    // HiddenInPicker 아님, AllowedTypes·ExcludedTypes·MustImplement). 오류: ClassReference 행이
    // 아님 Unsupported, 나머지는 StructChoices와 같다.
    //
    // 사용 예(클래스 콤보 후보):
    //   Array<InspectorTypeChoice> choices(allocator);
    //   if (auto listed = handle.ClassChoices(choices); !listed) { return listed; }
    Result<void> ClassChoices(Array<InspectorTypeChoice>& out) const noexcept;

    // 클래스 type의 표시 이름이다(TypeDisplayName). ClassRef 행의 지금 값이 후보 밖일 때(고르기
    // 조건이 나중에 좁아졌거나 코드가 쓴 값) 콤보가 그 이름을 보이는 데 쓴다. 오류: 없는 행
    // NotFound, 형 조회·Text 오류.
    //
    // 사용 예:
    //   auto name = handle.ClassName(value.guid);
    Result<Text> ClassName(TypeId type) const noexcept;

    // 후보가 있는 값 행의 후보 목록이다(String·Name 행 — 필드·배열 원소. 배치가 주는 후보
    // SetFieldOptions는 Guid 행도 — Docs/Design/EditorMetadata 2.5절 Options,
    // UE GetOptions, Localization 8.4절 LZ5e3, RocksStrata 29장 ST6d16). 필드의 후보 함수를
    // 대상마다 불러 첫 대상 순서의 교집합을 out에 둔다(CallEditOptions — 같은 후보는 한 번). 부를
    // 때마다 함수를 다시 부른다(값 칸이 펼칠 때마다 부른다). out은 먼저 비운다.
    //
    // 사용 예(후보 콤보를 펼칠 때):
    //   Array<String> options(allocator);
    //   if (auto listed = handle.ValueOptions(options); !listed) { ... }
    //
    // 오류(실패하면 out은 비어 있다): 없는 행 NotFound, 후보가 없는 행 Unsupported, 그 밖은
    // CallEditOptions의 오류(함수 조회·호출·반환 형식·함수 자신의 실패), 할당 실패.
    Result<void> ValueOptions(Array<String>& out) const noexcept;

    // 이 String·Name 값 행에 문서가 제안할 값이 있을 수 있는지다(EditDocument::Suggestions). 참이면
    // 기본 글 칸이 목록 단추를 붙인다. 적는 값은 제한하지 않는다.
    bool OffersSuggestions() const noexcept;
    // 제안할 값을 out에 담는다(먼저 비운다). 오류: 없는 행 NotFound, OffersSuggestions가 거짓
    // Unsupported, 목록의 오류.
    Result<void> Suggestions(Array<String>& out) const noexcept;

    // 객체를 가리키는 행의 지금 값이다. 객체 참조 행(ObjectReference·WeakObjectReference)과 엔티티
    // 참조 행(SoftEntityId — 29장 ST6d16)을 같은 모양으로 읽는다. 엔티티 참조는 대상마다 자기
    // Level 기준으로 푼다. 객체 참조가 가리키던 객체를 지웠으면 빈 값이다. 오류: 없는 행 NotFound,
    // 객체를 가리키는 행이 아니거나 World 문서가 아닌 곳의 엔티티 참조 Unsupported, 읽기 실패는 그
    // 오류다.
    //
    // 사용 예:
    //   auto value = handle.ReadReference();
    //   if (value && value.Value().isMissing) { /* 로드되지 않은 레벨의 객체 */ }
    Result<InspectorReferenceValue> ReadReference() const noexcept;

    // 그 행이 object를 가리키게 한다(null이면 비운다). 객체 참조 행은 Set, 엔티티 참조 행은
    // SetEntityReference 명령 하나다. 모든 대상이 이미 그 객체를 가리키면 명령을 부르지 않는다.
    // 오류는 Set과 같다.
    Result<CommandResult> SetReference(ObjectHandle object) const noexcept;

    // 객체 참조 행(ObjectReference·WeakObjectReference·SoftEntityId — 필드·원소·Map 값)에 고를 수
    // 있는 객체를 표시 이름 순(화면 언어의 순서, 같으면 handle 순)으로 out에 둔다(29장 ST6b3d
    // 세부 4 — World 문서의 파괴 대기 아닌 Actor·Component 가운데 행 기대 형식을 만족하고
    // AllowedTypes·ExcludedTypes·MustImplement를 지키는 것). World 문서가 아니면 빈 목록이다.
    // InspectorMaxObjectChoices를 넘으면 앞 이만큼만 두고 Warning이다. out은 먼저 비운다. 오류:
    // 없는 행 NotFound, 객체 참조 행이 아님 Unsupported, 형 조회 오류, 할당 실패.
    //
    // 사용 예(참조 콤보 후보):
    //   Array<InspectorObjectChoice> choices(allocator);
    //   if (auto listed = handle.ObjectChoices(choices); !listed) { return listed; }
    Result<void> ObjectChoices(Array<InspectorObjectChoice>& out) const noexcept;

    // 문서 선택(선택 순서)에서 처음 ObjectChoices 조건을 만족하는 객체다(UE "Use Selected").
    // 오류: 맞는 선택이 없으면 NotFound, 나머지는 ObjectChoices와 같다.
    //
    // 사용 예(Use Selected 단추):
    //   if (auto picked = handle.SelectedObject()) { (void)handle.SetReference(picked.Value()); }
    Result<ObjectHandle> SelectedObject() const noexcept;

    // 행이 가리키는 객체 하나로 문서 선택을 바꾼다(18장 Select Replace — UE "Select Actor in the
    // viewport", 카메라는 옮기지 않는다). Inspector가 선택을 따르면 원본이 다시 지어질 수 있으므로
    // 부른 뒤 이 행의 다른 상태를 믿지 않는다. 오류: 없는 행 NotFound, 객체 참조 행이 아님
    // Unsupported, 대상마다 값이 다르거나 null·읽기 실패 NotFound, 편집 명령 없음 NotReady. 명령
    // 거부는 결과로 돌려준다(Warning).
    Result<CommandResult> SelectReferenced() const noexcept;

    // 에셋 참조 행(AssetId·SoftObjectReference — 필드·원소·Map 값)에 고를 수 있는 에셋을 표시 이름
    // 순(화면 언어의 순서, 같으면 경로 순)으로 out에 둔다(29장 ST6b3d 세부 5 — 에셋 색인 항목
    // 가운데 대표 타입이 원본 형 등록부에 있고 Soft 기대 형식(그 형·파생, interface면 구현)과
    // AllowedTypes·ExcludedTypes·MustImplement를 지키는 것, AssetId는 필터만).
    // InspectorMaxAssetChoices를 넘으면 앞 이만큼만 두고 Warning이다. out은 먼저 비운다. 오류: 없는
    // 행 NotFound, 에셋 참조 행이 아님 Unsupported, 에셋 문맥 없음 NotReady, 형 조회 오류, 할당
    // 실패.
    //
    // 사용 예(에셋 콤보 후보):
    //   Array<InspectorAssetChoice> choices(allocator);
    //   if (auto listed = handle.AssetChoices(choices); !listed) { return listed; }
    Result<void> AssetChoices(Array<InspectorAssetChoice>& out) const noexcept;

    // 에셋 브라우저 선택(보기 순서)에서 처음 AssetChoices 조건을 만족하는 에셋이다(UE "Use
    // Selected"). 오류: 맞는 것이 없으면 NotFound, 나머지는 AssetChoices와 같다.
    //
    // 사용 예(Use Selected 단추):
    //   if (auto picked = handle.SelectedAsset()) { value.guid = picked.Value().value; }
    Result<AssetId> SelectedAsset() const noexcept;

    // 행 값 에셋을 에셋 브라우저에서 보이게 한다(UE OnBrowse — SyncBrowserToObjects, 브라우저
    // 패널을 연다). 오류: 대상마다 값이 다르거나 비었거나 읽기 실패 NotFound, 에셋 참조 행이 아님
    // Unsupported, 에셋 문맥 없음 NotReady, 보이기 오류(색인에 없음 NotFound 등).
    Result<void> BrowseToAsset() const noexcept;

    // 객체 참조 행이 에셋을 고르는지다(29장 ST6b3d 세부 6 — 대상 문서가 에셋 문맥 세션의 편집
    // 패키지 집합 기록부를 쓰는 에셋 문서). 참이면 AssetChoices·SelectedAsset·BrowseToAsset이 이
    // 행을 받고 값 칸은 에셋 모양이다. 거짓이면 ObjectChoices(World 객체)다.
    bool PicksAssets() const noexcept;

    // PicksAssets 행에서 object가 든 열린 패키지의 에셋 id다(null object는 null id).
    // representative는 object가 그 패키지의 대표 에셋인지다(하위 객체면 거짓). 오류: 행 조건 아님
    // Unsupported, 문맥 없음 NotReady, 죽은 handle은 기록부 오류, 집합이 모르는 패키지 NotFound.
    //
    // 사용 예(값 칸 고름):
    //   bool representative = false;
    //   auto asset = handle.AssetOfObject(value.reference, representative);
    Result<AssetId> AssetOfObject(ObjectHandle object, bool& representative) const noexcept;

    // PicksAssets 행에 asset을 쓸 수 있게 그 패키지를 편집 패키지 집합으로 열고(이미 열렸으면
    // 그대로, 열기 경고는 Warning) 대표 에셋 handle을 돌려준다(UE 에셋 고르기의 로드). 연 패키지는
    // 열린 채 둔다. 오류: 대표 형이 행 조건(AssetChoices와 같다)을 지키지 않음 TypeMismatch(형을
    // 모르면 NotFound), 행 조건 아님 Unsupported, 문맥 없음 NotReady, 열기 오류.
    //
    // 사용 예(콤보에서 에셋을 고름):
    //   if (auto object = handle.OpenAssetObject(choice.asset)) { value.reference = object.Value();
    //   }
    Result<ObjectHandle> OpenAssetObject(AssetId asset) const noexcept;

    // asset이 이 에셋 참조 행에 맞는지다(Docs/Design/RocksStrata 33.13절 5 — AssetChoices와 같은
    // 조건을 에셋 하나에, 상한 없음). 색인에 없거나 id가 겹친 에셋은 거짓이다. 오류: AssetChoices와
    // 같다.
    //
    // 사용 예(선택기 더 거르기):
    //   config.filter = AssetPickerFilter::CreateLambda([handle](AssetId id) noexcept {
    //       auto accepted = handle.AcceptsAsset(id);
    //       return accepted && accepted.Value();
    //   });
    Result<bool> AcceptsAsset(AssetId asset) const noexcept;

    // 이 행의 값으로 새 에셋을 만들 때 경로 대화상자의 처음 값이다. folder는 첫 대상을 담은 에셋의
    // 폴더(쓸 수 없는 콘텐츠면 `/Game`)이고, name은 "{이름}{suffix}"에서 시작하는 빈 이름이다.
    // {이름}은 대상이 그 에셋 자신이면 에셋 이름, 그 안의 객체면 형식 이름이다. 오류: 없는 행이나
    // 에셋이 아닌 대상 NotFound, 프로젝트가 열리지 않음 NotReady, 경로 찾기의 오류, 할당 실패.
    //
    // 사용 예:
    //   (void)handle.SuggestAssetPath("_ExternalCurve", folder, name);
    Result<void> SuggestAssetPath(StringView suffix, String& folder, String& name) const noexcept;

    // asset의 표시 이름(논리 경로의 마지막 구성 요소 — AssetChoices의 displayName)을 out 끝에
    // 붙인다(에셋 칸 메뉴 콤보 글). 오류: 색인에 없음 NotFound, 행 조건은 AssetChoices와 같다, 할당
    // 실패.
    Result<void> AssetDisplayName(AssetId asset, String& out) const noexcept;

    // 지금 값 에셋의 참조 글(`<도구 이름>'<논리 경로>'` — UE GetExportTextName)을 out 끝에 붙인다
    // (에셋 칸 메뉴 Copy). 객체 참조는 값 객체가 든 패키지 에셋이다. 오류: 대상마다 다르거나
    // 비었거나 색인에 없음 NotFound, 행 조건은 AssetChoices와 같다, 형 조회 오류, 할당 실패.
    Result<void> AssetReference(String& out) const noexcept;

    // 참조 글(`<도구 이름>'<경로>'` 또는 경로만 — 앞뒤 공백 무시)을 이 행에 쓸 에셋 id로 푼다(에셋
    // 칸 메뉴 Paste). 오류: 글·경로 형식 InvalidArgument, 색인에 없음 NotFound, 행에 맞지 않음
    // TypeMismatch, 행 조건은 AssetChoices와 같다.
    //
    // 사용 예:
    //   auto asset = handle.ParseAsset("Material'/Game/Materials/M_Rock'");
    Result<AssetId> ParseAsset(StringView text) const noexcept;

    // 지금 값 에셋을 종류 등록부로 열 수 있는지다(에셋 칸 메뉴 Edit 켜짐 — 값이 같고 비지 않았고
    // 색인에 있으며 그 종류를 열 수 있음).
    bool CanEditAsset() const noexcept;
    // 지금 값 에셋을 연다(UE "Edit" — 종류 여는 쪽, 없으면 일반 에셋 창). 오류: 종류 등록부 없음
    // NotReady, 값 다름·빈 값·색인에 없음 NotFound, 행 조건은 AssetChoices와 같다, 여는 쪽 오류.
    Result<void> EditAsset() const noexcept;

    // 에셋 문맥이다(에셋 칸의 Browse 선택기·썸네일 — handle이 비면 빈 문맥).
    InspectorAssetContext AssetContext() const noexcept;

    // 쓸 수 있는 값 행인지다(아래 쓰기 오류가 없을 때 참 — 명령 검증은 따로다).
    bool IsEditable() const noexcept;

    // 모든 대상의 값을 읽는다. 성공하면 out은 첫 대상의 값이고(out의 allocator로 복사) 결과는 같음
    // 여부다. 오류: 없는 행 NotFound, 값이 아닌 행(범주·struct) Unsupported, 대상 하나라도 읽지
    // 못하면 그 경로 읽기 오류(PathRead — out은 그대로).
    Result<InspectorValueState> Read(FieldValue& out) const noexcept;

    // 모든 대상의 값을 대상 순서로 out에 둔다(값마다 out의 allocator — Text 값 칸이 대상마다 형태를
    // 보고 대상별 요청을 만든다, Docs/Design/Localization 6.4절 LZ5c1). out은 먼저 비운다. 오류는
    // Read와 같다(읽기 실패면 out은 빈다).
    //
    // 사용 예:
    //   Array<FieldValue> values(allocator);
    //   if (auto read = handle.ReadEach(values); !read) { return read; }
    Result<void> ReadEach(Array<FieldValue>& out) const noexcept;

    // 이 행의 대상 객체에서 path(도구 이름 경로) 값을 읽는다. 행으로 보이지 않는 필드도 된다. 값
    // 칸의 모양이 객체의 다른 필드에 달렸을 때 쓴다. out과 결과는 Read와 같다. 오류: 없는 행이나
    // 대상 가운데 하나라도 그 경로가 없음 NotFound, 그 밖은 경로 풀기와 읽기의 오류(실패하면 out은
    // 그대로다).
    //
    // 사용 예(노드 종류가 쓰는 멤버의 칸을 고르기):
    //   FieldValue type(args.allocator);
    //   auto read = args.handle.ReadTarget("nodeType", type);
    //   if (read && read.Value() == InspectorValueState::Single) { ... type.name ... }
    Result<InspectorValueState> ReadTarget(StringView path, FieldValue& out) const noexcept;
    // 이 행 값의 경로다(대상 기준, 첫 단계가 맨 위 필드). 값 칸이 이웃 필드를 찾을 때 쓴다. 원본이
    // 다시 지을 때까지 유효하므로 명령을 부르기 전에 복사한다. 없는 행과 필드가 아닌 행은 빈
    // 경로다.
    PropertyPath Path() const noexcept;
    // 이 행의 대상이다. 원본이 다시 지을 때까지 유효하다. 없는 행이면 비어 있다.
    Span<const ObjectHandle> Targets() const noexcept;
    // 이 행의 대상 가운데 하나라도 type이나 그 파생인지다. 값 칸이 대상의 종류에 따라 글을 고를 때
    // 쓴다.
    //
    // 사용 예:
    //   const bool light = args.handle.HasTargetOfType(GeneratedType<LightComponentBase>::Id());
    bool HasTargetOfType(TypeId type) const noexcept;
    // EditTargets를 부를 수 있는지다(문서를 고칠 수 있는 행).
    bool CanEditTargets() const noexcept;
    // 대상마다 apply로 여러 필드를 함께 고친다(EditCommands::EditFields — undo 하나). 값 칸 하나가
    // 필드 둘 이상을 맞춰 써야 할 때 쓴다. fields는 apply가 고칠 맨 위 필드의 ID다. title이 비면 행
    // 제목("Edit {Name}")이다. 이 행이 읽기 전용이어도 부를 수 있다: 고치는 것은 fields이고, 그
    // 필드를 쓸 수 있는지는 명령이 본다.
    //
    // 오류(명령을 부르지 않음): 없는 행 NotFound, 문서를 고칠 수 없음 PermissionDenied, 끌기 중
    // Busy, 할당 실패. 명령 거부와 실패는 성공 결과 안의 CommandResult다(Warning은 Set과 같다).
    //
    // 사용 예(커브 칸이 에셋 목록과 번호를 함께 쓰기):
    //   const Guid fields[] = {settingsField, curveAssetsField};
    //   auto result = handle.EditTargets(fields, change, {});
    Result<CommandResult> EditTargets(Span<const Guid> fields,
                                      const Delegate<Result<bool>(ObjectHandle, uint32)>& apply,
                                      StringView title) const noexcept;

    // Text 행을 편집 명령 SetText로 쓴다(Docs/Design/Localization 6.4절 "LZ5c1 구현 규칙" — 원문
    // 확정·Localize·코드 문구 고르기·Unlink가 모두 이것이다). requests는 하나(모든 대상)거나 대상
    // 순서로 하나씩이다(호출 동안 산다). 지금 값과 같은 대상은 명령이 쓰지 않고, 모두 같으면 기록이
    // 없다. Transaction 제목은 Set과 같다("Edit {Name}"). 오류(명령을 부르지 않음): Text 행이 아님
    // Unsupported, 나머지는 Set과 같다. 명령 거부(서식 오류 InvalidValue 등)·충돌·실패는 성공 결과
    // 안의 CommandResult다(Warning은 Set과 같다).
    //
    // 사용 예(칸 확정 — 모든 대상이 에셋 문구):
    //   const TextEditRequest request{.form = TextEditForm::Asset, .source = typed, .key = {}};
    //   auto set = handle.SetText(Span<const TextEditRequest>(&request, 1));
    Result<CommandResult> SetText(Span<const TextEditRequest> requests) const noexcept;

    // value를 모든 대상에 쓴다(SetProperty — Transaction 하나). 오류(명령을 부르지 않음): 없는 행
    // NotFound, 값이 아닌 행 Unsupported, 읽기 전용 행(DisplayOnly·ReadOnly·읽기 실패·원본에 편집
    // 명령 없음) PermissionDenied, 원본에 진행 중인 끌기 Busy, 할당 실패. 명령 거부·충돌·실패는
    // 성공 결과 안의 CommandResult다. 비율 행(Actor Transform Scale)의 멤버이고 배율 잠금이 켜져
    // 있으면(InspectorUserSettings::preserveScaleRatio) 대상마다 다른 멤버에 새 값 / 그 대상 옛
    // 값을 곱해 함께 쓴다(Transaction 하나, 제목은 행 제목 — 옛 값이 0 근처면 다른 멤버는 그대로,
    // 29장 ST6d2c2). 이때 숫자가 아닌 value는 TypeMismatch, x·y·z 숫자 struct가 아닌 행은
    // Unsupported다.
    Result<CommandResult> Set(const FieldValue& value) const noexcept;

    // 이 행의 끌기를 시작한다(BeginInteractive — 잠금인 비율 행 멤버는 BeginTransaction과 대상마다
    // 시작 값, 단계마다 다른 멤버 = 새 값 × 시작 다른 / 시작 축). 오류는 Set과 같다(다른 행·같은
    // 행 끌기가 이미 있으면 Busy).
    Result<CommandResult> BeginDrag() const noexcept;

    // 끌기 중 값·마지막 값·취소다. 이 행의 끌기가 없으면 WrongContext다. CommitDrag가 Failed면
    // 끌기가 남는다(다시 Commit하거나 Cancel한다 — EditCommands와 같다).
    Result<CommandResult> UpdateDrag(const FieldValue& value) const noexcept;
    Result<CommandResult> CommitDrag(const FieldValue& value) const noexcept;
    Result<CommandResult> CancelDrag() const noexcept;

    // 이 행의 끌기가 진행 중인지다(회전 끌기 포함).
    bool IsDragging() const noexcept;

    // quaternion 행(Quat·Quatd struct)의 축 하나 회전 편집이다(29장 ST6d2b — UE
    // FComponentTransformDetails 회전 슬라이더). 대상마다 지금 회전을 Euler로 보고 그 축만
    // degrees로 바꾼 quaternion 네 멤버를 쓴다 — 다른 축은 대상마다 그대로다(대상마다 다른 회전도
    // 된다).
    //
    // SetRotationAxis는 Transaction 하나다(제목은 Set과 같다 — 구획 행이면 "Set Rotation"). 이미 그
    // 각인 대상은 쓰지 않고, 모두 그 각이면 명령 없이 성공이다.
    // BeginRotationDrag는 Transaction을 열고 대상마다 시작 Euler를 기억한다(끌기 중 Euler 뒤집힘이
    // 없다). UpdateRotationDrag는 기억한 Euler에서 그 축만 바꿔 쓰고(열린 Transaction 안이라 undo
    // 하나), CommitRotationDrag는 마지막 값을 쓰고 닫는다(모든 대상이 시작 각이면 기록 없이 취소).
    // CancelDrag는 Transaction을 취소해 시작 값으로 돌린다. 끌기 중 다른 쓰기는 Busy다.
    //
    // 오류: 없는 행 NotFound, quaternion 행이 아님 Unsupported, 읽기 전용 PermissionDenied, 끌기 중
    // Busy, 대상 회전 읽기 오류(영 quaternion InvalidArgument), 할당 실패. 이 행의 회전 끌기가 없는
    // Update·Commit은 WrongContext다. 명령 거부·충돌·실패는 성공 결과 안의 CommandResult다(Commit이
    // Success가 아니면 끌기가 남는다 — CancelDrag로 끝낸다).
    //
    // 사용 예:
    //   auto rotation = view.FindField("Actor/Transform/relativeTransform.rotation");
    //   (void)rotation.BeginRotationDrag();
    //   (void)rotation.UpdateRotationDrag(InspectorRotationAxis::Yaw, 30);
    //   (void)rotation.CommitRotationDrag(InspectorRotationAxis::Yaw, 45);   // undo 하나
    Result<CommandResult> SetRotationAxis(InspectorRotationAxis axis,
                                          double degrees) const noexcept;
    Result<CommandResult> BeginRotationDrag() const noexcept;
    // quaternion 행의 축별 Euler 각(도)을 out[InspectorRotationAxis 번호]에 쓴다: 대상마다 Euler로
    // 바꿔 그 축이 모두 같으면 그 각, 다르면 빈 값이다(UE FComponentTransformDetails — Yaw만 같은
    // 두 대상은 Yaw를 보인다). 읽기 전용 행도 읽는다. 오류: 행 없음 NotFound, quaternion 행이 아님
    // Unsupported, 숫자가 아닌 멤버 TypeMismatch, 영·비유한 quaternion InvalidArgument, 할당 실패.
    Result<void>
        ReadRotationAxes(Optional<double> (&out)[InspectorRotationAxisCount]) const noexcept;
    Result<CommandResult> UpdateRotationDrag(InspectorRotationAxis axis,
                                             double degrees) const noexcept;
    Result<CommandResult> CommitRotationDrag(InspectorRotationAxis axis,
                                             double degrees) const noexcept;

    // struct 행의 멤버 행 handle이다(member는 멤버 필드 도구 이름 — 예: "x"). 없는 행·struct가
    // 아닌 행·없는 멤버면 IsValid가 거짓인 handle이다(29장 ST6b3a 세부 2).
    FieldHandle Child(StringView member) const noexcept;
    // 이 멤버 행을 담은 struct 행이다. struct의 멤버가 아닌 행이면 IsValid가 거짓이다. 필드 공장이
    // 이웃 멤버를 함께 고칠 때 쓴다.
    //
    // 사용 예(외부 곡선 칸에서 인라인 곡선으로):
    //   const FieldHandle source = args.handle.Parent();
    //   (void)source.EditMember("curve", TypeIdOf<TangentCurve>(), copy);
    FieldHandle Parent() const noexcept;
    // 이 행이 보는 대상 객체의 수다. 없는 행이면 0이다.
    uint32 TargetCount() const noexcept;
    // 이 행의 짝이다(InspectorRowCompanion — 값 칸보다 오래 사는 상태). 행 하나에 하나다. 원본이
    // 쥐고, 돌려준 포인터는 대상을 바꾸거나 다시 짓기 전까지 쓴다. 오류: 없는 행 NotFound, 빈 값
    // InvalidArgument, 이미 있으면 AlreadyExists, 할당 실패.
    Result<void> SetCompanion(UniquePtr<InspectorRowCompanion> companion) const noexcept;
    // 없으면 null이다.
    InspectorRowCompanion* Companion() const noexcept;

    // 이 행의 값 칸을 만든다(격자가 행에 넣는 것과 같은 칸이고, 값이 바뀌면 원본이 다시 보인다).
    // 다른 행의 칸 안에 넣을 때 쓴다(MakeMemberCell). 오류: 없는 행 NotFound, 범주처럼 값 칸이
    // 없는 행 Unsupported, 등록부가 없음 NotReady, 공장 오류.
    Result<SharedPtr<ui::Element>> MakeCell(Allocator& allocator) const noexcept;

    // struct 행 하나의 여러 멤버를 Transaction 하나("Edit {Name}" — 이 행 이름)로 쓴다(ST6b3a 세부
    // 3). 모든 대상이 이미 그 값인 멤버는 건너뛰고, 모두 같으면 명령 없이 성공이다. 멤버 쓰기가
    // Success가 아니면 Transaction을 취소하고 그 결과를 돌려준다. 이 행의 BeginEdit와 EndEdit
    // 사이에서는 그 되돌리기에 든다. 그때 실패하면 EndEdit가 전부 취소한다. 오류: struct가 아닌 행
    // Unsupported, 없는 멤버 NotFound, 나머지는 Set과 같다.
    Result<CommandResult> SetMembers(Span<const InspectorMemberValue> values) const noexcept;

    // struct 행의 멤버를 C++ 값으로 읽고 고친다(29장 ST6d23, STD415). 행으로 보이지 않는
    // 멤버(내놓지 않은 필드)도 된다. FieldValue로 나타낼 수 없는 값을 칸 하나가 통째로 편집할 때
    // 쓴다(곡선). member는 멤버 필드의 도구 이름, type은 그 멤버의 struct 형식이다. 함수가 받는
    // 주소는 그 C++ 형식의 사본이다.
    //
    // EditMember는 되돌리기 하나다. 모든 대상이 거짓이면 기록 없이 성공이다. title이 비면 "Edit
    // {이름}"이다. 값의 검증 hook이 거부한 사본은 들어가지 않는다(Failed). 최상위 필드에 setter가
    // 있으면 명령이 거부한다(NotEditable).
    // BeginEdit와 EndEdit 사이의 EditMember는 되돌리기 하나로 모인다(이 행의 끌기다 — IsDragging,
    // 그동안 이 행의 SetMembers를 뺀 다른 쓰기는 Busy). EndEdit(false), CancelDrag, 다시 짓기는
    // 시작 값으로 되돌린다. 그 사이에 실패한 쓰기가 있으면 EndEdit(true)도 취소한다. 쓴 것이 없으면
    // 기록을 남기지 않는다.
    //
    // 오류: 없는 행이나 멤버 NotFound, struct 행이 아님 Unsupported, 멤버가 type이 아님
    // TypeMismatch, 읽기 전용 PermissionDenied, 끌기 중인 다른 행 Busy, 열지 않은 EndEdit
    // WrongContext, 묶이지 않은 함수 InvalidArgument, 사본을 뜰 수 없는 값(강한 참조를 담음)
    // Unsupported, 할당 실패. 명령의 거부·충돌·실패는 성공 결과 안의 CommandResult다.
    //
    // 사용 예(곡선에 키 하나 더하기):
    //   auto edited = handle.EditMember(
    //       "curve", GeneratedType<TangentCurve>::Id(),
    //       InspectorMemberEditor::CreateLambda([&](void* value, uint32) -> Result<bool> {
    //           auto added = static_cast<TangentCurve*>(value)->TryAddKey(key);
    //           return added ? Result<bool>::Success(true)
    //                        : Result<bool>::Failure(added.Error());
    //       }));
    Result<void> VisitMember(StringView member, TypeId type,
                             const InspectorMemberVisitor& visitor) const noexcept;
    Result<CommandResult> EditMember(StringView member, TypeId type,
                                     const InspectorMemberEditor& editor,
                                     StringView title = {}) const noexcept;
    Result<CommandResult> BeginEdit(StringView title = {}) const noexcept;
    Result<CommandResult> EndEdit(bool keep) const noexcept;

    // 값 칸이 쓰는 대상 Registry 도움이다(29.4절 4).
    // enum 필드의 enum 스키마 lease다(Enum()으로 읽는다 — 쥐는 동안 스키마가 산다). 오류: 없는 행
    // NotFound, enum 필드가 아님 TypeMismatch, 조회 오류.
    Result<TypeLease> AcquireEnum() const noexcept;
    // text를 대상 Registry 이름 pool의 Name으로 만든다(intern). 오류: 없는 행 NotFound, pool 없음
    // Unsupported, intern 오류.
    Result<Name> MakeName(StringView text) const noexcept;
    // name의 원문을 out에 쓴다. 오류: 없는 행 NotFound, pool 없음 Unsupported, Acquire 오류(다른
    // pool 토큰 StaleHandle), 할당 실패.
    Result<void> NameText(Name name, String& out) const noexcept;

private:
    friend ROCKS_INSPECTOR_API Result<InspectorValueCell>
    MakeTypeCell(const InspectorValueArgs& args) noexcept;

    InspectorSource* source_ = nullptr;
    uint64 key_ = 0;
};

} // namespace rocks::editor
