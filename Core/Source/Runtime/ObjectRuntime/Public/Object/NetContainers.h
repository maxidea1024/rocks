#pragma once

#include <Base/TypeTraits.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Object/NetApplyContext.h>
#include <Object/NetContainersForward.h>
#include <Object/ObjectHandle.h>
#include <Platform/Fatal.h>

// 바뀐 원소만 보내는 복제 컨테이너다(Docs/Design/GameNetworking 6.12·6.16절). Replicated 클래스
// 필드에만 쓴다. 저장, 편집, 경로는 Array·OrderedMap·OrderedSet 필드와 같고 저장 형식도 같다.
//
// 고치는 함수가 스스로 변경을 표시하므로 ROCKS_NET_DIRTY가 필요 없다. 그래서 읽기는 const 원소만
// 주고, 원소를 제자리에서 고칠 때는 TryModify를 쓴다. 작은 목록은 보통 Array가 더 싸다(원소마다
// ID를 싣지 않는다).
//
// 복제하지 않는 객체나 지역 변수에서는 표시 없이 보통 컨테이너처럼 동작한다. 복제 중인 객체의
// 것은 Registry의 소유 스레드에서만 고친다(아니면 Fatal).
//
// 사용 예:
//   ROCKS_PROPERTY(Replicated, NetMaxCount = 200) NetArray<ItemStack> items;
//   ...
//   if (auto added = items.TryPushBack(Move(stack)); !added) { return added; }
//   (void)items.TryModify(slot, [](ItemStack& item) noexcept { --item.count; });
//   (void)items.TryRemoveAt(slot);
namespace rocks {

class ObjectRegistry;

namespace detail {

// 컨테이너의 변경을 표시할 필드다. Registry가 WatchNetDirty 때 묶는다.
struct NetFieldBinding {
    ObjectRegistry* registry = nullptr;
    ObjectHandle object{};
    Guid field{};
};

// 묶인 필드를 표시하는 공통 부분이다. 묶음은 자리에 딸린 것이라 이동과 대입이 옮기지 않는다.
class NetContainerBase {
public:
    // RuntimeContainerOps::bind가 부른다.
    void BindNetField(const NetFieldBinding& binding) noexcept {
        binding_ = binding;
    }

protected:
    NetContainerBase() noexcept = default;
    NetContainerBase(NetContainerBase&&) noexcept {
    }

    NetContainerBase& operator=(NetContainerBase&&) noexcept {
        return *this;
    }

    void MarkNetChanged() const noexcept {
        if (binding_.registry != nullptr) {
            MarkBoundField();
        }
    }

private:
    ROCKS_OBJECTRUNTIME_API void MarkBoundField() const noexcept;

    NetFieldBinding binding_{};
};

template <class T>
struct ContainerValueAccess;

template <class List, class E>
struct NetSequenceCopy;

template <class T>
inline constexpr bool IsNetContainerV = IsBaseOfV<NetContainerBase, T>;

// 생성 코드가 OnReplicated 함수에 넘길 원소별 변경이다. 자리를 받지 못했으면 전체가 바뀐 것으로
// 준다.
template <class C>
NetElementChanges<C> ElementChangesOf(const C& previous) noexcept {
    const NetElementIndices* elements = NetApplyContext::Current().elements;
    if (elements == nullptr) {
        return NetElementChanges<C>{previous, {}, {}, {}, true};
    }

    return NetElementChanges<C>{previous, elements->added, elements->changed, elements->removed,
                                elements->wholeChanged};
}

// NetArray와 NetList의 공통 부분이다: 원소와 나란한 ID.
//
// codec과 경로 쓰기는 기반 Array로 내용을 바꾸므로 ID 수가 원소 수와 다를 수 있다. 모자란 뒤
// 원소의 ID는 nextId_부터 이어진 값으로 보고(IdAt), 다음에 고칠 때 채운다. 그래서 읽기가 할당하지
// 않고, 자리가 같은 원소는 ID를 지킨다.
template <class E>
class NetSequence : public Array<E>, public NetContainerBase {
    using Base = Array<E>;

public:
    using iterator = const E*;
    using reference = const E&;
    using pointer = const E*;

