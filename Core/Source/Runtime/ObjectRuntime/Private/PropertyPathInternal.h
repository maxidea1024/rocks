#pragma once

#include <Object/PathCursor.h>

// 경로 접근 구현 파일(PropertyPathCursor.cpp·PropertyPathRunner.cpp·PropertyPathText.cpp)이 함께
// 쓰는 내부 정의다. 연산 실행기(detail::PathRunner — PathCursor의 friend)를 둔다.
namespace rocks::detail {

// 담긴 값을 바꾸는 연산의 입력이다: PathSetInstancedType의 새 struct ID(리플렉션 B9j)와
// PathSetPropertyBagDescs의 새 서술·건너뛴 id 출력(리플렉션 B9n). 상자 경로(hook·setter)도 같은
// 입력을 다시 건다.
struct ContentRequest {
    TypeId type{};
    Span<const PropertyBagPropertyDesc> descs;
    Array<Guid>* skipped = nullptr;
};

// 경로 연산의 실행 순서다(Docs/Design/ReflectionFoundations.ko.md 7.1절 "오류 순서"):
// 입력 형식 → 문맥과 수명 → 단계 순서의 해석(key 값 포함) → 끝 지점 분류(통째, thunk 없음) →
// 참조 값 lease → 단일 검증 지점 → Borrow와 고정 → 생성 thunk 실행(정적 대조, index·key, 길이,
// 키가 없을 때만 넣기 준비, 할당, 게시 직전 재확인).
struct PathRunner {
    // 경로 연산 하나를 실행한다. getter 있는 최상위 필드를 지나는 게시된 객체의 읽기(RunSteps가
    // getter를 남긴다 — CN-D25)는 RunThroughGetter로 이어 간다.
    static Result<void> Run(PathCursor& cursor, PropertyPath path) noexcept;

    // 위 실행 순서 그대로의 본체다.
    static Result<void> RunSteps(PathCursor& cursor, PropertyPath path) noexcept;

    // getter 있는 최상위 필드(path.steps[0])를 지나는 게시된 객체의 읽기다(Docs/Design/
    // ChangeNotification.ko.md CN-D25 — UE PerformOperationWithGetter): 최상위 필드를 상자로
    // 분리하면(분리가 getter로 채운다 — PathCursor::DetachValue) 같은 연산을 같은 경로로 상자에
    // 한다. 출력(output·키 목록·담긴 타입·Detach 상자)은 cursor가 건 그대로 쓴다.
    static Result<void> RunThroughGetter(PathCursor& cursor, PropertyPath path) noexcept;

    static Result<void> RunTopRead(PathCursor& cursor) noexcept;
    static Result<void> RunTopWrite(PathCursor& cursor) noexcept;
    // 객체 밖 최상위 단일 값의 staged 읽기·쓰기다(등록된 readStaged·writeStaged — XF-D7).
    static Result<void> RunTopStagedExternal(PathCursor& cursor) noexcept;

    // key 단계(frame — 필드·키 enum을 채운 뒤)의 키를 해석한다(리플렉션 B9f3): 종류(TypeMismatch
    // (InvalidKey)), wire 정규형·미선언 enum 키(InvalidArgument(InvalidKey)), Name 키의 pool
    // 조회(없으면 keyFound 거짓 — pool을 늘리지 않는다).
    static Result<void> ResolveKey(PathCursor& cursor, PathFrame& frame,
                                   const PathKey& key) noexcept;

    // 마지막 key 단계에 키를 새로 넣기 전의 준비다(생성 thunk가 키가 없을 때만 고정 아래
    // PathCursor::PrepareInsertedKey로 부른다):
    // ClassRef 키의 등록·Base 파생 lease(keyClass_), Name 키의 내용 규칙과 intern(keyName).
    static Result<void> PrepareInsertedKey(PathCursor& cursor, PathFrame& frame) noexcept;

    static PathCursor Make(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const PathTarget& target, PathOperation operation,
                           const FieldValue* input, FieldValue* output,
                           PropertyPathFailure* failure) noexcept {
        return PathCursor(registry, access, target, operation, input, output, failure);
    }

    // object가 null이 아니면 그 객체의 field 멤버 주소를, null이면 그 형식의 값 자리 표만
    // 찾는다(PathOperation::Locate). ops는 type의 field 함수표다. 주소는 부르는 쪽이 읽기 Borrow를
    // 쥔 동안만 유효하다. 자리를 줄 수 없는 필드는 Unsupported다.
    struct MemberLocation {
        const RuntimeStructFieldOps* ops = nullptr;
        const void* address = nullptr;
    };

