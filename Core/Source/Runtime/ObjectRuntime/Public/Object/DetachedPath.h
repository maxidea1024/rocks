#pragma once

#include <Core/Optional.h>
#include <Object/PropertyPath.h>

// 분리된 값과 경로 연산 Detach·Attach다(리플렉션 B9i3c0 — Docs/Design/ReflectionExtensions.ko.md
// 10.2절). 대입 묶음(B9i3c)의 값 부분 트리 준비 단위가 쓴다: Prepare에서 지금 값을 상자로 깊게
// 복사하고(PathDetach) 상자 위에서 경로 연산으로 고친 뒤(PathTarget::Value(box)), 게시 때 상자
// 내용을 원래 자리와 무할당으로 맞바꾼다(PathPrepareAttach → PreparedAttach::Publish). 옛 값은
// 상자가 받고 상자를 비우거나 소멸할 때(게시 구간을 나온 뒤) 반환한다. UE 대응은
// FProperty::CopyCompleteValue(UE 5.8 CoreUObject/Public/UObject/UnrealType.h:1027)로 만든 사본을
// 편집 뒤 되돌려 놓는 방식이다.
namespace rocks {

class ObjectBatchPublish;

namespace detail {

class PathCursor;
struct PathRunner;

// 상자 안 값(C++ 멤버 형식)에서 경로를 시작하는 생성 함수다(PathMember<Target, Member> — Detach가
// 멤버 형식으로 채운다).
using DetachedPathFunction = Result<void> (*)(PathCursor& cursor, void* value) noexcept;

// 상자 안 값(C++ 멤버 형식)을 필드 payload로 채우는 생성 함수다(DecodeDetachedValue<Member>).
using DetachedDecodeFunction = Result<void> (*)(ConstructionContext& construction, void* value,
                                                const FieldView& field,
                                                FieldDecodeContext& context) noexcept;

// 상자를 통째로 채우는 함수다(DecodeDetached가 부른다). 분리 끝 지점이 상자와 함께 채운다: 컨테이너
// 멤버는 생성 함수, 객체 밖 필드와 형식 지움 멤버는 그 함수표(decodeValue — 함수표 자신을 인자로
// 받으므로 표를 쥔다)다. 둘 다 비면 그 값은 통째로 채우지 못한다(단일 값·struct·bitfield).
struct DetachedDecode {
    DetachedDecodeFunction function = nullptr;
    const RuntimeExternalFieldOps* external = nullptr;
};

} // namespace detail

// 필드·멤버 값 하나를 담는 상자다(PathDetach가 채운다). 값은 생성자의 allocator로 만든 저장소에
// 있고, 그 필드의 스키마(값을 분리한 타입의 lease를 복제해 쥔다)와 바깥에서 누적한 유효 플래그를
// 함께 담는다. 복사·이동 금지(PreparedAttach가 주소를 쥔다). 소유 스레드 전용이다.
//
// 사용 예:
//   DetachedValue box(allocator);
//   if (auto detached = PathDetach(registry, access, mesh, path.View(), box); !detached) {
//       return detached;
//   }
//
//   auto count = PathCount(registry, access, PathTarget::Value(box), path.View());
// 상자가 할당 없이 담는 값의 최대 크기·정렬이다(DetachedValue 안 인라인 저장소 — 단일 값·String·
// 작은 struct는 상자를 만들 때 할당하지 않는다. setter 경유 쓰기가 쓰기마다 상자를 만든다 —
// Docs/Design/ChangeNotification.ko.md CN-D14).
inline constexpr usize DetachedInlineBytes = 64;
inline constexpr usize DetachedInlineAlignment = 16;

class ROCKS_OBJECTRUNTIME_API DetachedValue {
public:
    explicit DetachedValue(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    ~DetachedValue() {
        Reset();
    }

    DetachedValue(const DetachedValue&) = delete;
    DetachedValue& operator=(const DetachedValue&) = delete;
    DetachedValue(DetachedValue&&) = delete;
    DetachedValue& operator=(DetachedValue&&) = delete;

    bool IsEmpty() const noexcept {
        return storage_ == nullptr;
    }

    // 담은 필드의 ID다(빈 상자는 0 Guid). 상자에서 시작하는 경로의 첫 단계가 이 ID다.
    Guid FieldId() const noexcept;

    // 담은 필드의 스키마다(빈 상자는 nullptr). 상자가 쥔 lease 수명 동안 유효하다.
    const FieldSchema* Field() const noexcept {
        return field_;
    }

    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    // 담은 값의 저장소다(빈 상자는 nullptr). 값 형식을 아는 호출자가 그 형식으로 직접 읽고 고칠 때
    // 쓴다(ScriptRuntime의 Sparks struct 상자 멤버 변환 — Docs/Design/ScriptRuntime 12절
    // EI2f8e3e2). 다음 분리·Reset까지 유효하다.
    //
    // 사용 예:
    //   auto* numbers = static_cast<detail::ErasedArray*>(box.Value());
    void* Value() noexcept {
        return storage_;
    }

    const void* Value() const noexcept {
        return storage_;
    }

    // 값을 소멸하고 저장소와 lease를 반환한다(빈 상자는 무동작). 해제 콜백은 이 안에서 돈다 — 묶음
    // 게시 구간 밖에서 부른다. 해제 콜백이 같은 상자에 다시 분리하면 계약 위반이다(인라인 저장소의
    // 값이 아직 소멸 중이다).
    void Reset() noexcept;

    // 담은 값을 그 형식의 기본값(T(Allocator&) 또는 T() — 상자의 allocator)으로 바꾼다(리플렉션
    // B9i3c1 — 텍스트 `s={}`). 옛 값은 이 안에서 소멸·반환하므로 게시 구간 밖에서 부른다. 할당하지
    // 않고 실패하지 않는다. 빈 상자는 Fatal이다(계약 위반).
    //
    // 사용 예:
    //   if (!box.IsEmpty()) {
    //       if (auto reset = box.ResetToDefault(); !reset) { return reset; }
    //   }
    // 새 기본 값을 따로 만든 뒤 맞바꾼다(런타임 struct 생성의 할당 실패는 OutOfMemory — 상자는
    // 그대로다).
    [[nodiscard]] Result<void> ResetToDefault() noexcept;

    // 이 상자 위의 경로 쓰기가 ReadOnly를 막지 않는지다. staged 객체(또는 그 상자)에서 분리한
    // 상자(staged 객체 대상의 ReadOnly 허용 — Docs/Design/ReflectionExtensions.ko.md 10.2절)와
    // AcceptReadOnlyWrites를 부른 상자가 참이다. 상자에서 다시 분리한 상자는 이 값을 물려받는다.
    bool AcceptsReadOnlyWrites() const noexcept {
        return acceptsReadOnly_;
    }

    // 이 상자 위의 경로 쓰기가 ReadOnly를 막지 않게 한다(Reset까지). 상자는 사본이므로 대상은
    // 바뀌지 않는다 — 게시(PathPrepareAttach)는 플래그를 보지 않으므로, 호출자가 게시 전에 ReadOnly
    // 자리의 내용이 원래 값과 같은지 확인해야 한다(리플렉션 B9i 대입 묶음은 ReadOnly 자리의 대입을
    // 상자에 적용한 뒤 호출 끝에 지금 값과 대조하고, 다르면 진단 ReadOnly로 게시를 막는다 —
    // Docs/Design/ReflectionExtensions.ko.md 10.2절 "리뷰 반영에서 정한 점"). 빈 상자에도 부를 수
    // 있다(다음 PathDetach가 덮어쓴다).
    //
    // 사용 예:
    //   box.AcceptReadOnlyWrites();
    //   auto written = PathWrite(registry, access, PathTarget::Value(box), path.View(), value);
    void AcceptReadOnlyWrites() noexcept {
        acceptsReadOnly_ = true;
    }

    // 담은 값 트리 안의 struct 검증 hook을 안쪽부터 부른다(Docs/Design/CurveData/README.ko.md 9.1절
    // — RuntimeValueOps::validateTree). 트리에 hook이 없거나 빈 상자면 성공이다. 거부는
    // InvalidArgument다. 할당하지 않는다. PathPrepareAttach가 게시된 객체·staged 객체 자리에 놓기
    // 전에 부르고, 대입 묶음은 진단을 남기려고 게시 전에 먼저 부른다.
    //
    // 사용 예:
    //   if (auto checked = box.ValidateTree(); !checked) {
    //       return checked;   // 상자 안 커브의 키 시간이 정렬되지 않았다 등
    //   }
    Result<void> ValidateTree() const noexcept;

private:
    friend class detail::PathCursor;
    friend struct detail::PathRunner;
    friend class PreparedAttach;
    friend ROCKS_OBJECTRUNTIME_API Result<void> DecodeDetached(ConstructionContext&, DetachedValue&,
                                                               const FieldView&,
                                                               FieldDecodeContext&) noexcept;

    // 값 저장소를 얻는다: DetachedInlineBytes·DetachedInlineAlignment 이하는 인라인 저장소(할당
    // 없음 — 비어 있을 때만 부른다), 그 밖은 allocator다.
    Result<void*> AcquireStorage(usize size, usize alignment) noexcept;
    // AcquireStorage로 얻은 저장소를 돌려준다(인라인이면 아무것도 하지 않는다).
    void ReleaseStorage(void* storage) noexcept;

    Allocator* allocator_;
    void* storage_ = nullptr;
    // 분리·비우기마다 바뀌는 번호다(PreparedAttach가 준비 뒤 상자가 비워지고 다시 분리됐는지 본다 —
    // 인라인 저장소는 다시 분리해도 같은 주소라 주소만으로는 가를 수 없다).
    uint32 generation_ = 0;
    alignas(DetachedInlineAlignment) uint8 inline_[DetachedInlineBytes];
    const RuntimeValueOps* ops_ = nullptr;
    detail::DetachedPathFunction enter_ = nullptr;
    detail::DetachedDecode decode_;
    TypeLease lease_;
    const FieldSchema* field_ = nullptr;
    uint32 effectiveFlags_ = 0;
    bool acceptsReadOnly_ = false;
    // 기록한 값의 되쓰기 상자인지다(Docs/Design/ChangeNotification.ko.md CN-D19 — Attach가 ReadOnly
    // 자리를 막지 않는다. 편집 진입점만 detail::PathRunner::MarkRestore로 켠다).
    bool restore_ = false;
    const EnumSchema* enumeration_ = nullptr;
    const EnumSchema* keyEnumeration_ = nullptr;
    StructView target_{};
    // 상자 값이 원래 놓였던 자리의 위치 깊이(그 값을 감싼 struct 단계 수 — InstancedStruct 깊이 합
    // 판정용, 리플렉션 B9j)다. 상자 위 경로의 위치 깊이는 이 값 + 상자 안 단계 수다.
    uint32 position_ = 0;
};

// PathPrepareAttach가 찾아 둔 게시 자리 하나다: 대상 값의 주소, 그 형식의 무할당 교환, 상자. 게시는
// 한 번이다. 준비와 게시 사이에 대상 객체의 그 값 자리를 바꾸거나(리플렉션 쓰기·Registry 참조
// 변경은 변경 표지가 잡아 BeginBatchPublish가 Busy다 — C++ 직접 쓰기는 호출자 책임) 상자를 비우면
// 계약 위반이다. 같은 묶음의 게시 자리들은 서로 겹치지 않아야 한다(한 자리가 다른 자리를 담으면
// 먼저 게시한 쪽이 뒤 자리의 주소를 무효로 만들 수 있다).
//
// 변경 통지: 구간 안의 게시는 Notify 필드를 알리지 않는다(그 구간의 통지는 Busy다 —
// Docs/Design/ChangeNotification.ko.md CN-D10·CN-D11). 게시한 호출자가 End 뒤에 게시한 최상위
// 필드를 ObjectRegistry::NotifyIfTarget으로 알린다(여러 자리면 NotifyGroup으로 한 번씩 — 경로
// 진입점과 ReflectionText 대입 묶음이 그렇게 한다). 알리지 않으면 구독자는 그 변경을 놓친다.
class ROCKS_OBJECTRUNTIME_API PreparedAttach {
public:
    PreparedAttach() noexcept = default;
    PreparedAttach(const PreparedAttach&) = delete;
    PreparedAttach& operator=(const PreparedAttach&) = delete;
    // 객체 밖 자리(host prepareStore)는 소멸 때 준비에 남은 것을 거둔다(discardStore — 넣지 않은
    // 준비 또는 확정 뒤 옛 host 값, 옛 값 사본도 반환한다).
    ~PreparedAttach();