    explicit NetSequence(Allocator& allocator) noexcept : Base(allocator), ids_(allocator) {
    }

    NetSequence(NetSequence&& other) noexcept
        : Base(static_cast<Base&&>(other)), ids_(Move(other.ids_)), nextId_(other.nextId_) {
        other.MarkNetChanged();
    }

    NetSequence& operator=(NetSequence&& other) noexcept {
        if (this != &other) {
            Base::operator=(static_cast<Base&&>(other));
            ids_ = Move(other.ids_);
            nextId_ = other.nextId_;
            MarkNetChanged();
            other.MarkNetChanged();
        }

        return *this;
    }

    Result<void> TryReserve(usize capacity) noexcept {
        if (auto reserved = ids_.TryReserve(capacity); !reserved) {
            return reserved;
        }

        return Base::TryReserve(capacity);
    }

    // 끝에 더한다. 실패하면 그대로다.
    Result<void> TryPushBack(const E& value) noexcept {
        if (auto ready = TryPrepareIds(1); !ready) {
            return ready;
        }

        if (auto pushed = Base::TryPushBack(value); !pushed) {
            return pushed;
        }

        AppendId();
        FinishChange();
        return Result<void>::Success();
    }

    Result<void> TryPushBack(E&& value) noexcept {
        if (auto ready = TryPrepareIds(1); !ready) {
            return ready;
        }

        if (auto pushed = Base::TryPushBack(Move(value)); !pushed) {
            return pushed;
        }

        AppendId();
        FinishChange();
        return Result<void>::Success();
    }

