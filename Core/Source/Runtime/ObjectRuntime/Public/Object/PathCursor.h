#pragma once

#include <Object/AssetId.h>
#include <Object/DetachedPath.h>
#include <Object/PathKey.h>
#include <Object/PreparedReferences.h>
#include <Object/PropertyPath.h>

namespace rocks {

class PreparedStructElements;

} // namespace rocks

// 경로 접근 cursor의 공개 detail 선언이다(Docs/Design/ReflectionFoundations.ko.md 7.1절). 생성 경로
// 템플릿(Object/GeneratedPathAccess.h)이 멤버 함수를 부르므로 클래스 선언은 여기에 두고 구현은
// Private/PropertyPathCursor.cpp(연산 실행은 PropertyPathRunner.cpp)에 둔다. 사용자 코드는 쓰지
// 않는다 — 공개 API는 Object/PropertyPath.h의 handle + PropertyPath 연산뿐이다.
namespace rocks::detail {

// 경로 연산 종류다.
enum class PathOperation : uint8 {
    Read,
    Write,
    Length,
    Insert,
    Remove,
    // 배열 원소를 깊게 복사해 바로 뒤에 넣기다(PathDuplicateElement — 리플렉션 27절). 규칙은
    // Insert와 같고 입력 값이 없다.
    Duplicate,
    Clear,
    // Optional<값 struct> 필드의 기본 값 만들기·비우기다(리플렉션 B9e).
    EmplaceOptional,
    ResetOptional,
    // Optional<값 struct> 필드의 set 여부 조회다(PathIsOptionalSet — 결과는 Length 칸에 0·1).
    QueryOptional,
    // Map 항목·Set 원소의 key 단계 연산이다(리플렉션 B9f3): 있는지 조회(결과는 Length 칸에 0·1),
    // Set 원소 넣기·Map<K, 값 struct> 기본 값 넣기·초기화(결과는 Length 칸에 새로 넣었으면 1),
    // 지우기.
    Contains,
    InsertKey,
    EraseKey,
    // 필드·멤버 값 하나를 상자로 깊게 복사하기(PathDetach)와 상자와 맞바꿀 자리 찾기
    // (PathPrepareAttach)다(리플렉션 B9i3c0).
    Detach,
    Attach,
    // Map·Set 필드의 키를 삽입 순서대로 모두 읽기다(PathReadKeys — 리플렉션 B9i4).
    ReadKeys,
    // ObjectRefArray 필드의 원소를 순서대로 모두 읽기다(PathReadReferences — 리플렉션 B9i4).
    ReadReferences,
    // InstancedStruct 값의 형 바꾸기(그 struct 기본 값)·비우기·담긴 타입 조회다(리플렉션 B9j —
    // PathSetInstancedType·PathClearInstanced·PathReadInstancedType). 조회는 경로 실행기가
    // InstancedStruct 뒤 멤버 단계를 해석할 때도 앞 경로로 먼저 돌린다. 조회는 PropertyBag 끝에서
    // 묶음 struct(배치)를 돌려준다(리플렉션 B9n — 묶음 멤버 단계도 같은 조회로 해석한다).
    SetInstancedType,
    ClearInstanced,
    QueryInstanced,
    // PropertyBag 값의 배치 조회(PathReadPropertyBagDescs — 결과는 QueryInstanced와 같은 출력
    // lease)와 서술 바꾸기(PathSetPropertyBagDescs)다(리플렉션 B9n).
    QueryPropertyBag,
    SetPropertyBagDescs,
    // 클래스 필드의 값 자리 찾기다(ObjectFieldView·ResolveObjectValueLocation —
    // Docs/Design/StateTree 12.10절). 최상위 필드의 thunk만 받고 값은 읽지도 바꾸지도 않는다.
    Locate
};

// 해석한 경로 단계 하나다: 필드(스키마 안 위치), 바깥 필드에서 누적한 유효 플래그, 대상
// 형식(배열이면 원소, Map이면 값, Set이면 원소)의 등록 enum·struct, 선택자와 원소 index, key
// 단계면 키 값(리플렉션 B9f3 — key는 PathKey wire를 빌린다, Name 키는 표시 문자열과 pool 조회
// 결과 — keyFound가 거짓이면 pool에 없는 이름이라 어느 컨테이너에도 없다, 새로 넣을 때는 넣기
// 준비가 intern한 토큰을 keyName에 둔다)와 키 enum 스키마.
struct PathFrame {
    const FieldSchema* field = nullptr;
    usize schemaIndex = 0;
    uint32 effectiveFlags = 0;
    const EnumSchema* enumeration = nullptr;
    const EnumSchema* keyEnumeration = nullptr;
    StructView target;
    uint32 index = 0;
    PathSelector selector = PathSelector::None;
    PathKeyValue key;
    Name keyName{};
    bool keyFound = true;
};

struct PathRunner;

// 경로 연산 하나의 상태다(스택 전용, 복사·이동 금지). 소유 타입 lease·참조 값 lease·Borrow·encode
// 고정을 연산 끝까지 쥐고(멤버 소멸 순서가 고정 → Borrow → lease다), 해석 프레임(최대
// MaxPropertyPathSteps)·연산 입출력·StructRefArray 원소 위치를 담는다. 생성 thunk는 자기 단계만
// 처리하고 다음 단계는 Descend로 넘긴다. 아래 멤버는 생성 템플릿용이며 오류를 돌려주는 함수는 실패
// 사유를 지금 단계에 기록한다(처음 기록한 것만 남는다). 크기는 약 3.4 KB(단계 프레임 17개 — key
// 단계의 키 값 포함)이고 경로 연산마다 스택에 하나 둔다(작은 스택 worker는 그 몫을 잡는다).
class ROCKS_OBJECTRUNTIME_API PathCursor {
public:
    PathCursor(const PathCursor&) = delete;
    PathCursor& operator=(const PathCursor&) = delete;
    PathCursor(PathCursor&&) = delete;
    PathCursor& operator=(PathCursor&&) = delete;
    ~PathCursor() = default;