    bool IsReady() const noexcept {
        return location_ != nullptr || externalPending_;
    }

    // 게시된 객체의 자리를 batch(같은 owner의 열린 묶음 게시 구간) 안에서 상자와 맞바꾼다. 할당·
    // 반환·콜백이 없고 실패하지 않는다. 준비되지 않았거나 게시된 객체 자리가 아니거나 다른 owner의
    // 구간·닫힌 구간·비운 상자면 Fatal이다(계약 위반). 게시 뒤 옛 값은 상자에 있고 구간을 닫은 뒤
    // 상자를 비워 반환한다. owner의 변경 표지는 구간 End가 올린다.
    //
    // 사용 예:
    //   auto batch = registry.BeginBatchPublish(access, mesh, stamp, {}, {});
    //   if (!batch) {
    //       return Result<void>::Failure(batch.Error());
    //   }
    //
    //   prepared.Publish(batch.Value());
    //   batch.Value().End();
    //   box.Reset();   // 옛 값 반환
    void Publish(ObjectBatchPublish& batch) noexcept;

    // staged 객체·분리된 값의 자리를 상자와 맞바꾼다(묶음 게시 구간이 없다). 준비되지 않았으면
    // InvalidArgument, staged 자리인데 트랜잭션이 끝났거나 오류로 고정됐으면 그 판정
    // (ConstructionContext::CheckOpen)이고, 그때 아무것도 바꾸지 않는다. 게시된 객체 자리는
    // Fatal이다 (묶음 게시 구간이 필요하다).
    Result<void> Publish() noexcept;

private:
    friend class detail::PathCursor;