    // index의 원소를 바꾼다. ID는 그대로다. 범위 밖이면 InvalidArgument다.
    Result<void> TrySet(usize index, E value) noexcept {
        if (index >= Base::Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Base::Data()[index] = Move(value);
        MarkNetChanged();
        return Result<void>::Success();
    }

    // index의 원소를 modify(E&)로 고친다. modify는 noexcept이고 이 컨테이너를 고치지 않는다. 범위
    // 밖이면 InvalidArgument다.
    template <class Function>
    Result<void> TryModify(usize index, Function&& modify) noexcept {
        static_assert(noexcept(modify(*static_cast<E*>(nullptr))),
                      "NetArray TryModify function must be noexcept");
        if (index >= Base::Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        modify(Base::Data()[index]);
        MarkNetChanged();
        return Result<void>::Success();
    }

    // 원소만 비우고 용량은 유지한다.
    void Clear() noexcept {
        if (!Base::IsEmpty()) {
            Base::Clear();
            ids_.Clear();
            MarkNetChanged();
        }
    }

    // 원소와 저장소를 모두 반환한다.
    void Reset() noexcept {
        Clear();
        Base::Empty();
        ids_.Empty();
    }

    const E& operator[](usize index) const noexcept {
        return Base::operator[](index);
    }

    const E& Last(usize distanceFromEnd = 0) const noexcept {
        return Base::Last(distanceFromEnd);
    }

    const E* Data() const noexcept {
        return Base::Data();
    }

    Span<const E> View() const noexcept {
        return Base::View();
    }

    const E* begin() const noexcept {
        return Base::begin();
    }

    const E* end() const noexcept {
        return Base::end();
    }

    // 원소의 네트워크 ID다. 원소가 남아 있는 동안 바뀌지 않고(NetList 중간 삽입 뒤의 원소와, 번호를
    // 다 써서 모두 새로 매길 때는 예외), 서버와 클라이언트가 같다. index < Size()여야 한다.
    uint32 IdAt(usize index) const noexcept {
        ROCKS_ASSERT(index < Base::Size());
        return index < ids_.Size() ? ids_[index]
                                   : nextId_ + static_cast<uint32>(index - ids_.Size());
    }

private:
    // 기반의 고치는 함수는 표시를 놓치므로 숨긴다.
    using Base::Empty;
    using Base::Sort;
    using Base::TryAppend;
    using Base::TryAppendUninitialized;
    using Base::TryEmplaceAt;
    using Base::TryEmplaceBack;
    using Base::TryInsert;
    using Base::TryPopBack;
    using Base::TryRemoveAt;
    using Base::TryRemoveAtSwap;
    using Base::TryResize;

protected:
    // 다음 ID가 이보다 크면 모든 원소에 새 번호를 준다.
    static constexpr uint32 LastId = uint32{1} << 31;

    // ID 수를 원소 수에 맞추고 added개를 더할 자리를 잡는다. IdAt은 바뀌지 않는다.
    Result<void> TryPrepareIds(usize added) noexcept {
        const usize size = Base::Size();
        if (auto grown = ids_.TryEnsureCapacity(size + added); !grown) {
            return grown;
        }

        if (ids_.Size() > size) {
            (void)ids_.TryRemoveAt(size, ids_.Size() - size);
        }

        while (ids_.Size() < size) {
            AppendId();
        }

        return Result<void>::Success();
    }

    // TryPrepareIds가 자리를 잡았다.
    void AppendId() noexcept {
        if (!ids_.TryPushBack(nextId_)) {
            platform::Fatal("Reserved net element id push failed");
        }

        ++nextId_;
    }

    // 원소와 ID를 모두 바꾼 뒤에 부른다. 번호를 다시 매기는 일은 연산이 성공한 뒤에만 한다. 먼저
    // 하면 실패한 연산이 ID를 바꾼다.
    void FinishChange() noexcept {
        if (nextId_ > LastId) {
            ids_.Clear();
            nextId_ = 1;
            while (ids_.Size() < Base::Size()) {
                AppendId();
            }
        }

        MarkNetChanged();
    }

    Array<uint32> ids_;
    uint32 nextId_ = 1;

private:
    friend struct ContainerValueAccess<NetArray<E>>;
    friend struct ContainerValueAccess<NetList<E>>;
    friend struct NetSequenceCopy<NetArray<E>, E>;
    friend struct NetSequenceCopy<NetList<E>, E>;

    // 받을 수 있는 가장 큰 ID다. 보내는 쪽의 ID는 LastId에 원소 수를 더한 것을 넘지 않는다. 이보다
    // 크면 뒤에 붙는 원소의 ID가 넘쳐 겹칠 수 있다.
    static constexpr uint32 MaxReceivedId = uint32{3} << 30;

    // source의 원소를 복사한 elements로 바꾸고 ID도 source와 같게 한다. 실패하면 그대로다.
    Result<void> TryAdoptCopy(Array<E>&& elements, const NetSequence& source,
                              Allocator& allocator) noexcept {
        Array<uint32> ids(allocator);
        if (auto copied = ids.TryAppend(source.ids_.View()); !copied) {
            return copied;
        }

        const uint32 next = source.nextId_;
        Base::operator=(Move(elements));
        ids_ = Move(ids);
        nextId_ = next;
        MarkNetChanged();
        return Result<void>::Success();
    }

    // 받은 내용으로 바꾼다. ids는 elements와 같은 길이이고 서로 다르며 1–MaxReceivedId다.
    void Adopt(Array<E>&& elements, Array<uint32>&& ids) noexcept {
        uint32 newest = 0;
        for (const uint32 id : ids) {
            newest = id > newest ? id : newest;
        }

        Base::operator=(Move(elements));
        ids_ = Move(ids);
        nextId_ = newest + 1;
        MarkNetChanged();
    }
};

} // namespace detail

// 순서를 지키지 않는 목록이다(UE Fast Array). 빼면 마지막 원소가 그 자리로 온다. 클라이언트의
// 순서는 서버와 다를 수 있으므로 순서가 필요하면 정렬 키를 원소에 둔다.
//
// 비용: 원소 하나를 더하거나 고치면 그 원소와 ID, 빼면 ID만 나간다. NetMaxCount의 기본은 1,024다.
template <class E>
class NetArray final : public detail::NetSequence<E> {
    using Sequence = detail::NetSequence<E>;

public:
    using Sequence::Sequence;

