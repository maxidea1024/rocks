#pragma once

#include <Base/TypeTraits.h>
#include <Base/Checked.h>
#include <Core/Algorithms.h>
#include <Core/Containers/ContainerDetail.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// Array가 버퍼를 늘릴 때 고르는 새 용량(원소 수)이다. 지금 용량 capacity에서 required개를 담아야 할
// 때, 빈 배열은 max(4, required), 그 밖은 required + floor(required * 3/8) + 16이다(UE 5.8
// DefaultCalculateSlackGrow, quantization 없음). capacity는 첫 할당인지(0)만 가리고, 이후 크기는
// 지금 용량이 아니라 required로 정한다. 원소 수 × elementSize가 표현 범위를 넘지 않게
// MaxSize / elementSize에서 포화한다(곱셈·덧셈 overflow 없음).
// Array 밖에서 같은 성장 규칙으로 새 버퍼를 미리 만들 때 쓴다 — 예를 들어 살아 있는 배열의 옛
// 버퍼를 새 버퍼 게시 뒤에 반환하려고 임시 배열에 예약할 때(리플렉션 경로 삽입). elementSize는 0이
// 아니어야 한다(sizeof(T)).
//
// 사용 예:
//   Array<E> grown(live.GetAllocator());
//   auto reserved =
//       grown.TryReserve(ArrayGrowthCapacity(live.Capacity(), live.Size() + 1, sizeof(E)));
constexpr usize ArrayGrowthCapacity(usize capacity, usize required, usize elementSize) noexcept {
    return detail::GrowthCapacityWithin(capacity, required, MaxSize / elementSize);
}