    void* location_ = nullptr;
    void (*swap_)(void*, void*) noexcept = nullptr;
    usize bytes_ = 0;
    DetachedValue* box_ = nullptr;
    void* boxStorage_ = nullptr;
    // 준비할 때 상자의 분리 번호다(DetachedValue::generation_).
    uint32 boxGeneration_ = 0;
    ObjectHandle owner_{};
    PathTarget::Kind kind_ = PathTarget::Kind::Object;
    ConstructionContext* transaction_ = nullptr;
    // StructRefArray 원소 안 자리면 그 원소 위치다(게시 구간의 위치 검사).
    detail::StructElementLocation element_{};
    bool inElement_ = false;
    // 객체 밖 최상위 필드의 자리다(Docs/Design/ExternalFieldStorage.ko.md XF-D13 — location_ 대신):
    // host 연산, 상자 값의 준비, 준비 때 읽은 지금 값의 사본(게시 때 상자와 맞바꿔 옛 값을 상자에
    // 남긴다 — 객체 안 자리의 교환과 같은 결과). 사본 저장소는 상자 allocator로 얻었다.
    const RuntimeExternalFieldOps* external_ = nullptr;
    PreparedExternalStore externalPrepared_{};
    void* externalPrevious_ = nullptr;
    Allocator* externalAllocator_ = nullptr;
    // 준비를 아직 넣지도 버리지도 않았는지다(게시가 끈다).
    bool externalPending_ = false;
};

// PathPrepareReference가 찾아 둔 단일 강한 참조 위치 하나다(리플렉션 B9i3c2 — 대입 묶음의 간선
// 변경 단위): ObjectRef 자리의 주소, 그 C++ 대상 타입, 찾을 때의 지금 대상(옛 대상), StructRefArray
// 원소 안이면 그 원소 위치. 게시는 묶음 게시 구간 안에서 한 번이다. 준비와 게시 사이에 대상 객체의
// 그 자리를 바꾸면 계약 위반이다(리플렉션 쓰기·Registry 참조 변경은 변경 표지가 잡아
// BeginBatchPublish가 Busy다).
//
// 사용 예:
//   PreparedReference prepared;
//   auto located = PathPrepareReference(registry, access, mesh, path.View(), value, prepared);
//   const BatchTargetCheck targets[] = {{value.reference, prepared.TargetType()}};
//   const BatchEdgeChange edges[] = {{prepared.Previous(), value.reference}};
//   auto batch = registry.BeginBatchPublish(access, mesh, stamp, targets, edges);
//   ...
//   prepared.Publish(batch.Value(), value.reference);
class ROCKS_OBJECTRUNTIME_API PreparedReference {
public:
    PreparedReference() noexcept = default;
    PreparedReference(const PreparedReference&) = delete;
    PreparedReference& operator=(const PreparedReference&) = delete;