    // 마지막 원소를 index로 옮긴다. 범위 밖이면 InvalidArgument다.
    Result<void> TryRemoveAt(usize index) noexcept {
        if (index >= this->Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto ready = this->TryPrepareIds(0); !ready) {
            return ready;
        }

        (void)this->ids_.TryRemoveAtSwap(index);
        (void)static_cast<Array<E>&>(*this).TryRemoveAtSwap(index);
        this->FinishChange();
        return Result<void>::Success();
    }
};

// 순서를 지키는 목록이다. 클라이언트도 같은 순서로 받는다. 끝에 더하기, 빼기, 바꾸기는 그 원소만
// 나가지만, 중간에 넣으면 뒤의 원소가 모두 새 ID를 받아 다시 나간다.
template <class E>
class NetList final : public detail::NetSequence<E> {
    using Sequence = detail::NetSequence<E>;

public:
    using Sequence::Sequence;

    // index 앞에 넣는다. index가 Size()면 끝이다. 범위 밖이면 InvalidArgument, 실패하면 그대로다.
    Result<void> TryInsert(E value, usize index) noexcept {
        if (index > this->Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto ready = this->TryPrepareIds(1); !ready) {
            return ready;
        }

        if (auto inserted = static_cast<Array<E>&>(*this).TryInsert(Move(value), index);
            !inserted) {
            return inserted;
        }

        (void)this->ids_.TryRemoveAt(index, this->ids_.Size() - index);
        while (this->ids_.Size() < this->Size()) {
            this->AppendId();
        }

        this->FinishChange();
        return Result<void>::Success();
    }

    // 뒤 원소를 당긴다. 범위 밖이면 InvalidArgument다.
    Result<void> TryRemoveAt(usize index) noexcept {
        if (index >= this->Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto ready = this->TryPrepareIds(0); !ready) {
            return ready;
        }

        (void)this->ids_.TryRemoveAt(index);
        (void)static_cast<Array<E>&>(*this).TryRemoveAt(index);
        this->FinishChange();
        return Result<void>::Success();
    }

    // 마지막 원소를 꺼낸다. 비었으면 NotFound다.
    Result<E> TryPopBack() noexcept {
        auto popped = static_cast<Array<E>&>(*this).TryPopBack();
        if (popped) {
            this->MarkNetChanged();
        }

        return popped;
    }
};

// 키마다 바뀐 것만 보내는 Map이다. 클라이언트의 순회 순서는 서버와 다를 수 있다. 원소별 변경
// (NetElementChanges)의 자리는 KeyAt·ValueAt에 넘기는 번호다.
template <class K, class V>
class NetMap final : public OrderedMap<K, V>, public detail::NetContainerBase {
    using Base = OrderedMap<K, V>;

public:
    using iterator = typename Base::const_iterator;

    explicit NetMap(Allocator& allocator) noexcept : Base(allocator) {
    }

    NetMap(NetMap&& other) noexcept : Base(static_cast<Base&&>(other)) {
        other.MarkNetChanged();
    }

    NetMap& operator=(NetMap&& other) noexcept {
        if (this != &other) {
            Base::operator=(static_cast<Base&&>(other));
            MarkNetChanged();
            other.MarkNetChanged();
        }

        return *this;
    }

    // 아래 함수의 결과와 오류는 OrderedMap과 같다. 바뀌었을 때만 표시한다.
    template <class KeyArg, class ValueArg>
    Result<InsertOutcome> Insert(KeyArg&& key, ValueArg&& value) noexcept {
        auto inserted = Base::Insert(Forward<KeyArg>(key), Forward<ValueArg>(value));
        if (inserted && inserted.Value() != InsertOutcome::AlreadyPresent) {
            MarkNetChanged();
        }

        return inserted;
    }

    template <class KeyArg, class ValueArg>
    Result<InsertOutcome> InsertOrAssign(KeyArg&& key, ValueArg&& value) noexcept {
        auto stored = Base::InsertOrAssign(Forward<KeyArg>(key), Forward<ValueArg>(value));
        if (stored) {
            MarkNetChanged();
        }

        return stored;
    }

