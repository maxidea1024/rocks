#pragma once

#include <Object/ReferenceLayout.h>
#include <Core/Assert.h>
#include <Core/Result.h>
#include <Object/Object.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {

class ObjectRegistry;
class ConstructionContext;

namespace detail {
ROCKS_OBJECTRUNTIME_API Result<void> RetainRoot(ObjectRegistry*, ObjectHandle) noexcept;
ROCKS_OBJECTRUNTIME_API void ReleaseRoot(ObjectRegistry*, ObjectHandle) noexcept;
ROCKS_OBJECTRUNTIME_API Result<void*> AccessBorrow(ObjectRegistry*, ObjectHandle,
                                                   const void*) noexcept;
// ObjectCast의 본문이다(설명은 Object/Interface.h).
ROCKS_OBJECTRUNTIME_API Result<void*> AccessBorrowInterface(ObjectRegistry*, ObjectHandle,
                                                            const void* nativeType,
                                                            TypeId interfaceType) noexcept;
ROCKS_OBJECTRUNTIME_API Result<ObjectLifecycle> InspectBorrow(ObjectRegistry*,
                                                              ObjectHandle) noexcept;
ROCKS_OBJECTRUNTIME_API void ReleaseBorrow(ObjectRegistry*, ObjectHandle) noexcept;
// objects가 null인 칸은 빌리지 않은 것이다.
ROCKS_OBJECTRUNTIME_API void ReleaseBorrows(ObjectRegistry*, const ObjectHandle* handles,
                                            Object* const* objects, uint32 count) noexcept;
ROCKS_OBJECTRUNTIME_API void ReleaseBackend(ObjectRegistry*, ObjectHandle) noexcept;
ROCKS_OBJECTRUNTIME_API void ReleaseEncodePin(ObjectRegistry*, ObjectHandle) noexcept;
class PathCursor;
} // namespace detail

template <class T>
class Borrow;

// Borrow가 가리키는 객체를 interface 포인터로 본다(정의·설명은 Object/Interface.h).
template <class I, class T>
Result<I*> ObjectCast(const Borrow<T>& borrow) noexcept;

// GC의 외부 루트. 포인터 접근권과 구분하며 실제 접근은 Borrow를 사용한다.
// Registry가 모든 RootRef보다 오래 살아야 한다. Reset은 계수만 낮추고 즉시 파괴하지 않는다.
// 서로 다른 래퍼의 Clone/Reset은 다른 스레드에서도 허용한다. 같은 래퍼의 동시 변경은 금지한다.
template <class T = Object>
class RootRef {
public:
    RootRef() noexcept = default;

    RootRef(RootRef&& other) noexcept : registry_(other.registry_), handle_(other.handle_) {
        other.registry_ = nullptr;
        other.handle_ = {};
    }

    RootRef& operator=(RootRef&& other) noexcept {
        if (this != &other) {
            Reset();
            registry_ = other.registry_;
            handle_ = other.handle_;
            other.registry_ = nullptr;
            other.handle_ = {};
        }

        return *this;
    }

    RootRef(const RootRef&) = delete;
    RootRef& operator=(const RootRef&) = delete;

    ~RootRef() {
        Reset();
    }

    // 기존 소유권을 복제한다. DestroyRequested에서도 저장소 보존은 가능하지만 접근은 불가하다.
    // GC/콜백 처리 중에는 Busy, 종료 시작 후에는 ShuttingDown을 반환한다.
    Result<RootRef> Clone() const noexcept {
        auto result = detail::RetainRoot(registry_, handle_);
        if (!result) {
            return Result<RootRef>::Failure(result.Error());
        }

        return Result<RootRef>::Success(RootRef(registry_, handle_));
    }

    void Reset() noexcept {
        if (registry_) {
            detail::ReleaseRoot(registry_, handle_);
            registry_ = nullptr;
            handle_ = {};
        }
    }

    ObjectHandle Handle() const noexcept {
        return handle_;
    }

    // 래퍼가 루트를 보유하는지만 뜻한다. 객체가 논리적으로 Alive라는 뜻은 아니다.
    bool IsValid() const noexcept {
        return registry_ != nullptr;
    }

private:
    friend class ObjectRegistry;
    friend class ConstructionContext;

    RootRef(ObjectRegistry* registry, ObjectHandle handle) noexcept
        : registry_(registry), handle_(handle) {
    }

    ObjectRegistry* registry_ = nullptr;
    ObjectHandle handle_;
};