    bool IsReady() const noexcept {
        return location_ != nullptr;
    }

    // 찾을 때 그 자리가 가리키던 대상이다(null 가능 — 간선 변경의 removed).
    ObjectHandle Previous() const noexcept {
        return previous_;
    }

    // 자리의 C++ 대상 타입(NativeTypeKey<T>)이다 — BatchTargetCheck의 기대 타입.
    const void* TargetType() const noexcept {
        return nativeType_;
    }

    // batch(같은 owner의 열린 묶음 게시 구간) 안에서 자리를 target으로 바꾼다(null이면 비운다).
    // target은 BeginBatchPublish에서 TargetType()으로 재확인한 생존 대상이어야 하고, 간선 변경
    // {Previous(), target}을 선언했어야 한다. 할당·실패가 없다. 준비되지 않았거나 다른 owner의
    // 구간·닫힌 구간이면 Fatal이다(계약 위반).
    void Publish(ObjectBatchPublish& batch, ObjectHandle target) noexcept;

private:
    friend class detail::PathCursor;

    using PublishFunction = void (*)(ObjectBatchPublish&, void*, ObjectHandle,
                                     const detail::StructElementLocation*) noexcept;

    // 자리 형식마다의 게시 함수다(정의는 Object/ObjectBatchPublish.h).
    template <class T>
    static void PublishAt(ObjectBatchPublish& batch, void* field, ObjectHandle target,
                          const detail::StructElementLocation* element) noexcept;