    // key의 값을 modify(V&)로 고친다. modify는 noexcept이고 이 컨테이너를 고치지 않는다. 없으면
    // NotFound다.
    template <class Q, class Function>
    Result<void> TryModify(const Q& key, Function&& modify) noexcept {
        static_assert(noexcept(modify(*static_cast<V*>(nullptr))),
                      "NetMap TryModify function must be noexcept");
        V* value = Base::Find(key);
        if (value == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        modify(*value);
        MarkNetChanged();
        return Result<void>::Success();
    }

    template <class Q>
    const V* Find(const Q& key) const noexcept {
        return Base::Find(key);
    }

    template <class Q>
    bool Erase(const Q& key) noexcept {
        const bool erased = Base::Erase(key);
        if (erased) {
            MarkNetChanged();
        }

        return erased;
    }

    template <class Predicate>
    Result<usize> EraseIf(Predicate&& predicate) noexcept {
        auto erased = Base::EraseIf(Forward<Predicate>(predicate));
        if (erased && erased.Value() != 0) {
            MarkNetChanged();
        }

        return erased;
    }

    void Clear() noexcept {
        if (!Base::IsEmpty()) {
            Base::Clear();
            MarkNetChanged();
        }
    }

    void Reset() noexcept {
        Clear();
        Base::Reset();
    }

    template <class Visitor>
    void ForEach(Visitor&& visitor) const noexcept {
        Base::ForEach(Forward<Visitor>(visitor));
    }

    iterator begin() const noexcept {
        return Base::begin();
    }

    iterator end() const noexcept {
        return Base::end();
    }

private:
    friend struct detail::ContainerValueAccess<NetMap<K, V>>;

    // 고칠 수 있는 값을 내주는 기반의 함수는 표시를 놓치므로 숨긴다.
    using Base::EraseAndTake;
    using Base::FindOrAdd;
    using Base::FindOrAddWith;
};

// 키마다 바뀐 것만 보내는 Set이다. 클라이언트의 순회 순서는 서버와 다를 수 있다. 원소별 변경의
// 자리는 KeyAt에 넘기는 번호다.
template <class K>
class NetSet final : public OrderedSet<K>, public detail::NetContainerBase {
    using Base = OrderedSet<K>;

public:
    explicit NetSet(Allocator& allocator) noexcept : Base(allocator) {
    }

    NetSet(NetSet&& other) noexcept : Base(static_cast<Base&&>(other)) {
        other.MarkNetChanged();
    }

    NetSet& operator=(NetSet&& other) noexcept {
        if (this != &other) {
            Base::operator=(static_cast<Base&&>(other));
            MarkNetChanged();
            other.MarkNetChanged();
        }

        return *this;
    }

    // 아래 함수의 결과와 오류는 OrderedSet과 같다. 바뀌었을 때만 표시한다.
    template <class KeyArg>
    Result<InsertOutcome> Add(KeyArg&& key) noexcept {
        auto added = Base::Add(Forward<KeyArg>(key));
        if (added && added.Value() != InsertOutcome::AlreadyPresent) {
            MarkNetChanged();
        }

        return added;
    }

    template <class Q>
    bool Erase(const Q& key) noexcept {
        const bool erased = Base::Erase(key);
        if (erased) {
            MarkNetChanged();
        }

        return erased;
    }

    template <class Predicate>
    Result<usize> EraseIf(Predicate&& predicate) noexcept {
        auto erased = Base::EraseIf(Forward<Predicate>(predicate));
        if (erased && erased.Value() != 0) {
            MarkNetChanged();
        }

        return erased;
    }

    void Clear() noexcept {
        if (!Base::IsEmpty()) {
            Base::Clear();
            MarkNetChanged();
        }
    }

    void Reset() noexcept {
        Clear();
        Base::Reset();
    }

private:
    friend struct detail::ContainerValueAccess<NetSet<K>>;
};

} // namespace rocks