// 소유 스레드에서만 역참조할 수 있는 임시 접근권이다. 활성 Borrow는 전체 GC를 막는다.
// Get의 포인터를 Borrow 밖으로 유출하거나 다른 스레드에 전달하지 않는다.
// Reset만 다른 스레드에서도 가능하며, Registry는 모든 Borrow보다 오래 살아야 한다.
// 래퍼 소유권을 안전하게 이관한 뒤 반환한다. 같은 래퍼의 Get/이동/Reset을 동시에 호출하지 않는다.
template <class T = Object>
class Borrow {
public:
    Borrow() noexcept = default;

    Borrow(Borrow&& other) noexcept : registry_(other.registry_), handle_(other.handle_) {
        other.registry_ = nullptr;
        other.handle_ = {};
    }

    Borrow& operator=(Borrow&& other) noexcept {
        if (this != &other) {
            Reset();
            registry_ = other.registry_;
            handle_ = other.handle_;
            other.registry_ = nullptr;
            other.handle_ = {};
        }

        return *this;
    }

    Borrow(const Borrow&) = delete;
    Borrow& operator=(const Borrow&) = delete;

    ~Borrow() {
        Reset();
    }

    // 매 호출에서 타입·스레드·논리 생존 상태를 확인한다. 파괴 요청 후에는 접근 실패한다.
    // 실제 객체가 T이거나 T의 파생이면 성공한다(예: Borrow<Actor>로 SpinningActor 접근). 다른
    // 타입은 TypeMismatch다. 명시 scope가 있으면 다른 World의 Borrow를 거부한다. scope가 없을 때는
    // 호출자의 World를 판별할 수 없으며, requireLifecycleScope는 이 Get 호출에 scope를 요구하지
    // 않는다. 이미 꺼낸 포인터는 이 Borrow가 살아 있는 동안 Object의 수명 상태 조회와 멱등
    // Destroy에만 사용할 수 있다. 다른 객체 접근과 Borrow 종료 뒤의 포인터 사용은 금지다.
    Result<T*> Get() const noexcept {
        auto result = detail::AccessBorrow(registry_, handle_, NativeTypeKey<T>());
        if (!result) {
            return Result<T*>::Failure(result.Error());
        }

        // Registry는 Object 하위 객체 주소를 준다. T가 Object의 파생이므로 static_cast가 기반 하위
        // 객체 위치 보정을 정확히 한다(다형 파생 + 비다형 Object 배치 포함).
        return Result<T*>::Success(static_cast<T*>(static_cast<Object*>(result.Value())));
    }

    // 파괴 요청 후에도 이미 보유한 Borrow로 상태만 조회한다. 스레드·슬롯을 확인하고 명시된
    // scope가 있으면 그 문맥도 검사한다. scope가 없으면 기본 Registry 문맥을 쓰지만 호출자의
    // World는 식별할 수 없고, 엄격 모드에서는 실패한다. 새 포인터를 제공하지 않으며 같은 래퍼의
    // 동시 변경은 금지다.
    Result<ObjectLifecycle> InspectLifecycle() const noexcept {
        return detail::InspectBorrow(registry_, handle_);
    }

    void Reset() noexcept {
        if (registry_) {
            detail::ReleaseBorrow(registry_, handle_);
            registry_ = nullptr;
            handle_ = {};
        }
    }

private:
    friend class ObjectRegistry;
    template <class I, class U>
    friend Result<I*> ObjectCast(const Borrow<U>& borrow) noexcept;

    Borrow(ObjectRegistry* registry, ObjectHandle handle) noexcept
        : registry_(registry), handle_(handle) {
    }

    ObjectRegistry* registry_ = nullptr;
    ObjectHandle handle_;
};

// 객체 여럿을 함께 빌린 접근권이다. ObjectRegistry::ResolveMany가 채운다. 하나하나는 Borrow와 같다:
// 빌린 동안 GC가 돌지 않고, 객체의 저장소가 남으며, Registry가 이것보다 오래 산다. 다른 점은 주소를
// 미리 얻는 것이다. 그래서 At은 생존을 다시 묻지 않는다. 빌린 동안 그 객체의 파괴를 요청하면 그
// 뒤로는 그 주소를 쓰지 않는다. 소유 스레드에서만 쓴다. 다만 빌린 스레드가 작업을 나눠 주고 그 끝을
// 기다리는 동안에는, 받은 스레드가 At의 주소로 읽어도 된다. 읽으면서 객체가 자기 cache를 채우는
// 것(SceneComponent의 월드 행렬)은 그동안 그 객체를 만지는 스레드가 하나일 때만 읽는다.
//
// 사용 예:
//   BorrowBatch<Actor> actors;
//   if (registry.ResolveMany(access, handles, actors)) {
//       for (uint32 index = 0; index < actors.Size(); ++index) {
//           if (Actor* actor = actors.At(index)) { ... } // 없어졌거나 타입이 다르면 null이다
//       }
//   }
template <class T = Object>
class BorrowBatch {
public:
    // 한 번에 빌릴 수 있는 수다. 이만큼은 잠금을 놓지 않는다.
    static constexpr uint32 MaxCount = 64;