// Allocator를 빌리고 원소·연속 buffer를 소유하는 이동 전용 컨테이너다.
// Allocator는 buffer의 마지막 사용자보다 오래 살아야 하며 동시 접근의 동기화는 caller 책임이다.
// 원소 생성·이동·소멸 중 같은 Array를 다시 변경하는 재진입은 지원하지 않는다.
// StackAllocator처럼 엄격히 역순 반환하는 backing에서는 버퍼 재할당 시 새 버퍼보다
// 오래된 기존 버퍼를 먼저 반환할 수 없어 Fatal이 될 수 있다. 필요한 용량을 미리 예약하고
// 그 용량 안에서 사용한다. 여러 컨테이너가 공유하면 각 버퍼도 생성 역순으로 반환한다.
template <typename T>
class Array {
    static_assert(IsNothrowMoveConstructibleV<T>);
    static_assert(IsNothrowDestructibleV<T>);

public:
    explicit Array(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    Array(const Array&) = delete;
    Array& operator=(const Array&) = delete;

    // allocator와 buffer 소유권을 함께 이전한다. 원본은 비어 있으며 기존 allocator로 재사용
    // 가능하다.
    Array(Array&& other) noexcept
        : allocator_(other.allocator_), data_(other.data_), size_(other.size_),
          capacity_(other.capacity_) {
        other.data_ = nullptr;
        other.size_ = 0;
        other.capacity_ = 0;
    }

    Array& operator=(Array&& other) noexcept {
        if (this != &other) {
            ReleaseStorage();
            allocator_ = other.allocator_;
            data_ = other.data_;
            size_ = other.size_;
            capacity_ = other.capacity_;
            other.data_ = nullptr;
            other.size_ = 0;
            other.capacity_ = 0;
        }

        return *this;
    }

    ~Array() noexcept {
        ReleaseStorage();
    }

    // capacity를 정확히 그 크기로 늘린다(성장 규칙을 쓰지 않는다 — 최종 크기를 아는 일괄 예약용).
    // 실패 시 데이터·size·capacity·기존 view를 보존한다. 실제 확장에 성공하면 기존 원소 주소와
    // view가 모두 무효화된다. 이미 충분한 capacity이면 원소를 이동하거나 buffer를 교체하지 않는다.
    // 하나씩 추가하기 직전마다 여유를 확보하려면 TryEnsureCapacity를 쓴다(TryReserve(Size() + 1)
    // 반복은 매번 재할당한다).
    Result<void> TryReserve(usize capacity) noexcept {
        if (capacity <= capacity_) {
            return Result<void>::Success();
        }

        return ReallocateTo(capacity);
    }

    // 원소 required개를 재할당 없이 담을 capacity를 확보한다. 이미 충분하면 아무것도 하지 않고,
    // 모자라면 추가 경로와 같은 성장 규칙(ArrayGrowthCapacity — 요청 원소 수에 UE slack을 더함)으로
    // 늘린다. 그래서 "곧 하나를 추가할 자리 확보 -> 실패할 수 없는 추가"를 반복해도 할당은
    // 기하급수적으로만 일어난다(n번에 O(log n)번, 원소 이동은 상환 O(1)). required는 절대 원소
    // 수다 — 다른 컨테이너의 크기를 기준으로 잡을 수 있다(예: 큐가 담을 수 있는 최대 원소 수).
    //
    // 사용 예:
    //   auto reserved = pending.TryEnsureCapacity(actors.Size() + 1);
    //   if (!reserved) {
    //       return reserved.Error();
    //   }
    //   ...
    //   pending.TryPushBack(actor);   // 확보한 용량 안이므로 할당하지 않고 성공한다
    //
    // 반환: 성공하면 Capacity() >= required다. 오류: required × sizeof(T)가 표현 범위를 넘으면
    // Overflow, 할당 실패는 allocator 오류(OutOfMemory 등). 실패하면 데이터·size·capacity·기존
    // view를 보존한다. 실제로 늘면 기존 원소 주소와 view가 모두 무효화된다.
    Result<void> TryEnsureCapacity(usize required) noexcept {
        if (required <= capacity_) {
            return Result<void>::Success();
        }

        if (required > MaxSize / sizeof(T)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        return ReallocateTo(GrowthCapacity(required));
    }

    // 자기 원소를 인자로 넘길 수 있다. 확장 실패는 원본도 보존하며, 성공한 rvalue 추가는
    // 지정 원소를 T의 이동 후 상태로 남길 수 있다.
    // T가 이전 buffer의 주소를 자기 상태에 저장한 경우 그 주소를 자동 보정하지는 않는다.
    Result<void> TryPushBack(const T& value) noexcept {
        auto result = TryEmplaceBack(value);
        return result ? Result<void>::Success() : Result<void>::Failure(result.Error());
    }

    Result<void> TryPushBack(T&& value) noexcept {
        auto result = TryEmplaceBack(Move(value));
        return result ? Result<void>::Success() : Result<void>::Failure(result.Error());
    }

    // 원소 생성도 noexcept여야 한다. 실패 가능한 업무 초기화는 T 생성자 밖에서 처리한다.
    // 반환 pointer의 수명은 해당 원소와 같으며 후속 재할당·Clear·파괴로 무효화된다.
    template <typename... Args>
    Result<T*> TryEmplaceBack(Args&&... args) noexcept {
        static_assert(IsNothrowConstructibleV<T, Args&&...>);
        if (size_ == MaxSize / sizeof(T)) {
            return Result<T*>::Failure(ErrorCode::Overflow);
        }

        if (size_ < capacity_) {
            T* value = InitializeAt<T>(data_ + size_, Forward<Args>(args)...);
            ++size_;
            return Result<T*>::Success(value);
        }

        const usize capacity = GrowthCapacity(size_ + 1);
        auto allocation = AllocateElements(capacity);
        if (!allocation) {
            return Result<T*>::Failure(allocation.Error());
        }

        T* replacement = allocation.Value();
        // 새 tail을 기존 buffer가 유효할 때 먼저 생성하여 자기 원소 인자를 안전하게 읽는다.
        // 할당 실패는 이 지점 전에 반환하며, 이후 이동·소멸은 noexcept이므로 rollback이 필요 없다.
        T* value = InitializeAt<T>(replacement + size_, Forward<Args>(args)...);
        RelocateTo(replacement);
        data_ = replacement;
        capacity_ = capacity;
        ++size_;
        return Result<T*>::Success(value);
    }

    // 지정 위치 앞에 하나를 생성한다. size 위치는 끝에 추가한다. 원본 원소를
    // 인자로 전달해도 되며, 확장 실패 시 원본과 모든 원소·주소는 유지된다.
    // 성공한 rvalue 별칭은 원본을 이동 후 상태로 남긴다. 삽입 위치 이후의 참조는
    // 재할당이 없어도 원소 이동으로 무효다.
    template <typename... Args>
    Result<T*> TryEmplaceAt(usize index, Args&&... args) noexcept {
        static_assert(IsNothrowConstructibleV<T, Args&&...>);
        if (index > size_) {
            return Result<T*>::Failure(ErrorCode::InvalidArgument);
        }

        if (index == size_) {
            return TryEmplaceBack(Forward<Args>(args)...);
        }

        if (size_ == MaxSize / sizeof(T)) {
            return Result<T*>::Failure(ErrorCode::Overflow);
        }

        if (size_ < capacity_) {
            // 이동으로 입력 별칭이 바뀌기 전에 새 원소를 확보한다.
            T staged(Forward<Args>(args)...);
            if constexpr (CanBitwiseMove) {
                platform::MemoryMove(data_ + index + 1, data_ + index, (size_ - index) * sizeof(T));
            } else {
                for (usize i = size_; i > index; --i) {
                    InitializeAt<T>(data_ + i, Move(data_[i - 1]));
                    if constexpr (!IsTriviallyDestructibleV<T>) {
                        DestroyAt(data_ + i - 1);
                    }
                }
            }

            T* inserted = InitializeAt<T>(data_ + index, Move(staged));
            ++size_;
            return Result<T*>::Success(inserted);
        }

        const usize capacity = GrowthCapacity(size_ + 1);
        auto allocation = AllocateElements(capacity);
        if (!allocation) {
            return Result<T*>::Failure(allocation.Error());
        }

        T* replacement = allocation.Value();
        // 원본이 살아 있을 때 새 원소부터 만들어 자기 원소 인자를 보호한다.
        T* inserted = InitializeAt<T>(replacement + index, Forward<Args>(args)...);
        MoveConstructRange(replacement, data_, index);
        MoveConstructRange(replacement + index + 1, data_ + index, size_ - index);

        if constexpr (!IsTriviallyDestructibleV<T>) {
            for (usize i = size_; i != 0; --i) {
                DestroyAt(data_ + i - 1);
            }
        }

        FreeStorage(data_);
        data_ = replacement;
        capacity_ = capacity;
        ++size_;
        return Result<T*>::Success(inserted);
    }

    Result<void> TryInsert(const T& value, usize index) noexcept {
        auto inserted = TryEmplaceAt(index, value);
        return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
    }

    Result<void> TryInsert(T&& value, usize index) noexcept {
        auto inserted = TryEmplaceAt(index, Move(value));
        return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
    }

    // 범위의 원소를 복사해 끝에 붙인다. 자기 배열 전체/부분 view도 허용한다.
    // 성장 실패 시 원본·size·capacity·주소를 보존한다. 원소 복사 생성은 noexcept여야 한다.
    Result<void> TryAppend(Span<const T> values) noexcept {
        static_assert(IsNothrowConstructibleV<T, const T&>);
        if (values.Size() == 0) {
            return Result<void>::Success();
        }

        const usize maximum = MaxSize / sizeof(T);
        if (values.Size() > maximum - size_) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        const usize newSize = size_ + values.Size();
        if (newSize <= capacity_) {
            CopyConstructRange(data_ + size_, values.Data(), values.Size());

            size_ = newSize;
            return Result<void>::Success();
        }

        const usize capacity = GrowthCapacity(newSize);
        auto allocation = AllocateElements(capacity);
        if (!allocation) {
            return Result<void>::Failure(allocation.Error());
        }

        T* replacement = allocation.Value();
        // source가 자기 배열일 때도 relocation 전에 새 tail을 복사한다.
        CopyConstructRange(replacement + size_, values.Data(), values.Size());

        RelocateTo(replacement);
        data_ = replacement;
        capacity_ = capacity;
        size_ = newSize;
        return Result<void>::Success();
    }

    Result<void> TryAppend(const Array& values) noexcept {
        return TryAppend(values.View());
    }

    // 다른 배열에서 원소를 이동한다. 성공하면 source는 비지만 capacity는 유지한다.
    // 자기 자신을 rvalue로 전달하면 InvalidArgument이며 실패 시 양쪽을 보존한다.
    Result<void> TryAppend(Array&& values) noexcept {
        if (this == &values) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (values.size_ == 0) {
            return Result<void>::Success();
        }

        const usize maximum = MaxSize / sizeof(T);
        if (values.size_ > maximum - size_) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        const usize newSize = size_ + values.size_;
        if (newSize <= capacity_) {
            MoveConstructRange(data_ + size_, values.data_, values.size_);

            values.Clear();
            size_ = newSize;
            return Result<void>::Success();
        }

        const usize capacity = GrowthCapacity(newSize);
        auto allocation = AllocateElements(capacity);
        if (!allocation) {
            return Result<void>::Failure(allocation.Error());
        }

        T* replacement = allocation.Value();
        MoveConstructRange(replacement + size_, values.data_, values.size_);

        RelocateTo(replacement);
        values.Clear();
        data_ = replacement;
        capacity_ = capacity;
        size_ = newSize;
        return Result<void>::Success();
    }

    // 원소 수를 변경한다. 증가한 원소는 기본 생성하며 T의 기본 생성은 noexcept여야 한다.
    // 축소는 뒤에서부터 소멸하고 저장소를 유지한다. 확장 실패는 기존 원소와 주소를 보존한다.
    Result<void> TryResize(usize newSize) noexcept {
        static_assert(IsNothrowConstructibleV<T>);
        if (newSize > MaxSize / sizeof(T)) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        if (newSize <= size_) {
            // trivial 소멸 타입은 길이만 줄인다(Debug 빌드에서도 O(1)).
            if constexpr (IsTriviallyDestructibleV<T>) {
                size_ = newSize;
            } else {
                while (size_ > newSize) {
                    --size_;
                    DestroyAt(data_ + size_);
                }
            }

            return Result<void>::Success();
        }

        if (newSize <= capacity_) {
            ValueInitializeRange(data_ + size_, newSize - size_);

            size_ = newSize;
            return Result<void>::Success();
        }

        const usize capacity = GrowthCapacity(newSize);
        auto allocation = AllocateElements(capacity);
        if (!allocation) {
            return Result<void>::Failure(allocation.Error());
        }

        T* replacement = allocation.Value();
        ValueInitializeRange(replacement + size_, newSize - size_);

        RelocateTo(replacement);
        data_ = replacement;
        capacity_ = capacity;
        size_ = newSize;
        return Result<void>::Success();
    }

    // 원소를 초기화하지 않고 count개 늘린다(생성·0 채우기 없음, UE AddUninitialized 대응). 늘어난
    // 구간의 내용은 미정이므로 읽기 전에 모두 써야 한다. trivial 타입(uint8·정수·POD)만 쓸 수 있다.
    // 반환 Span은 늘어난 구간이며 다음 재할당·축소·Clear·파괴로 무효화된다. 실패하면 데이터·size·
    // capacity·기존 view를 보존한다. 외부 코덱이 큰 출력 버퍼를 채우는 경우(압축 해제)에 쓴다.
    //
    // 사용 예:
    //   const usize base = bytes.Size();
    //   auto tail = bytes.TryAppendUninitialized(4096);
    //   if (tail) {
    //       const usize written = Fill(tail.Value());   // tail 앞부분만 채울 수 있다
    //       bytes.TryResize(base + written);              // 축소는 실패하지 않는다
    //   }
    // 오류: 크기 overflow는 Overflow, 확장 할당 실패는 allocator 오류(OutOfMemory 등).
    Result<Span<T>> TryAppendUninitialized(usize count) noexcept {
        static_assert(IsTriviallyConstructibleV<T> && IsTriviallyDestructibleV<T>,
                      "TryAppendUninitialized requires a trivial element type");
        if (count > MaxSize / sizeof(T) - size_) {
            return Result<Span<T>>::Failure(ErrorCode::Overflow);
        }

        const usize newSize = size_ + count;
        if (newSize > capacity_) {
            const usize capacity = GrowthCapacity(newSize);
            auto allocation = AllocateElements(capacity);
            if (!allocation) {
                return Result<Span<T>>::Failure(allocation.Error());
            }

            T* replacement = allocation.Value();
            RelocateTo(replacement);
            data_ = replacement;
            capacity_ = capacity;
        }

        T* begin = data_ ? data_ + size_ : nullptr;
        if (count != 0) {
            ::new (begin) T[count];
        }

        size_ = newSize;
        return Result<Span<T>>::Success(Span<T>(begin, count));
    }

    // 지정 범위를 제거한다. 범위 밖이면 InvalidArgument이며 변경하지 않는다.
    // count가 0이면 index == Size()도 허용한다. 순서 보존 또는 끝 원소 교체를 선택한다.
    // 살아남은 원소의 참조 중 변경된 위치 이후는 무효다. capacity는 유지한다.
    Result<void> TryRemoveAt(usize index, usize count = 1) noexcept {
        if (index > size_ || count > size_ - index) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (count == 0) {
            return Result<void>::Success();
        }

        if constexpr (!IsTriviallyDestructibleV<T>) {
            for (usize i = index + count; i != index; --i) {
                DestroyAt(data_ + i - 1);
            }
        }

        if constexpr (CanBitwiseMove) {
            platform::MemoryMove(data_ + index, data_ + index + count,
                                 (size_ - index - count) * sizeof(T));
        } else {
            for (usize i = index + count; i < size_; ++i) {
                InitializeAt<T>(data_ + i - count, Move(data_[i]));
                if constexpr (!IsTriviallyDestructibleV<T>) {
                    DestroyAt(data_ + i);
                }
            }
        }

        size_ -= count;
        return Result<void>::Success();
    }

    Result<void> TryRemoveAtSwap(usize index, usize count = 1) noexcept {
        if (index > size_ || count > size_ - index) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (count == 0) {
            return Result<void>::Success();
        }

        const usize trailing = size_ - index - count;
        const usize moved = trailing < count ? trailing : count;
        if constexpr (!IsTriviallyDestructibleV<T>) {
            for (usize i = index + count; i != index; --i) {
                DestroyAt(data_ + i - 1);
            }
        }

        if constexpr (CanBitwiseMove) {
            platform::MemoryCopy(data_ + index, data_ + size_ - moved, moved * sizeof(T));
        } else {
            for (usize i = 0; i < moved; ++i) {
                const usize source = size_ - moved + i;
                InitializeAt<T>(data_ + index + i, Move(data_[source]));
                if constexpr (!IsTriviallyDestructibleV<T>) {
                    DestroyAt(data_ + source);
                }
            }
        }

        size_ -= count;
        return Result<void>::Success();
    }

    // 마지막 원소의 소유권을 값으로 넘기고 제거한다. 빈 배열은 NotFound다.
    Result<T> TryPopBack() noexcept {
        if (size_ == 0) {
            return Result<T>::Failure(ErrorCode::NotFound);
        }

        T value(Move(data_[size_ - 1]));
        --size_;
        if constexpr (!IsTriviallyDestructibleV<T>) {
            DestroyAt(data_ + size_);
        }

        return Result<T>::Success(Move(value));
    }

    // 일치하는 첫/마지막 위치 또는 NotFound를 반환한다. 비교는 noexcept여야 한다.
    static constexpr usize NotFound = IndexNone;

    // 추가 할당 없이 제자리에서 정렬한다. 동등한 원소의 기존 순서는 보장하지 않는다.
    // 원소의 논리적 정체성은 바뀌며 보관한 참조의 사용에 주의한다. 포인터 원소는 자동으로
    // 역참조하지 않으므로 대상의 값으로 정렬하려면 비교기를 전달한다.
    void Sort() noexcept {
        algo::Sort(View());
    }

    // 비교기는 noexcept 엄격 약순서여야 한다. 정렬 중 배열을 수정하거나 재진입하지 않는다.
    template <typename Compare>
    void Sort(Compare&& compare) noexcept {
        algo::Sort(View(), Forward<Compare>(compare));
    }

    usize Find(const T& value) const noexcept {
        static_assert(noexcept(static_cast<const T&>(data_[0]) == value));
        for (usize i = 0; i < size_; ++i) {
            if (static_cast<const T&>(data_[i]) == value) {
                return i;
            }
        }

        return NotFound;
    }

    usize FindLast(const T& value) const noexcept {
        static_assert(noexcept(static_cast<const T&>(data_[0]) == value));
        for (usize i = size_; i != 0; --i) {
            if (static_cast<const T&>(data_[i - 1]) == value) {
                return i - 1;
            }
        }

        return NotFound;
    }

    bool Contains(const T& value) const noexcept {
        return Find(value) != NotFound;
    }

    bool IsEmpty() const noexcept {
        return size_ == 0;
    }

    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    usize Size() const noexcept {
        return size_;
    }

    usize Capacity() const noexcept {
        return capacity_;
    }

    T* Data() noexcept {
        return data_;
    }

    const T* Data() const noexcept {
        return data_;
    }

    T& operator[](usize index) noexcept {
        CheckIndex(index);
        return data_[index];
    }

    const T& operator[](usize index) const noexcept {
        CheckIndex(index);
        return data_[index];
    }

    // 끝에서 distanceFromEnd번째 원소다(UE TArray::Last 대응). Last()는 마지막 원소, Last(1)은 그
    // 앞이다(Python의 a[-1]·a[-2]). distanceFromEnd >= Size()면(빈 배열 포함) Fatal이다.
    //
    // 사용 예:
    //   const Order& latest = orders.Last();      // orders[orders.Size() - 1]
    //   const Order& previous = orders.Last(1);
    T& Last(usize distanceFromEnd = 0) noexcept {
        CheckIndex(LastIndex(distanceFromEnd));
        return data_[size_ - 1 - distanceFromEnd];
    }

    const T& Last(usize distanceFromEnd = 0) const noexcept {
        CheckIndex(LastIndex(distanceFromEnd));
        return data_[size_ - 1 - distanceFromEnd];
    }

    // view는 buffer를 보존하지 않는다. 사용 중 Array를 재할당하거나 원소를 소멸시키면 안 된다.
    Span<T> View() noexcept {
        return Span<T>(data_, size_);
    }

    Span<const T> View() const noexcept {
        return Span<const T>(data_, size_);
    }

    // ---- STL 호환 별칭과 반복자 ----
    // 반복자는 원시 포인터다. range-for, STL 알고리즘과 ranges 라이브러리에서 contiguous iterator로
    // 동작한다(예: 사용자 코드의 STL sort(values.begin(), values.end())).
    // 재할당(추가·삽입·Reserve·Shrink), 삽입·삭제에 따른 원소 이동, Reset·소멸은 반복자를
    // 무효화한다. range-for 도중 같은 Array에 원소를 추가·삭제하지 않는다. 반복자로 원소를 바꿀
    // 수는 있지만 원소 수는 바꿀 수 없다.
    using value_type = T;
    using size_type = usize;
    using difference_type = isize;
    using pointer = T*;
    using const_pointer = const T*;
    using reference = T&;
    using const_reference = const T&;
    using iterator = T*;
    using const_iterator = const T*;

    T* begin() noexcept {
        return data_;
    }

    T* end() noexcept {
        return data_ + size_;
    }

    const T* begin() const noexcept {
        return data_;
    }

    const T* end() const noexcept {
        return data_ + size_;
    }

    const T* cbegin() const noexcept {
        return data_;
    }

    const T* cend() const noexcept {
        return data_ + size_;
    }

    // 원소를 역순 소멸시키고 capacity는 유지한다. 원소 참조는 무효지만 다음 추가에 buffer를
    // 재사용한다.
    void Clear() noexcept {
        if constexpr (!IsTriviallyDestructibleV<T>) {
            for (usize index = size_; index != 0; --index) {
                DestroyAt(data_ + index - 1);
            }
        }

        size_ = 0;
    }

    // Reset은 보관 capacity를 재사용하며 Empty는 저장소까지 반환한다.
    void Reset() noexcept {
        Clear();
    }

    void Empty() noexcept {
        ReleaseStorage();
    }

    // 현재 원소 수에 맞춰 저장소를 줄인다. 실패 시 상태와 주소를 보존한다.
    // 성공한 재할당은 모든 원소 주소·view를 무효화한다.
    Result<void> TryShrink() noexcept {
        if (size_ == capacity_) {
            return Result<void>::Success();
        }

        if (size_ == 0) {
            FreeStorage(data_);
            data_ = nullptr;
            capacity_ = 0;
            return Result<void>::Success();
        }

        auto allocation = AllocateElements(size_);
        if (!allocation) {
            return Result<void>::Failure(allocation.Error());
        }

        T* replacement = allocation.Value();
        RelocateTo(replacement);
        data_ = replacement;
        capacity_ = size_;
        return Result<void>::Success();
    }

    // 여유 용량이 UE 5.8 축소 임계값을 넘을 때만 Size()에 정확히 맞게 줄인다(TryShrink). 조건은
    // (여유 byte >= 16KiB 또는 Size() * 3 < Capacity() * 2) 그리고 (여유 원소 > 64 또는 빈
    // 배열)이다. 삭제·Resize는 지금처럼 용량을 유지하므로, 큰 삭제가 끝난 안전한 시점에 caller가
    // 부른다. 줄지 않으면 아무것도 하지 않는다. 실제로 줄면 모든 원소 주소와 view가 무효다. 오류:
    // 재할당 실패는 allocator 오류이며 데이터·size·capacity·주소를 보존한다.
    //
    // 사용 예:
    //   pending.TryRemoveAt(0, consumed);
    //   (void)pending.TryShrinkSlack();   // 실패해도 내용은 그대로라 무시할 수 있다
    Result<void> TryShrinkSlack() noexcept {
        return detail::ShrinkCapacity(capacity_, size_, sizeof(T)) < capacity_
                   ? TryShrink()
                   : Result<void>::Success();
    }

private:
    // 일반 Resize의 값 초기화다(int는 0). Uninitialized API와 달리 초기화를 생략하지 않는다.
    // trivial 기본 생성·소멸 타입은 배열 값 초기화 한 번으로 수명을 시작해 memset으로 내려가게
    // 하고, 소멸이 non-trivial이면 배열 new의 cookie 가능성을 피해 원소별로 초기화한다. count가
    // 0이면 destination(nullptr일 수 있음)을 쓰지 않는다.
    static void ValueInitializeRange(T* destination, usize count) noexcept {
        if constexpr (IsTriviallyDefaultConstructibleV<T> && IsTriviallyDestructibleV<T>) {
            if (count != 0) {
                ::new (destination) T[count]();
            }
        } else {
            for (usize i = 0; i < count; ++i) {
                InitializeAt<T>(destination + i);
            }
        }
    }

    // trivial 소멸만으로 사용자 정의 이동/복사를 생략하지 않는다. volatile도 byte 복사하지 않는다.
    static constexpr bool CanBitwiseMove =
        IsTriviallyCopyableV<T> && IsTriviallyMoveConstructibleV<T> && !IsVolatileV<T>;

    static void MoveConstructRange(T* destination, T* source, usize count) noexcept {
        if constexpr (CanBitwiseMove) {
            platform::MemoryCopy(destination, source, count * sizeof(T));
        } else {
            for (usize i = 0; i < count; ++i) {
                InitializeAt<T>(destination + i, Move(source[i]));
            }
        }
    }

    static void CopyConstructRange(T* destination, const T* source, usize count) noexcept {
        if constexpr (IsTriviallyCopyableV<T> && IsTriviallyCopyConstructibleV<T> &&
                      !IsVolatileV<T>) {
            platform::MemoryCopy(destination, source, count * sizeof(T));
        } else {
            for (usize i = 0; i < count; ++i) {
                InitializeAt<T>(destination + i, source[i]);
            }
        }
    }

    Result<T*> AllocateElements(usize capacity) noexcept {
        usize bytes = 0;
        if (!TryMultiply(capacity, sizeof(T), bytes)) {
            return Result<T*>::Failure(ErrorCode::Overflow);
        }

        auto allocation = allocator_->Allocate(bytes, alignof(T));
        if (!allocation) {
            return Result<T*>::Failure(allocation.Error());
        }

        if (allocation.Value() == nullptr) {
            platform::Fatal("Allocator returned null for a nonzero allocation");
        }

        return Result<T*>::Success(static_cast<T*>(allocation.Value()));
    }

    // capacity(> capacity_)개짜리 새 buffer로 원소를 옮긴다. 할당 실패는 아무것도 바꾸지 않는다.
    Result<void> ReallocateTo(usize capacity) noexcept {
        auto allocation = AllocateElements(capacity);
        if (!allocation) {
            return Result<void>::Failure(allocation.Error());
        }

        T* replacement = allocation.Value();
        RelocateTo(replacement);
        data_ = replacement;
        capacity_ = capacity;
        return Result<void>::Success();
    }

    // 기하급수적으로 확장하되 원소 수×sizeof(T)가 표현 범위를 넘지 않게 상한을 적용한다(공개 규칙
    // ArrayGrowthCapacity).
    usize GrowthCapacity(usize required) const noexcept {
        return ArrayGrowthCapacity(capacity_, required, sizeof(T));
    }

    void FreeStorage(T* storage) noexcept {
        if (storage != nullptr && !allocator_->Deallocate(storage)) {
            platform::Fatal("Array storage was not owned by its allocator");
        }
    }

    // 길이가 같고 같은 자리의 원소가 모두 같은지다(allocator와 용량은 보지 않는다). 원소에
    // operator==가 있어야 한다.
    friend bool operator==(const Array& left, const Array& right) noexcept
        requires requires(const T& value) { static_cast<bool>(value == value); }
    {
        if (left.size_ != right.size_) {
            return false;
        }

        for (usize index = 0; index < left.size_; ++index) {
            if (!(left.data_[index] == right.data_[index])) {
                return false;
            }
        }

        return true;
    }

    // trivial 이동은 byte 복사로 새 수명을 시작하고, 그 밖에는 이동 생성한다.
    // replacement의 충분한 공간과 비중첩은 이 함수를 호출하는 할당 경로가 보장한다.
    void RelocateTo(T* replacement) noexcept {
        MoveConstructRange(replacement, data_, size_);

        if constexpr (!IsTriviallyDestructibleV<T>) {
            for (usize index = size_; index != 0; --index) {
                DestroyAt(data_ + index - 1);
            }
        }

        FreeStorage(data_);
    }

    void ReleaseStorage() noexcept {
        Clear();
        FreeStorage(data_);
        data_ = nullptr;
        capacity_ = 0;
    }

    void CheckIndex(usize index) const noexcept {
        if (index >= size_) {
            platform::Fatal("Array index out of bounds");
        }
    }

    // Last의 색인이다. 범위 밖이면 size_를 돌려 CheckIndex가 Fatal하게 한다(뺄셈이 감기지 않는다).
    usize LastIndex(usize distanceFromEnd) const noexcept {
        return distanceFromEnd < size_ ? size_ - 1 - distanceFromEnd : size_;
    }

    Allocator* allocator_;
    T* data_ = nullptr;
    usize size_ = 0;
    usize capacity_ = 0;
};

} // namespace rocks