    static Result<MemberLocation> Locate(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, const TypeLease& type,
                                         usize field, Object* object) noexcept;

    // Detach의 출력 상자·Attach의 입력 상자와 Attach의 출력 자리를 건다(리플렉션 B9i3c0).
    // validateHooks는 Attach가 상자 값 트리의 검증 hook을 부르는지다(PathPrepareAttach).
    static void BindBox(PathCursor& cursor, DetachedValue& box, PreparedAttach* attach,
                        bool validateHooks = true) noexcept {
        cursor.box_ = &box;
        cursor.attach_ = attach;
        cursor.validateHooks_ = validateHooks;
    }

    // 게시된 객체의 최상위 struct 필드 자리를 찾는 Detach로 만든다(undo의 struct 기록 —
    // Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 ST4c3a3). 상자 없이 자리만 out에
    // 둔다. 자리는 객체가 사는 동안 그대로이고, 읽는 동안의 고정은 호출자가 쥔다.
    static void BindPlace(PathCursor& cursor, void*& out) noexcept {
        cursor.place_ = &out;
    }

    // box를 기록한 값의 되쓰기 상자로 표시한다(Attach가 ReadOnly 자리를 막지 않는다 — CN-D19,
    // Interactive 취소·undo). 상자를 비우면 풀린다.
    static void MarkRestore(DetachedValue& box) noexcept {
        box.restore_ = true;
    }

    // box를 다른 타입의 같은 모양 필드 field에 다시 묶는다(AssignDetachedValues — 재생성이 옛
    // revision 타입 객체에서 잡은 값을 새 타입 객체에 쓴다, ScriptRuntime 31장 32.52절 c5b-D4).
    // 호출자가 모양을 대조한다(C++ 형식은 붙이기 thunk가 대조한다).
    static void RebindBox(DetachedValue& box, const FieldSchema& field) noexcept {
        box.field_ = &field;
    }

    // 두 값 연산 표가 같은 값 형을 다루는지다(같은 표이거나 내용이 같다 — Sparks 클래스는 struct
    // 필드의 값 연산 사본을 클래스 revision마다 새로 만들므로 포인터만으로는 가르지 못한다,
    // CN-D32).
    static bool SameValueOps(const RuntimeValueOps* left, const RuntimeValueOps* right) noexcept {
        if (left == right) {
            return true;
        }

        if (left == nullptr || right == nullptr) {
            return false;
        }

        return left->size == right->size && left->alignment == right->alignment &&
               left->nativeType == right->nativeType && left->construct == right->construct &&
               left->destroy == right->destroy && left->copy == right->copy &&
               left->swap == right->swap && left->validateTree == right->validateTree &&
               left->constructWith == right->constructWith &&
               left->constructContext == right->constructContext &&
               left->optionalElement == right->optionalElement &&
               left->optionalValue == right->optionalValue;
    }

    // 두 표가 다른 모듈이 만든 같은 C++ 형식의 것인지다(CN-D32 "모듈 사이의 같은 형식" — 상속한
    // 필드의 thunk는 파생 클래스의 모듈이 인스턴스화하므로 키와 함수 주소가 다를 수 있다). 이름이
    // 없는 표(Monolithic·실행 중에 만든 표)는 거짓이다.
    static bool SameNamedType(const RuntimeValueOps& left, const RuntimeValueOps& right) noexcept {
        return !left.typeName.IsEmpty() && left.typeName == right.typeName &&
               left.size == right.size && left.alignment == right.alignment;
    }

    // 두 struct view가 같은 등록의 것인지다(둘 다 비었어도 참).
    static bool SameStructRecord(const StructView& left, const StructView& right) noexcept {
        return left.IsEmpty() ? right.IsEmpty()
                              : !right.IsEmpty() && &left.Schema() == &right.Schema();
    }