    BorrowBatch() noexcept = default;
    BorrowBatch(const BorrowBatch&) = delete;
    BorrowBatch& operator=(const BorrowBatch&) = delete;

    ~BorrowBatch() {
        Reset();
    }

    // 부탁한 handle의 수다. 빌리지 못한 칸도 센다.
    uint32 Size() const noexcept {
        return count_;
    }

    // index째 handle의 객체다. 빌리지 못했으면 null이다. index는 Size보다 작아야 한다.
    T* At(uint32 index) const noexcept {
        ROCKS_ASSERT(index < count_);
        return static_cast<T*>(objects_[index]);
    }

    // 모두 돌려준다.
    void Reset() noexcept {
        if (count_ != 0) {
            detail::ReleaseBorrows(registry_, handles_, objects_, count_);
            count_ = 0;
        }
    }

private:
    friend class ObjectRegistry;

    ObjectRegistry* registry_ = nullptr;
    uint32 count_ = 0;
    // 앞의 count_개만 값이 있다.
    ObjectHandle handles_[MaxCount];
    Object* objects_[MaxCount];
};

// 객체 안에 직접 포함하는 강한 GC 간선이다. 자체적으로 루트가 되지는 않는다.
// Registry/ConstructionContext의 SetReference로만 변경하고 소유자의 Trace에서 방문한다.
// 복사·이동으로 소유자 검증을 우회하지 못하게 한다. owner 밖 버퍼(Array 원소)에는 둘 수 없다 —
// 참조 목록은 ObjectRefArray, 참조 struct 목록은 Registry가 관리하는 StructRefArray(원소마다 고정
// 블록, 원소 안 참조는 SetElementReference로 쓴다)다. 대상은 T 또는 T의 파생 타입 객체이거나
// null이다.
template <class T = Object>
class ObjectRef {
public:
    ObjectRef() noexcept = default;
    ObjectRef(const ObjectRef&) = delete;
    ObjectRef& operator=(const ObjectRef&) = delete;
    ObjectRef(ObjectRef&&) = delete;
    ObjectRef& operator=(ObjectRef&&) = delete;

    ObjectHandle Handle() const noexcept {
        return handle_;
    }

    // 참조 위치 표(M3 — Object/ReferenceLayout.h)에 이 필드의 handle 칸을 알린다. 생성 코드의
    // 참조 위치 함수가 부른다.
    void ReportLayout(detail::ReferenceLayoutBuilder& layout) const noexcept {
        layout.Single(&handle_);
    }

private:
    friend class ObjectRegistry;
    friend class ConstructionContext;
    // 대입 묶음이 더한 게시 전 StructRefArray 원소 블록에 대상을 직접 쓴다(리플렉션 B9i5 —
    // PathCursor::WriteAddedReference).
    friend class detail::PathCursor;
    ObjectHandle handle_;
};

// Registry 포인터를 보관하지 않는 약한 값 참조다. 대상의 수명을 연장하지 않는다.
// 살아 있는 Registry와 문맥을 명시해 TryPin하며, 폐기·재사용된 핸들은 거부한다.
template <class T = Object>
class WeakObjectRef {
public:
    WeakObjectRef() noexcept = default;

    explicit WeakObjectRef(ObjectHandle handle) noexcept : handle_(handle) {
    }

    Result<RootRef<T>> TryPin(ObjectRegistry&, const ObjectAccessContext&) const noexcept;

    ObjectHandle Handle() const noexcept {
        return handle_;
    }

private:
    ObjectHandle handle_;
};

// 비동기 백엔드 사용이 끝날 때까지 해당 객체 저장소의 회수만 지연한다.
// GC 루트나 객체/자식 접근권은 아니다. 현재 실제 GPU/IO 작업과 연결되지는 않는다.
// Reset은 다른 스레드에서도 가능하다. Registry는 모든 lease 반환까지 유지해야 한다.
// 래퍼 소유권을 안전하게 이관한 뒤 반환한다. 같은 래퍼의 이동/Reset을 동시에 호출하지 않는다.
class BackendLease {
public:
    BackendLease() noexcept = default;

