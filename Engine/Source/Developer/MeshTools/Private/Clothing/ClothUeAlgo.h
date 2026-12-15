#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <DeterministicMath/DeterministicMath.h>

// UE Core 정렬·heap 알고리즘을 그대로 옮긴 것이다(Docs/Design/ClothSimulation 8.4·8.6절). 천 쿠킹은
// 같은 키 원소의 순서까지 UE와 같아야 해서(tether·매핑 칸 순서) UE 구현을 줄 단위로 따른다:
// Algo/Impl/BinaryHeap.h(HeapSiftDown·HeapSiftUp·HeapifyInternal·HeapSortInternal),
// Containers/Array.h(HeapPush·HeapPop), Algo/IntroSort.h(IntroSortInternal — 8개 이하 선택 정렬,
// 불안정). 비교 predicate(a, b)는 "a가 b 앞"이다.
namespace rocks::cloth_ue_algo {

template <typename T>
void SwapValues(T& a, T& b) noexcept {
    T held = Move(a);
    a = Move(b);
    b = Move(held);
}

// UE HeapSiftDown: 왼쪽 자식이 오른쪽보다 앞이면 왼쪽, 아니면 오른쪽을 고르고, 고른 자식이 지금
// 원소보다 앞이 아니면 멈춘다.
template <typename T, typename Predicate>
void HeapSiftDown(T* heap, usize index, usize count, const Predicate& predicate) noexcept {
    while (2 * index + 1 < count) {
        const usize left = 2 * index + 1;
        const usize right = left + 1;
        usize chosen = left;
        if (right < count) {
            chosen = predicate(heap[left], heap[right]) ? left : right;
        }

        if (!predicate(heap[chosen], heap[index])) {
            break;
        }

        SwapValues(heap[index], heap[chosen]);
        index = chosen;
    }
}

// UE HeapSiftUp: 부모 (i − 1) / 2보다 앞이면 바꾼다.
template <typename T, typename Predicate>
void HeapSiftUp(T* heap, usize node, const Predicate& predicate) noexcept {
    while (node > 0) {
        const usize parent = (node - 1) / 2;
        if (!predicate(heap[node], heap[parent])) {
            break;
        }

        SwapValues(heap[node], heap[parent]);
        node = parent;
    }
}

// UE HeapifyInternal: 마지막 원소의 부모부터 0까지 내린다.
template <typename T, typename Predicate>
void Heapify(T* first, usize count, const Predicate& predicate) noexcept {
    if (count < 2) {
        return;
    }

    usize index = (count - 2) / 2;
    for (;;) {
        HeapSiftDown(first, index, count, predicate);
        if (index == 0) {
            return;
        }

        --index;
    }
}

// UE TArray::HeapPush: 끝에 붙이고 올린다.
template <typename T, typename Predicate>
Result<void> HeapPush(Array<T>& heap, T value, const Predicate& predicate) noexcept {
    if (auto pushed = heap.TryPushBack(Move(value)); !pushed) {
        return pushed;
    }

    HeapSiftUp(heap.Data(), heap.Size() - 1, predicate);
    return Result<void>::Success();
}

// UE TArray::HeapPop: 맨 앞을 꺼내고 끝 원소를 맨 앞에 옮겨(RemoveAtSwap) 내린다. heap은 비지
// 않아야 한다.
template <typename T, typename Predicate>
T HeapPop(Array<T>& heap, const Predicate& predicate) noexcept {
    T top = Move(heap[0]);
    const usize last = heap.Size() - 1;
    if (last != 0) {
        heap[0] = Move(heap[last]);
    }

    (void)heap.TryResize(last);
    HeapSiftDown(heap.Data(), 0, heap.Size(), predicate);
    return top;
}

// UE HeapSortInternal: 뒤집은 predicate로 heap을 만들고 맨 앞을 끝으로 보낸다.
template <typename T, typename Predicate>
void HeapSort(T* first, usize count, const Predicate& predicate) noexcept {
    if (count < 2) {
        return;
    }

    auto reversed = [&predicate](const T& a, const T& b) noexcept { return predicate(b, a); };
    Heapify(first, count, reversed);
    for (usize index = count - 1; index > 0; --index) {
        SwapValues(first[0], first[index]);
        HeapSiftDown(first, 0, index, reversed);
    }
}

// UE IntroSortInternal 그대로다(최대 깊이 = (uint32)(ln(n) × 2) — ln은 결정적 Log2 × ln 2를
// float로).
template <typename T, typename Predicate>
void IntroSort(Span<T> range, const Predicate& predicate) noexcept {
    struct Frame {
        T* min;
        T* max;
        uint32 maxDepth;
    };

    constexpr usize StackSize = 32;
    constexpr double Ln2 = 0.69314718055994530942;
    const usize count = range.Size();
    if (count < 2) {
        return;
    }

    const float logCount = static_cast<float>(
        deterministic::Log2(static_cast<double>(static_cast<float>(count))) * Ln2);
    Frame stack[StackSize] = {
        {range.Data(), range.Data() + (count - 1), static_cast<uint32>(logCount * 2.0f)}};
    Frame current{};
    Frame inner{};
    for (Frame* top = stack; top >= stack; --top) {
        current = *top;
        for (;;) {
            const usize span = static_cast<usize>(current.max - current.min + 1);
            if (current.maxDepth == 0) {
                HeapSort(current.min, span, predicate);
                break;
            }

            if (span <= 8) {
                // 선택 정렬: 처음 나온 최대 원소를 끝으로 보낸다(불안정).
                while (current.max > current.min) {
                    T* largest = current.min;
                    for (T* item = current.min + 1; item <= current.max; ++item) {
                        if (predicate(*largest, *item)) {
                            largest = item;
                        }
                    }

                    SwapValues(*largest, *current.max);
                    --current.max;
                }

                break;
            }

            SwapValues(current.min[span / 2], current.min[0]);
            inner.min = current.min;
            inner.max = current.max + 1;
            for (;;) {
                while (++inner.min <= current.max && !predicate(*current.min, *inner.min)) {
                }

                while (--inner.max > current.min && !predicate(*inner.max, *current.min)) {
                }

                if (inner.min > inner.max) {
                    break;
                }

                SwapValues(*inner.min, *inner.max);
            }

            SwapValues(*current.min, *inner.max);
            --current.maxDepth;
            // 큰 쪽을 쌓고 작은 쪽을 이어 정렬한다.
            if (inner.max - 1 - current.min >= current.max - inner.min) {
                if (current.min + 1 < inner.max) {
                    *top = Frame{current.min, inner.max - 1, current.maxDepth};
                    ++top;
                }

                if (current.max > inner.min) {
                    current.min = inner.min;
                    continue;
                }
            } else {
                if (current.max > inner.min) {
                    *top = Frame{inner.min, current.max, current.maxDepth};
                    ++top;
                }

                if (current.min + 1 < inner.max) {
                    current.max = inner.max - 1;
                    continue;
                }
            }

            break;
        }
    }
}

} // namespace rocks::cloth_ue_algo