    PathOperation Operation() const noexcept {
        return operation_;
    }

    // 지금 처리하는 단계다.
    const PathFrame& Frame() const noexcept {
        return frames_[current_];
    }

    // 지금 단계가 경로의 마지막 단계인지다.
    bool IsLast() const noexcept {
        return current_ + 1 == count_;
    }

    ObjectRegistry& Registry() const noexcept {
        return registry_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    ObjectHandle OwnerHandle() const noexcept {
        return owner_;
    }

    // 시작 위치가 게시된 객체인지다(Registry 컨테이너 변경·live 참조 쓰기는 이때만 된다).
    bool IsLive() const noexcept {
        return root_ == PathTarget::Kind::Object;
    }

    // 쓰기 검증이 ReadOnly를 보지 않는지다: staged 객체와 staged 객체에서 분리한 상자(리플렉션
    // B9i3c1 — Docs/Design/ReflectionExtensions.ko.md 10.2절), 그리고 기록 값의 되쓰기(undo 참조
    // 기록 — PathRunner::AcceptRestoreWrites, Docs/Design/RocksStrata/17-StructuralChanges.ko.md
    // 17.11절)다.
    bool AcceptsReadOnlyWrites() const noexcept;

    // 시작 위치가 분리된 값(struct 값·상자)인지다(강한 참조 쓰기가 없다).
    bool IsDetached() const noexcept {
        return root_ == PathTarget::Kind::Struct || root_ == PathTarget::Kind::Detached;
    }

    // staged 시작 위치의 트랜잭션이다(아니면 nullptr).
    ConstructionContext* Construction() const noexcept {
        return construction_;
    }

    // 시작 위치가 원소 추가 준비물이 소유한 게시 전 StructRefArray 원소 블록인지다(리플렉션 B9i5 —
    // PathTarget::WithAddedElement).
    bool WritesAddedElement() const noexcept {
        return added_ != nullptr;
    }

    // 게시 전 원소 블록을 바꾸는 연산이 시작됐음을 준비물에 알린다(추가 원소 검증 표시를 내린다 —
    // ValidateAdded 뒤에 AddedTarget으로 쓴 변경도 게시 전에 다시 검증된다). 블록이 아니면 아무것도
    // 하지 않는다.
    void MarkAddedElementWritten() noexcept;

    // 게시 전 원소 블록 안의 강한 참조 멤버 field에 쓰기 입력(Input()의 reference)을 직접
    // 쓴다(리플렉션 B9i5). 대상의 생존·스키마 기대 타입은 검증 지점이 이미 봤고 여기서는 C++ 대상
    // 타입을 대조한다 (CheckWeakTarget). field가 시작 위치 블록 밖이면 InvalidArgument다. 간선은
    // 게시 때 선언한다(PreparedStructElements::AddedReferences).
    template <class T>
    Result<void> WriteAddedReference(ObjectRef<T>& field) noexcept {
        return WriteAddedReferenceAt(field.handle_, NativeTypeKey<T>());
    }

    // 빈 자리(unset Optional 등)에 새로 만드는 값의 allocator다: 객체(게시·staged)면
    // ObjectRegistry::ObjectAllocator, 분리된 값이면 그 값의 allocator다.
    Allocator& ValueAllocator() const noexcept;

    // 게시된 객체에서만 되는 끝 지점(Registry 컨테이너의 변경)이 부른다: 아니면
    // Unsupported(NoPathAccess)를 기록한다.
    Result<void> RequireLive() noexcept;

    // 지금 연산이 대상을 바꾸지 않는 읽기(Read·Length·QueryOptional·Contains·ReadKeys·
    // ReadReferences·QueryInstanced·QueryPropertyBag)인지다.
    bool IsReading() const noexcept {
        return operation_ == PathOperation::Read || operation_ == PathOperation::Length ||
               operation_ == PathOperation::QueryOptional ||
               operation_ == PathOperation::Contains || operation_ == PathOperation::ReadKeys ||
               operation_ == PathOperation::ReadReferences ||
               operation_ == PathOperation::QueryInstanced ||
               operation_ == PathOperation::QueryPropertyBag;
    }

    // 지금 단계(InstancedStruct 값 — 리플렉션 B9j, PropertyBag 값이면 그 묶음 struct — B9n)의 담긴
    // 값 value(type struct)로 내려간다. 경로 실행기는 이 단계 뒤 멤버를 같은 연산 안에서 먼저
    // 조회한 담긴 타입으로 해석했으므로 type이 그 해석과 같아야 한다(아니면
    // TypeMismatch(StaticTypeMismatch)). 비어 있으면(type이 빈 lease) NotFound(InstancedEmpty)다.
    // 그 밖은 Descend와 같다.
    Result<void> DescendInstanced(const TypeLease& type, void* value) noexcept;

    // PathSetInstancedType의 새 타입 lease·PathSetPropertyBagDescs의 새 배치 lease(서술 0개면 빈
    // lease)를 넘겨받는다(경로 실행기가 등록·담기 조건·깊이 합을 검사해 쥐었다 — 한 번만 부른다,
    // 두 번째는 빈 lease).
    TypeLease TakeInstancedInput() noexcept {
        return Move(instancedInput_);
    }

    // PathSetPropertyBagDescs가 옮기지 못한 옛 서술 id를 더할 목록이다(없으면 nullptr).
    Array<Guid>* PropertyBagSkipped() const noexcept {
        return bagSkipped_;
    }

    // QueryInstanced·QueryPropertyBag의 결과로 type(빈 lease면 비어 있음)을 복제해 출력에
    // 둔다(lease 복제의 오류 — ShuttingDown·Overflow는 그대로 실패로 기록한다).
    Result<void> PublishInstancedType(const TypeLease& type) noexcept;

    // Detach 끝 지점이다: value(ops 형식의 지금 값)를 출력 상자에 깊게 복사하고 상자를
    // 채운다(enter는 상자에서 경로를 시작하는 생성 함수). 게시된 객체면 고정 아래 복사하고 owner를
    // 다시 확인한다. copy·swap이 없으면 Unsupported(NotCopyable)다. decode는 상자를 통째로 채우는
    // 함수다(컨테이너가 아니면 비운다 — DetachedDecode).
    Result<void> DetachValue(const RuntimeValueOps& ops, const void* value,
                             DetachedPathFunction enter, DetachedDecode decode = {}) noexcept;

    // Attach 끝 지점이다: 상자 값의 형식이 ops와 같은지 대조하고(TypeMismatch(StaticTypeMismatch))
    // value 자리를 출력 PreparedAttach에 둔다(값은 바꾸지 않는다).
    Result<void> AttachValue(const RuntimeValueOps& ops, void* value) noexcept;

    // 객체 밖 최상위 필드의 Detach·Attach 끝 지점이다(Docs/Design/ExternalFieldStorage.ko.md
    // XF-D7·XF-D13): Detach는 host load로 상자를 채우고, Attach는 상자 값의 host 준비
    // (prepareStore)와 지금 값(게시 뒤 상자에 남길 옛 값)을 출력 PreparedAttach에 둔다.
    Result<void> DetachExternal() noexcept;
    Result<void> AttachExternal() noexcept;

    // 강한 참조를 담아 상자에 담을 수 없는 struct 필드의 Detach 끝 지점이다: 자리 찾기(undo의
    // struct 기록 — PathRunner::BindPlace)면 value 자리를 출력에 두고 성공한다(값을 복사하지
    // 않는다). 아니면 Unsupported(NotCopyable)다.
    Result<void> LocateStruct(void* value) noexcept;

    // PathPrepareReference(리플렉션 B9i3c2)인지다: 참조 쓰기 끝 지점이 값을 바꾸지 않고 자리를
    // 찾는다(Write 연산 — 검증은 PathWrite와 같다).
    bool LocatesReference() const noexcept {
        return reference_ != nullptr;
    }

    // 단일 참조 위치 끝 지점이다: field 자리와 그 대상 타입·지금 대상·원소 위치를 출력
    // PreparedReference에 둔다(값은 바꾸지 않는다).
    template <class T>
    Result<void> LocateReference(ObjectRef<T>& field) noexcept {
        return LocateReferenceAt(&field, &PreparedReference::PublishAt<T>, NativeTypeKey<T>(),
                                 field.Handle());
    }

    // 시작 위치에 건 Registry 컨테이너 준비 사본이다(리플렉션 B9i3c3 — PathTarget::WithReferences,
    // 없으면 nullptr). 있으면 ObjectRefArray·ObjectRefMap 끝 지점이 객체 대신 사본을 읽고 바꾼다.
    PreparedReferences* StagedReferences() const noexcept {
        return stage_;
    }

    // 준비 사본 끝 지점이 부른다: 사본이 묶이지 않았으면 container(그 연산 표 ops, 컨테이너
    // allocator)를 묶고 지금 내용(배열은 elements, Map은 사본 clone의 값)을 Previous로 둔다 —
    // 게시된 객체는 고정 아래 복사하고 owner를 다시 확인한다. 이미 묶였으면 같은 컨테이너·owner인지
    // 대조한다(아니면 InvalidArgument(InvalidValue)). clone은 결과와 무관하게 넘겨받는다(실패하거나
    // 이미 묶였으면 반환한다).
    Result<void> BindReferences(void* container, const ReferenceStageOps& ops,
                                Allocator& containerAllocator, Span<const ObjectHandle> elements,
                                void* clone) noexcept;

    // PathPrepareStructElements(리플렉션 B9i3c4)인지다: StructRefArray 끝 지점이 원소 수 대신 출력
    // 준비물에 배열을 묶는다(Length 연산).
    bool LocatesElements() const noexcept {
        return elements_ != nullptr;
    }

    // StructRefArray 끝 지점이 부른다: 출력 준비물이 묶이지 않았으면 storage에 묶고(지금 원소
    // 수·변경 계수), 묶였으면 같은 owner·배열(아니면 InvalidArgument(InvalidValue))과 변경
    // 계수(아니면 Busy)를 확인한 뒤 게시된 객체면 지울 원소 안의 참조를 다시 모은다. 할당은 고정
    // 아래 하고 owner를 다시 확인한다. elementType은 원소 struct의 native 키(NativeTypeKey<S>() —
    // 생성 thunk가 넘긴다, BuildTargets 3.8절 BS8d4)다.
    Result<void> BindStructElements(StructRefArrayStorage& storage,
                                    const void* elementType) noexcept;

    // Write·Insert의 입력 값이다(Insert의 struct 원소는 nullptr). 검증을 마친 값이다.
    const FieldValue* Input() const noexcept {
        return input_;
    }

    // Read의 out, Write의 previous, Remove의 removed다(주지 않았으면 nullptr — Read는 항상 있다).
    FieldValue* Output() const noexcept {
        return output_;
    }

    // ReadKeys의 out이다(리플렉션 B9i4 — 그 밖의 연산은 nullptr).
    Array<FieldValue>* KeysOutput() const noexcept {
        return keys_;
    }

    // Locate thunk가 멤버 형식의 값 자리 표를 알린다. ops는 정적 수명이다. 참이면 객체가 있으니
    // SetMemberAddress까지 부른다. 거짓이면 형식만 묻는 것이라 바로 성공을 돌려준다.
    bool DescribeMember(const RuntimeStructFieldOps& ops) noexcept {
        memberOps_ = &ops;
        return object_ != nullptr;
    }

    // Locate thunk가 멤버의 주소를 알린다. bit 멤버면 그것을 담은 객체의 주소다.
    void SetMemberAddress(const void* address) noexcept {
        memberAddress_ = address;
    }

    // 클래스 필드 thunk가 소유 객체 주소를 얻는다. 실제 객체 타입이
    // ownerNative(NativeTypeKey<Owner>)의 타입이거나 파생이 아니면
    // TypeMismatch(StaticTypeMismatch)다.
    Result<Object*> Owner(const void* ownerNative) noexcept;

    // 정적 대조: 지금 단계의 대상 형식 종류(FieldTargetType — 컨테이너면 원소·값)가 target이고
    // 필드 값 종류가 wrapper(C++ 멤버의 컨테이너 종류 — Array·Optional·Map·Set, 단일 값·struct면
    // Opaque)와 맞는지다(StaticTypeMismatch — 스키마의 S 필드에 C++ Optional<S>·OrderedMap 멤버가
    // 오는 혼동을 막는다). wrapper가 Opaque면 필드 값 종류가 컨테이너가 아니어야 한다.
    Result<void> CheckTarget(ValueKind target, ValueKind wrapper = ValueKind::Opaque) noexcept;

    // 정적 대조: 지금 단계의 대상 enum ID가 GeneratedType<E>::Id()인지(StaticTypeMismatch).
    Result<void> CheckEnum(TypeId enumeration) noexcept;

    // 정적 대조: 지금 단계(Map 필드)의 키 종류가 key이고, 키가 enum이면 키 enum ID가
    // enumeration인지다(StaticTypeMismatch — 리플렉션 B9f3, Set은 원소를 CheckTarget이 본다).
    Result<void> CheckKey(ValueKind key, TypeId enumeration = TypeId{}) noexcept;

    // ClassRef 키를 넣을 때(key 단계 Write·InsertKey) 그 클래스가 정적 Base staticNative
    // (NativeTypeKey<Base>)의 C++ 파생인지다(리플렉션 B9f3). 등록·스키마 Base 파생은 넣기
    // 준비(PrepareInsertedKey)가 봤고 그 클래스 lease를 쥐었다. null 키면 성공, 아니면 TypeMismatch
    // (StaticTypeMismatch)다.
    Result<void> CheckKeyClass(const void* staticNative) noexcept;

    // 정적 대조: 지금 단계의 대상 struct(배열이면 원소 struct)의 native 키가 nativeType
    // (NativeTypeKey<S>)인지(StaticTypeMismatch — MatchesStructView와 같은 형태).
    Result<void> CheckStruct(const void* nativeType) noexcept;

    // 지금 단계 대상 struct(배열이면 원소 struct)의 native 키다(없으면 null). 형식 지움 struct
    // 진입(Docs/Design/ExternalFieldStorage.ko.md XF-D16)이 쓴다 — 등록이 함수표 valueNativeType과
    // 그 레코드를 이미 대조했다.
    const void* TargetStructNative() const noexcept;

    // 분리 상자 루트의 값 연산이다(형식 지움 진입의 끝 단계 Detach·Attach — 분리 상자 루트가 아니면
    // null).
    const RuntimeValueOps* RootBoxValueOps() const noexcept;

    // 정적 대조: struct 멤버 thunk가 받은 struct 값의 타입(바로 바깥 단계의 대상 struct)이
    // structNative(NativeTypeKey<S>)인지(StaticTypeMismatch).
    Result<void> CheckMemberOwner(const void* structNative) noexcept;

    // structValue(지금 단계의 대상 struct 값 — CheckStruct로 타입을 대조한 주소)에서 다음 단계
    // 멤버의 경로 thunk를 부른다. 다음 단계가 없거나 structValue가 null이면 InvalidArgument, 다음
    // 멤버의 thunk가 없으면 Unsupported(NoPathAccess)다.
    Result<void> Descend(void* structValue) noexcept;

    // StructRefArray 원소로 들어간다(그 아래 참조 멤버 쓰기는 이 위치의 SetElementReference).
    void EnterElement(const StructElementLocation& element) noexcept {
        element_ = element;
        inElement_ = true;
    }

    // 지나온 StructRefArray 원소 위치다(없으면 nullptr).
    const StructElementLocation* Element() const noexcept {
        return inElement_ ? &element_ : nullptr;
    }

    // 지금 단계의 원소 index를 길이 size로 검사한다: 마지막 단계의 Insert는 index ≤ size, 그 밖은
    // index < size(아니면 InvalidArgument(IndexOutOfRange)). 선택자가 Index가 아니어도
    // InvalidArgument(IndexOutOfRange)다.
    Result<void> CheckIndex(usize size) noexcept;
    // 지금 단계 값이 놓인 위치 깊이다(그 값을 감싼 struct 단계 수 — 시작 struct 값은 1, 분리 상자는
    // 원래 자리 깊이부터). InstancedStruct 깊이 규칙과 같은 식이다.
    uint32 PositionDepth() const noexcept;
    // 지금 자리에 데이터 깊이 depth인 값을 놓을 수 있는지다(ExternalFieldStorage XF-D31 — 위치 깊이
    // + depth ≤ MaxStructDepth, depth 0은 정적 보장). 넘으면 CapacityExceeded(TooDeep)다.
    Result<void> CheckDataDepth(uint32 depth) noexcept;

    // 지금 단계의 컨테이너 필드(Array·Map·Set)에 newLength개를 둘 수 있는지다(MaxElements —
    // CapacityExceeded(TooManyElements)).
    Result<void> CheckLength(usize newLength) noexcept;

    // 지금 단계(마지막 key 단계)의 키를 컨테이너에 새로 넣기 전에 준비한다(리플렉션 B9f3 — 키가
    // 없을 때만 부른다, 있는 키의 교체·무동작 넣기는 부르지 않는다). ClassRef 키는 이 Registry에
    // 등록된 클래스이고 스키마 Base의 파생이어야 하고(lease를 쥔다 — CheckKeyClass가 정적 Base를
    // 대조한다, 미등록 NotFound·그 밖 InvalidArgument — 사유 InvalidKey), Name 키는 내용 규칙
    // (ValidateNameFieldText — InvalidArgument(InvalidKey)) 뒤 그 표시 문자열을 Registry pool에
    // intern한다(pool 없는 Registry의 None이 아닌 키는 Unsupported(InvalidKey), intern 오류는
    // 그대로). 할당 콜백의 재진입 쓰기를 막도록 고정을 쥔 뒤에 부른다.
    Result<void> PrepareInsertedKey() noexcept;

    // key 단계에서 키가 없을 때의 실패를 기록한다(NotFound(KeyNotFound)).
    Result<void> FailMissingKey() noexcept {
        return Fail(ErrorCode::NotFound, PropertyPathError::KeyNotFound);
    }

    // PathCount·PathContains·PathInsertKey·PathIsOptionalSet의 결과를 기록한다.
    void SetLength(usize length) noexcept {
        length_ = length;
    }

    // weak 참조 쓰기·삽입(Input()의 reference)의 대상이 정적 대상 타입 staticNative
    // (NativeTypeKey<T>)의 native 파생인지다(리플렉션 B9d1). 대상의 생존·스키마 기대 타입은 검증
    // 지점(PathRunner — ValidateFieldWrite)이 이미 봤다. null이면 성공, 아니면 TypeMismatch
    // (StaticTypeMismatch)다.
    Result<void> CheckWeakTarget(const void* staticNative) noexcept;

    // weak 참조 쓰기·삽입의 대상이 기대 TypeId expected(기반 사슬·interface 구현)인지다 — 형식 지움
    // 칸(XF9 Map 값·XF10 런타임 struct 멤버)은 정적 대상이 없어 native 파생 대신 TypeId로 본다(같은
    // C++ 기반의 다른 런타임 클래스를 가른다). null·expected 0이면 성공, 아니면 TypeMismatch
    // (StaticTypeMismatch)다.
    Result<void> CheckWeakTargetType(TypeId expected) noexcept;

    // ClassRef 쓰기·삽입(Input()의 guid)의 클래스가 정적 Base staticNative(NativeTypeKey<Base>)의
    // C++ 파생인지다(리플렉션 B9d2). 등록·스키마 Base 파생은 검증 지점(PathRunner —
    // ValidateClassReference)이 이미 봤고 그 클래스 lease를 쥐었다. null이면 성공, 아니면
    // TypeMismatch(StaticTypeMismatch)다. 클래스가 Deprecated면(리플렉션 B9h2) 그 자리의 지금 값
    // current와 같을 때만 받는다(같은 값의 재기록 — 새 원소·Map 항목은 current 0이라 거부,
    // InvalidArgument(InvalidValue)).
    Result<void> CheckClassTarget(const void* staticNative, TypeId current = TypeId{}) noexcept;

    // 할당하는 쓰기 끝 지점이 할당 전에 owner를 encode 고정한다(이미 고정했으면 그대로 성공 —
    // Read는 처음부터 고정한다). 고정 중 재진입 쓰기·Registry 컨테이너 변경·SetEdge는 Busy다.
    Result<void> Pin() noexcept;

    // 게시 직전에 owner의 논리 수명을 다시 확인한다(Borrow.Get — 고정은 RequestDestroy를 막지
    // 않는다). Destroyed 등이면 게시하지 않는다.
    Result<void> CheckOwner() noexcept;

    // 게시 뒤 고정을 푼다(옛 값·옛 버퍼는 그 뒤에 반환한다).
    void ReleasePin() noexcept {
        pin_.Reset();
    }

    // Read: owner를 다시 확인한 뒤 고정을 풀고 value를 out으로 옮긴다(out의 옛 버퍼는 고정 밖에서
    // 반환한다).
    Result<void> PublishRead(FieldValue& value) noexcept;

    // ReadKeys: owner를 다시 확인한 뒤 고정을 풀고 keys(KeysOutput()의 allocator로 만든 키 목록)를
    // out으로 옮긴다(out의 옛 원소는 고정 밖에서 반환한다).
    Result<void> PublishKeys(Array<FieldValue>& keys) noexcept;

    // ReadReferences 끝 지점이다: source(ObjectRefArray 또는 준비 사본의 handle 목록)의 원소를
    // out의 allocator로 만든 새 목록에 복사해 게시한다. 고정은 게시된 객체의 배열만 지키고 staged
    // 객체와 준비 사본은 할당 콜백이 바꿀 수 있으므로, 자리를 먼저 잡고 그 뒤에 source를 본다(할당
    // 중에 늘었으면 다시 잡는다).
    template <class Source>
    Result<void> ReadReferences(const Source& source) noexcept {
        Array<ObjectHandle> copies(references_->GetAllocator());
        while (copies.Capacity() < source.Size()) {
            if (auto reserved = copies.TryReserve(source.Size()); !reserved) {
                return Fail(reserved.Error());
            }
        }

        for (const ObjectHandle element : source.View()) {
            // 자리를 먼저 잡았으므로 실패하지 않는다.
            static_cast<void>(copies.TryPushBack(element));
        }

        return PublishReferences(copies);
    }

    // ReadReferences: owner를 다시 확인한 뒤 고정을 풀고 elements(out의 allocator로 만든 목록)를
    // out으로 옮긴다(out의 옛 버퍼는 고정 밖에서 반환한다). 실패하면 out은 그대로다.
    Result<void> PublishReferences(Array<ObjectHandle>& elements) noexcept;

    // 성공한 쓰기·삭제의 옛 값(value)을 Output()으로 옮긴다. 고정을 푼 뒤에 부른다. Output()이
    // 없으면 아무것도 하지 않는다.
    void PublishOutput(FieldValue& value) noexcept;

    // 성공한 참조 쓰기·삭제의 옛 handle을 Output()에 담는다(없으면 아무것도 하지 않는다).
    void PublishReference(ObjectHandle previous) noexcept;

    // String·Soft 경로(text, Soft면 asset도) 끝 지점의 읽기·쓰기다(Read는 out의 allocator로 복사,
    // Write는 text의 allocator로 새 값을 만들어 고정 아래 owner 재확인 뒤 Swap으로 게시하고
    // previous를 담는다).
    Result<void> ReadText(const String& text, const AssetId* asset) noexcept;
    Result<void> WriteText(String& text, AssetId* asset) noexcept;

    // Text 끝 지점(리플렉션 B9l)의 읽기·쓰기다. 노드는 프로세스 수명의 문구 allocator에 있어
    // Clone으로 공유한다(할당 없음 — Docs/Design/Localization 4.8절). Read는 처음부터 쥔 고정 아래
    // out에 Clone한다. Write는 고정을 쥔 뒤 새 값과 옛 값(previous를 받을 때)을 Clone하고 owner를
    // 다시 확인한 다음 노드를 맞바꾸고 고정을 푼다 — 옛 노드는 고정 밖에서 반환한다.
    Result<void> ReadTextValue(const Text& text) noexcept;
    Result<void> WriteTextValue(Text& text) noexcept;

    // 삭제할 String·Soft 원소의 값을 captured(Output()의 allocator)에 담을 준비를 한다: allocator가
    // 같으면 moveText = true(게시 뒤 버퍼를 옮긴다), 다르면 고정 아래 복사하고 owner를 다시
    // 확인한다.
    Result<void> CaptureText(const String& text, const AssetId* asset, FieldValue& captured,
                             bool& moveText) noexcept;

    // 실패를 지금 단계에 reason으로 기록하고 code를 돌려준다. 실패를 기록하면 고정을 곧바로 푼다
    // (Fail·FailValue·Finish·cursor의 오류 반환 모두) — 호출한 thunk 지역의 임시 버퍼는 그 뒤에
    // 반환된다.
    Result<void> Fail(ErrorCode code, PropertyPathError reason = PropertyPathError::None) noexcept;

    // 값 쓰기(WriteTargetValue)의 실패를 기록한다: TypeMismatch는 StaticTypeMismatch(정적 enum ID),
    // InvalidArgument는 InvalidValue, 그 밖(Overflow·OutOfMemory)은 None이다.
    Result<void> FailValue(ErrorCode code) noexcept;

    // Registry 호출 결과를 그대로 돌려주되 실패면 사유 None으로 기록한다.
    Result<void> Finish(Result<void> result) noexcept;

private:
    friend struct PathRunner;

    PathCursor(ObjectRegistry& registry, const ObjectAccessContext& access,
               const PathTarget& target, PathOperation operation, const FieldValue* input,
               FieldValue* output, PropertyPathFailure* failure) noexcept;

    void Record(ErrorCode code, PropertyPathError reason) noexcept;

    Result<void> LocateReferenceAt(void* field, PreparedReference::PublishFunction publish,
                                   const void* nativeType, ObjectHandle previous) noexcept;

    Result<void> WriteAddedReferenceAt(ObjectHandle& field, const void* nativeType) noexcept;

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    ObjectHandle owner_;
    // 시작 위치(PathTarget — 리플렉션 B9i3c0): staged 트랜잭션, struct 값의 lease·view·저장소·
    // allocator, 상자.
    PathTarget::Kind root_;
    ConstructionContext* construction_;
    const TypeLease* rootLease_;
    StructView rootView_;
    void* rootValue_;
    Allocator* rootAllocator_;
    DetachedValue* rootBox_;
    // Detach의 출력 상자·Attach의 입력 상자와 Attach의 출력 자리다.
    DetachedValue* box_ = nullptr;
    PreparedAttach* attach_ = nullptr;
    // 강한 참조를 담은 struct 필드의 자리를 받을 출력이다(있으면 Detach가 상자 없이 자리만 찾는다).
    void** place_ = nullptr;
    // Attach가 상자 값 트리의 검증 hook을 부르는지다(PathPrepareAttach의 validateHooks).
    bool validateHooks_ = true;
    // PathPrepareReference의 출력 자리다(리플렉션 B9i3c2).
    PreparedReference* reference_ = nullptr;
    // 기록 값의 되쓰기다(undo 참조 기록 — ReadOnly를 막지 않는다).
    bool restoreWrites_ = false;
    // 로드 복원 쓰기다(PathRestoreWeakReference — ReadOnly를 막지 않고 최상위 필드도 등록된 write
    // 대신 경로 thunk로 setter·통지 없이 쓴다).
    bool loadRestore_ = false;
    // 시작 위치에 건 Registry 컨테이너 준비 사본이다(리플렉션 B9i3c3).
    PreparedReferences* stage_;
    // 시작 위치가 원소 추가 준비물의 게시 전 원소 블록이면 그 준비물이다(리플렉션 B9i5).
    PreparedStructElements* added_;
    // PathPrepareStructElements의 출력 준비물이다(리플렉션 B9i3c4).
    PreparedStructElements* elements_ = nullptr;
    PathOperation operation_;
    const FieldValue* input_;
    FieldValue* output_;
    Array<FieldValue>* keys_ = nullptr;
    // ReadReferences의 out이다(그 밖의 연산은 nullptr).
    Array<ObjectHandle>* references_ = nullptr;
    // QueryInstanced의 출력 lease다(리플렉션 B9j).
    TypeLease* instancedOut_ = nullptr;
    PropertyPathFailure* failure_;
    TypeLease ownerType_;
    TypeLease expectedType_;
    TypeLease referencedType_;
    TypeLease keyClass_;
    // InstancedStruct 뒤 멤버 단계를 해석한 담긴 struct lease(경로에 하나 — 담긴 struct는
    // InstancedStruct를 담지 않는다)와 그 단계 index, PathSetInstancedType의 새 타입
    // lease다(리플렉션 B9j).
    TypeLease instancedType_;
    usize instancedStep_ = IndexNone;
    TypeLease instancedInput_;
    TypeId instancedRequest_{};
    // PathSetPropertyBagDescs의 새 서술과 건너뛴 id 출력이다(리플렉션 B9n).
    Span<const PropertyBagPropertyDesc> bagDescs_;
    Array<Guid>* bagSkipped_ = nullptr;
    // 시작 위치의 사본이다(InstancedStruct 단계의 담긴 타입 조회가 같은 시작 위치로 하위 연산을
    // 돌린다). 호출자의 PathTarget 객체를 가리키지 않고 값으로 쥔다 — PathTarget은 값 타입이라
    // 임시 값(PathTarget::Value(box))으로 넘어올 수 있고, 연산 끝까지 살아야 하는 것은 그것이
    // 가리키는 트랜잭션·struct 값·상자뿐이다(Object/PathTarget.h).
    PathTarget target_;
    Borrow<Object> borrow_;
    EncodePin pin_;
    Object* object_ = nullptr;
    const RuntimeFieldOps* topOps_ = nullptr;
    PathFrame frames_[MaxPropertyPathSteps];
    usize count_ = 0;
    usize current_ = 0;
    usize length_ = 0;
    StructElementLocation element_{};
    bool inElement_ = false;
    bool failed_ = false;
    // 객체(게시·staged) 시작 위치의 변경 연산이 struct 검증 hook 안을 바꾸면 연산하지 않고 그 가장
    // 바깥 hook struct의 단계를 hookStep_에 남기고 돌아온다(redirectHooks_ — 공개 경로 연산
    // 진입점만 켠다, Docs/Design/CurveData/README.ko.md 9.1절). 진입점이 그 자리를 상자로 분리해
    // 상자 위에서 연산하고 검증한 뒤 게시한다.
    bool redirectHooks_ = false;
    usize hookStep_ = IndexNone;
    // 끝 단계가 Set 원소(키 단계)인지다. 상자 경로가 InsertKey의 "바뀐 것 없음"(이미 있는 Set
    // 원소)과 Map 값 초기화(이미 있는 키를 기본 값으로)를 가른다.
    bool setElement_ = false;
    // Run이 게시된 객체의 최상위 단일 값을 등록된 read·write로 다뤘는지다. 그 쓰기는
    // FieldWriteOperation이 알리므로(값 같음 포함) 경로 진입점이 최상위 필드를 다시 알리지 않는다
    // (Docs/Design/ChangeNotification.ko.md CN-D10).
    bool topValue_ = false;
    // 쓰기 검사(PathCheckWrite)다: 검증(5·6단계)을 마치면 Borrow·쓰기 없이 돌아온다.
    bool checkOnly_ = false;
    // 게시된 객체 시작 위치의 변경 연산이 setter 있는 최상위 필드(RuntimeFieldOps::setter)를 지나면
    // 연산하지 않고 그 setter를 남기고 돌아온다(redirectHooks_를 켠 공개 진입점만 —
    // Docs/Design/ChangeNotification.ko.md CN-D14). 진입점이 최상위 값을 상자로 분리해 연산하고
    // setter로 넣는다.
    FieldSetterFunction setter_ = nullptr;
    // 게시된 객체 시작 위치의 읽기 연산이 getter 있는 최상위 필드(RuntimeFieldOps::getter)를
    // 지나면 연산하지 않고 그 getter를 남기고 돌아온다(Docs/Design/ChangeNotification.ko.md
    // CN-D25). PathRunner::Run이 최상위 값을 getter로 상자에 받아 같은 연산을 상자에 한다.
    FieldGetterFunction getter_ = nullptr;
    // 최상위 필드의 게시된 객체 분리가 getter 값을 담는지다(PathRunner::SkipGetter가 끈다).
    bool fillFromGetter_ = true;
    // 객체(게시·staged) 시작 위치의 읽기 연산이 객체 밖 최상위 필드(RuntimeFieldOps::external)를
    // 지나면 연산하지 않고 돌아온다(Docs/Design/ExternalFieldStorage.ko.md XF-D7).
    // PathRunner::Run이 최상위 값을 host load로 상자에 받아 같은 연산을 상자에 한다(getter 경유와
    // 같은 흐름).
    bool externalRead_ = false;
    // Locate의 결과다.
    const RuntimeStructFieldOps* memberOps_ = nullptr;
    const void* memberAddress_ = nullptr;
};

} // namespace rocks::detail