    BackendLease(BackendLease&& other) noexcept
        : registry_(other.registry_), handle_(other.handle_) {
        other.registry_ = nullptr;
    }

    BackendLease& operator=(BackendLease&& other) noexcept {
        if (this != &other) {
            Reset();
            registry_ = other.registry_;
            handle_ = other.handle_;
            other.registry_ = nullptr;
        }

        return *this;
    }

    BackendLease(const BackendLease&) = delete;
    BackendLease& operator=(const BackendLease&) = delete;

    ~BackendLease() {
        Reset();
    }

    void Reset() noexcept {
        if (registry_) {
            detail::ReleaseBackend(registry_, handle_);
            registry_ = nullptr;
            handle_ = {};
        }
    }

private:
    friend class ObjectRegistry;

    BackendLease(ObjectRegistry* registry, ObjectHandle handle) noexcept
        : registry_(registry), handle_(handle) {
    }

    ObjectRegistry* registry_ = nullptr;
    ObjectHandle handle_;
};

// encode(필드 값을 Archive에 쓰기) 동안 owner의 Registry 컨테이너·참조 변경과 필드 쓰기를 막는
// 고정이다(ObjectRegistry::PinForEncode). String·Soft 경로·Array 원소·컨테이너 원소는 owner 밖
// 버퍼에 있으므로, encode 도중 allocator 콜백이 그 owner를 바꾸면 순회하던 버퍼가 해제된다. 고정된
// owner의
// AddReference·InsertReferenceAt·SetReferenceAt·RemoveReference·RemoveReferenceAt·ClearReferences·
// SetReference·AddElement·InsertElementAt·RemoveElementAt·ClearElements·SetElementReference와
// 등록된 필드 쓰기(ResolveForWrite를 쓰는 생성 WriteGeneratedField·FieldWriteOperation)와 경로
// 쓰기(Object/PropertyPath.h — 경로 연산은 직접 할당하는 동안 이 고정을 스스로 쥔다)는 Busy다(저장
// 중 콜백이 Registry를 바꾸지 않는다는 1차 계약을 어긴 경우를 메모리 오류 대신 오류로 만든다). 호출
// 오류(owner 밖 컨테이너 등의 InvalidArgument)가 고정 Busy보다 먼저다. 고정은 slot별 계수라 여러
// encode가 겹쳐도 되고, ObjectStats::encodePins·진단 레코드에 보인다. 고정 중에는 그 객체 저장소를
// 회수하지 않고 남은 고정은 Shutdown을 Busy로 남긴다. Registry는 모든 EncodePin보다 오래 살아야
// 하며, 같은 래퍼의 이동/Reset을 동시에 호출하지 않는다.
//
// 사용 예(encode thunk를 부르는 쪽):
//   auto pin = registry.PinForEncode(access, owner);
//   if (!pin) {
//       return Result<void>::Failure(pin.Error());
//   }
//
//   // owner의 필드를 encode한다. 범위를 벗어나면 고정이 풀린다.
class EncodePin {
public:
    EncodePin() noexcept = default;

    EncodePin(EncodePin&& other) noexcept : registry_(other.registry_), handle_(other.handle_) {
        other.registry_ = nullptr;
        other.handle_ = {};
    }

    EncodePin& operator=(EncodePin&& other) noexcept {
        if (this != &other) {
            Reset();
            registry_ = other.registry_;
            handle_ = other.handle_;
            other.registry_ = nullptr;
            other.handle_ = {};
        }

        return *this;
    }

    EncodePin(const EncodePin&) = delete;
    EncodePin& operator=(const EncodePin&) = delete;

    ~EncodePin() {
        Reset();
    }

    // 고정을 푼다. 이미 풀렸으면 아무것도 하지 않는다.
    void Reset() noexcept {
        if (registry_) {
            detail::ReleaseEncodePin(registry_, handle_);
            registry_ = nullptr;
            handle_ = {};
        }
    }

    // 래퍼가 고정을 보유하는지다.
    bool IsValid() const noexcept {
        return registry_ != nullptr;
    }

private:
    friend class ObjectRegistry;

    EncodePin(ObjectRegistry* registry, ObjectHandle handle) noexcept
        : registry_(registry), handle_(handle) {
    }

    ObjectRegistry* registry_ = nullptr;
    ObjectHandle handle_;
};

} // namespace rocks