    void* location_ = nullptr;
    PublishFunction publish_ = nullptr;
    const void* nativeType_ = nullptr;
    ObjectHandle previous_{};
    ObjectHandle owner_{};
    detail::StructElementLocation element_{};
    bool inElement_ = false;
};

// path의 끝(필드·멤버 하나 — 원소·항목 선택자 없음)의 값을 box에 깊게 복사한다(box의 allocator).
// 읽기 연산이다: 게시된 객체는 읽기 Borrow(변경 표지를 올리지 않는다) + encode 고정 아래 복사하고
// 상자를 채우기 전에 owner를 다시 확인한다(복사의 할당 콜백이 원본을 바꾸려 하면 Busy). 실패하면
// 원본과 box 모두 그대로다.
//
// 오류: box가 비어 있지 않으면 InvalidArgument, 끝 단계에 선택자가 있으면
// InvalidArgument(IndexNotAllowed), 깊은 복사·무할당 교환을 할 수 없는 값(강한 참조·Registry
// 컨테이너·복사 의미가 없는 NATIVE 멤버를 담은 값)은 Unsupported(NotCopyable), 경로 thunk가 없으면
// Unsupported(NoPathAccess), lease 복제·할당 실패는 그 오류다. 그 밖의 순서는 PathRead와 같다.
//
// 사용 예:
//   DetachedValue box(registry.ObjectAllocator());
//   auto detached = PathDetach(registry, access, mesh, slotsPath.View(), box);
ROCKS_OBJECTRUNTIME_API Result<void>
PathDetach(ObjectRegistry& registry, const ObjectAccessContext& access, const PathTarget& target,
           PropertyPath path, DetachedValue& box, PropertyPathFailure* failure = nullptr) noexcept;

// box에 담긴 컨테이너 값(배열·정적 배열·Map·Set·InstancedStruct·PropertyBag)을 field의 저장 값으로
// 통째로 바꾼다(Docs/Design/WholeValueRevert.ko.md 3.5절). 읽기 2단계만 한다: 부르는 쪽이 같은
// payload를 같은 기록으로 먼저 검증하고(함수표의 decode — 값 없이), 그 위치의 FieldScope 사슬을
// context에 열어 둔다. construction은 상자의 Registry에서 연 트랜잭션이다(객체를 만들지 않는다 —
// 값을 채운 뒤 게시 전에 닫는다). struct 검증 hook은 context가 정한다(끄고 ValidateTree로 한 번에
// 보는 것이 보통이다).
//
// 정적 배열·InstancedStruct·PropertyBag은 지금 값 위에 덧쓰므로, payload에 없는 멤버를 기본값으로
// 두려면 먼저 box.ResetToDefault()를 부른다. 배열·Map·Set은 비우고 채운다. 실패하면 상자 값은
// 정해지지 않는다(원래 자리는 그대로다).
//
// 객체 밖 필드에서 분리한 상자는 어떤 종류든 그 함수표로 읽는다.
//
// 오류: 빈 상자 InvalidArgument, 컨테이너가 아닌 값(단일 값·struct·bitfield)과 상자에서 그 값
// 자신을 다시 분리한 형식 지움 값 Unsupported, 그 밖은 codec의 오류와 할당 실패다.
//
// 사용 예:
//   ConstructionContext construction(registry, access);
//   auto decoded = DecodeDetached(construction, box, FieldView{id, wire, payload}, context);
ROCKS_OBJECTRUNTIME_API Result<void> DecodeDetached(ConstructionContext& construction,
                                                    DetachedValue& box, const FieldView& field,
                                                    FieldDecodeContext& context) noexcept;

// path의 끝(필드·멤버 하나)을 box와 맞바꿀 자리를 찾아 out에 둔다(값은 아직 바꾸지 않는다).
// 게시된 객체는 읽기 Borrow로 찾으므로 변경 표지를 올리지 않는다 — 대입 묶음은 표지를 읽은 뒤
// 준비하고 BeginBatchPublish 구간 안에서 out.Publish(batch)로 게시한다. staged 객체·분리된 값은
// out.Publish()로 게시한다.
//
// 오류: box가 비었으면 InvalidArgument, 끝 단계에 선택자가 있으면 InvalidArgument(IndexNotAllowed),
// box의 필드가 끝 필드와 다르면(다른 스키마 레코드·다른 C++ 형식) TypeMismatch(StaticTypeMismatch),
// 유효 플래그가 ReadOnly면 Unsupported(ReadOnly — staged 객체는 막지 않는다), 교환할 수 없는 값은
// Unsupported(NotCopyable), box가 target 자신이면 InvalidArgument. 그 밖의 순서는 PathWrite와
// 같다(값 검증은 없다 — 상자 안의 값은 경로 연산이 검증하며 넣었다). 객체·struct 값 자리에 놓는
// 상자의 struct 검증 hook은 validateHooks가 참일 때 부른다(거짓은 게시하지 않을 중간 값 —
// TextCodecOptions::validateStructHooks).
//
// 사용 예(게시된 객체):
//   PreparedAttach prepared;
//   auto located = PathPrepareAttach(registry, access, mesh, slotsPath.View(), box, prepared);
//   ...
//   prepared.Publish(batch.Value());
ROCKS_OBJECTRUNTIME_API Result<void> PathPrepareAttach(ObjectRegistry& registry,
                                                       const ObjectAccessContext& access,
                                                       const PathTarget& target, PropertyPath path,
                                                       DetachedValue& box, PreparedAttach& out,
                                                       PropertyPathFailure* failure = nullptr,
                                                       bool validateHooks = true) noexcept;

// path의 끝(단일 강한 참조 위치 — ObjectRef 필드, 인라인 struct·StructRefArray 원소의 ObjectRef
// 멤버, 정적 배열의 ObjectRef 원소)을 value(ObjectReference)로 바꿀 자리를 찾아 out에 둔다(리플렉션
// B9i3c2). 값은 바꾸지 않는다: PathWrite와 같은 해석·검증(ReadOnly·기대 타입·대상 생존 — staged
// 객체는 ReadOnly를 막지 않는다)을 하되 읽기 Borrow로 찾으므로 변경 표지를 올리지 않는다. 게시된
// 객체는 BeginBatchPublish 구간 안에서 out.Publish(batch, value.reference)로 게시한다. staged
// 객체에서는 검증과 옛 대상 읽기만 쓴다(게시는 PathWrite — 트랜잭션의 staged 간선).
//
// 오류: 시작 위치가 분리된 값이면 Unsupported(NoPathAccess), 끝이 단일 강한 참조 위치가 아니면
// (ObjectRefArray·ObjectRefMap 원소 포함) InvalidArgument(InvalidValue), value가 ObjectReference가
// 아니면 TypeMismatch. 그 밖의 순서는 PathWrite와 같다.
ROCKS_OBJECTRUNTIME_API Result<void>
PathPrepareReference(ObjectRegistry& registry, const ObjectAccessContext& access,
                     const PathTarget& target, PropertyPath path, const FieldValue& value,
                     PreparedReference& out, PropertyPathFailure* failure = nullptr) noexcept;

// box(PathDetach로 게시된 객체 object의 최상위 필드 하나를 분리해 고친 상자)를 그 필드의 생성
// setter로 넣는다(Docs/Design/ChangeNotification.ko.md CN-D14 — 대입 묶음·클래스 기본값
// 되돌리기처럼 여러 연산을 상자 하나에 모은 뒤 setter를 한 번 부를 때). 상자는 지금 object 타입
// 레코드의 그 필드 스키마에서 분리한 것이어야 한다(스키마 포인터 대조 — 상자가 레코드 lease를
// 쥐므로 다른 revision·별칭 스키마는 다른 포인터다, setter thunk의 C++ 형식이 그 스키마 함수표의
// 것과 같다). 순서: validateHooks면 상자 값 트리의 검증 hook(거부는 InvalidArgument — failure 사유
// StructValidation, 대입 묶음처럼 미리 검증한 호출자는 false) → expectedStamp가 있으면 객체의 변경
// 표지(ObjectRegistry::MutationStamp)가 그 값인지(아니면 Busy — 분리 뒤의 변경을 덮지 않는다) →
// 쓰기 Borrow(encode 고정 중 Busy, 변경 표지 올림) 아래 호출자의 접근 문맥을 실행 scope로 두고
// setter(상자 값을 교환으로 가져간다 — 상자에는 옛 값이 남는다. 같은 값이면 아무것도 바꾸지 않아
// 상자에 새 값이 남는다). 통지는 setter가 내고, 통지 묶음이 쓰기 Borrow를 놓은 뒤 낸다.
// setter·표지·Borrow의 실패는 failure에 단계 0(사유 None)으로 남는다.
//
// 오류: 빈 상자·object 타입의 최상위 필드가 아닌 상자 InvalidArgument, 그 필드에 setter가 없으면
// Unsupported, 접근·수명(AcquireType·ResolveForWrite의 오류), 표지 불일치 Busy, setter의 오류.
//
// 사용 예(같은 setter 필드에 연산 둘):
//   auto stamp = registry.MutationStamp(access, object);
//   DetachedValue box(registry.ObjectAllocator());
//   PathDetach(registry, access, object, stylePath, box);
//   box.AcceptReadOnlyWrites();
//   PathWrite(registry, access, PathTarget::Value(box), styleSizePath, size);
//   PathWrite(registry, access, PathTarget::Value(box), styleFontPath, font);
//   auto committed = PathCommitThroughSetter(registry, access, object, box, stamp.Value());
ROCKS_OBJECTRUNTIME_API Result<void>
PathCommitThroughSetter(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle object, DetachedValue& box,
                        Optional<uint64> expectedStamp = {}, PropertyPathFailure* failure = nullptr,
                        bool validateHooks = true) noexcept;

} // namespace rocks