    // 상자 값이 지금 단계의 멤버(ops로 다루는 자리)와 같은 C++ 형식인지다(Attach의 형식 대조). 다른
    // 모듈이 만든 표면 이름으로 견주고, 그때는 enum·키 enum·struct 레코드도 같아야 한다.
    static bool HoldsType(const DetachedValue& box, const RuntimeValueOps& ops,
                          const PathFrame& frame) noexcept {
        if (box.ops_->nativeType == ops.nativeType) {
            return box.ops_->size == ops.size;
        }

        return SameNamedType(*box.ops_, ops) && box.enumeration_ == frame.enumeration &&
               box.keyEnumeration_ == frame.keyEnumeration &&
               SameStructRecord(box.target_, frame.target);
    }

    // 두 상자가 같은 값 형 레코드(값 연산·경로 진입 함수·enum·키 enum·struct)로 분리됐는지다
    // (Docs/Design/ChangeNotification.ko.md CN-D32 — 같은 TypeId의 새 revision struct·enum은
    // 레코드가 달라 배치가 다를 수 있다). 다른 모듈이 만든 같은 형식의 표면 함수와 진입 함수의
    // 주소는 보지 않는다(호출자가 필드 모양을 이미 대조했다).
    static bool SameValueBinding(const DetachedValue& left, const DetachedValue& right) noexcept {
        const bool sameOps = (SameValueOps(left.ops_, right.ops_) && left.enter_ == right.enter_) ||
                             (left.ops_ != nullptr && right.ops_ != nullptr &&
                              SameNamedType(*left.ops_, *right.ops_));
        return sameOps && left.enumeration_ == right.enumeration_ &&
               left.keyEnumeration_ == right.keyEnumeration_ &&
               SameStructRecord(left.target_, right.target_);
    }

    // 최상위 필드 값의 기록 상자인지다(CaptureUndoValue가 만든 것 — 경로로 멤버를 분리한 상자는
    // 아니다).
    static bool IsTopLevelRestoreBox(const DetachedValue& box) noexcept {
        return box.restore_ && box.position_ == 0;
    }

    // box를 probe(같은 FieldId를 지금 형에서 분리한 상자 — SameValueBinding이 참)의 필드에 묶고
    // 소유 타입 lease를 lease로 바꾼다(CN-D32 — 옛 revision lease를 놓는다). 값 연산·struct view도
    // probe 것으로 바꾼다(같은 형식의 옛 사본은 옛 lease와 함께 사라진다). 값은 그대로다.
    static void AdoptBinding(DetachedValue& box, const DetachedValue& probe,
                             TypeLease lease) noexcept {
        box.field_ = probe.field_;
        box.effectiveFlags_ = probe.effectiveFlags_;
        box.ops_ = probe.ops_;
        box.enter_ = probe.enter_;
        box.target_ = probe.target_;
        box.lease_ = Move(lease);
    }

    // 상자 값이 놓였던 필드의 대상 struct다(struct·struct 원소 필드가 아니면 빈 view).
    static StructView BoxStruct(const DetachedValue& box) noexcept {
        return box.target_;
    }

    // 상자 위 쓰기가 ReadOnly 자리를 받는지를 정한다(되돌리기용 — AcceptReadOnlyWrites는 켜기만
    // 한다).
    static void SetAcceptsReadOnly(DetachedValue& box, bool accepts) noexcept {
        box.acceptsReadOnly_ = accepts;
    }

    // 최상위 필드의 분리가 getter 대신 메모리를 복사하게 한다(CN-D25 — 최상위 값 전체를 setter로
    // 쓰는 상자는 기준 값을 곧 덮는다).
    static void SkipGetter(PathCursor& cursor) noexcept {
        cursor.fillFromGetter_ = false;
    }

    // 기록 값의 되쓰기로 표시한다(undo 참조 기록 — 쓰기 검증이 ReadOnly를 막지 않는다,
    // Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절).
    static void AcceptRestoreWrites(PathCursor& cursor) noexcept {
        cursor.restoreWrites_ = true;
    }

    // 로드 복원 쓰기로 표시한다(PathRestoreWeakReference — Docs/Design/Prefab/11-Pf5Placement.ko.md
    // 14.8절): ReadOnly를 막지 않고 최상위 필드도 경로 thunk로 쓴다(setter·통지 없음).
    static void LoadRestore(PathCursor& cursor) noexcept {
        cursor.loadRestore_ = true;
    }

    // PathPrepareReference의 출력 자리를 건다(리플렉션 B9i3c2).
    static void BindReference(PathCursor& cursor, PreparedReference& out) noexcept {
        cursor.reference_ = &out;
    }

    // QueryInstanced의 출력 lease를 건다(리플렉션 B9j).
    static void BindInstancedType(PathCursor& cursor, TypeLease& out) noexcept {
        cursor.instancedOut_ = &out;
    }

    // PathSetInstancedType의 새 타입 ID·PathSetPropertyBagDescs의 새 서술과 건너뛴 id 출력을
    // 건다(리플렉션 B9j·B9n — 등록 struct·배치 조회, 담기 조건, 깊이 합 검사는 Run의 검증 지점이 끝
    // 단계 위치 깊이로 한다).
    static void BindContentRequest(PathCursor& cursor, const ContentRequest& request) noexcept {
        cursor.instancedRequest_ = request.type;
        cursor.bagDescs_ = request.descs;
        cursor.bagSkipped_ = request.skipped;
    }

    // InstancedStruct 단계 index의 담긴 타입을 같은 시작 위치에서 path 앞부분(그 단계까지)으로
    // 조회해 그 단계의 대상 struct로 둔다(리플렉션 B9j). 비어 있으면 NotFound(InstancedEmpty)다.
    static Result<void> ResolveInstancedStep(PathCursor& cursor, PropertyPath path,
                                             usize index) noexcept;

    // PathReadKeys의 출력 키 목록을 건다(리플렉션 B9i4).
    static void BindKeys(PathCursor& cursor, Array<FieldValue>& out) noexcept {
        cursor.keys_ = &out;
    }

    // PathReadReferences의 출력 목록을 건다(리플렉션 B9i4).
    static void BindReferences(PathCursor& cursor, Array<ObjectHandle>& out) noexcept {
        cursor.references_ = &out;
    }

    // PathPrepareStructElements의 출력 준비물을 건다(리플렉션 B9i3c4).
    static void BindElements(PathCursor& cursor, PreparedStructElements& out) noexcept {
        cursor.elements_ = &out;
    }

    static usize Length(const PathCursor& cursor) noexcept {
        return cursor.length_;
    }

    // 객체 시작 위치의 변경이 검증 hook 있는 struct 안이면 연산 대신 그 단계를 남기게 한다
    // (Docs/Design/CurveData/README.ko.md 9.1절 — 공개 경로 연산 진입점만 켠다).
    static void RedirectHooks(PathCursor& cursor) noexcept {
        cursor.redirectHooks_ = true;
    }

    // 검증(5·6단계)을 마치면 Borrow·쓰기 없이 돌아오게 한다(PathCheckWrite).
    static void CheckOnly(PathCursor& cursor) noexcept {
        cursor.checkOnly_ = true;
    }

    // Run의 끝 단계가 Set 원소(키 단계)였는지다.
    static bool EndsAtSetElement(const PathCursor& cursor) noexcept {
        return cursor.setElement_;
    }

    // RedirectHooks를 건 Run이 남긴 가장 바깥 hook struct 단계다(없으면 IndexNone).
    static usize HookStep(const PathCursor& cursor) noexcept {
        return cursor.hookStep_;
    }

    // Run이 최상위 단일 값의 등록된 read·write 경로를 썼는지다(그 쓰기는 스스로 알린다 — CN-D10).
    static bool RanTopValue(const PathCursor& cursor) noexcept {
        return cursor.topValue_;
    }

    // RedirectHooks를 건 Run이 남긴 최상위 필드의 setter다(없으면 nullptr — CN-D14).
    static FieldSetterFunction SetterRedirect(const PathCursor& cursor) noexcept {
        return cursor.setter_;
    }

    // 상자가 담은 값의 주소다(setter thunk가 교환으로 가져간다 — 빈 상자는 nullptr).
    static void* BoxValue(DetachedValue& box) noexcept {
        return box.storage_;
    }

    // 상자 값이 원래 놓였던 자리의 위치 깊이다(최상위 필드는 0).
    static uint32 BoxPosition(const DetachedValue& box) noexcept {
        return box.position_;
    }
};

// setter 있는 필드 fieldId(최상위)의 등록된 write다(FieldWriteOperation — Docs/Design/
// ChangeNotification.ko.md CN-D14): 한 단계 경로의 Write를 상자 경유로 setter에 넣는다. 검증·실패는
// 경로 쓰기와 같다(ReadOnly는 막지 않는다).
Result<void> WriteFieldThroughSetter(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle object, Guid fieldId, const FieldValue& value,
                                     FieldSetterFunction setter) noexcept;

} // namespace rocks::detail
