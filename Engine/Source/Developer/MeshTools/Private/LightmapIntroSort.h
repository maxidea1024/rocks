#pragma once

#include <Core/Containers/Span.h>
#include <DeterministicMath/DeterministicMath.h>

// UE Algo::IntroSort(AlgoImpl::IntroSortInternal·HeapSortInternal — Algo/IntroSort.h,
// Algo/Impl/BinaryHeap.h)를 그대로 옮긴 정렬이다(Docs/Design/Ignis 14.7.1절). 불안정 정렬이지만
// 결정적이므로, 같은 입력이면 같은 키 원소의 순서까지 UE와 같다. 라이트맵 UV 생성이 결과 bit를 UE와
// 맞추려고 쓴다(삼각형의 chart 순 정렬, chart의 면적 순 정렬 — 합 순서와 배치 순서가 여기서
// 정해진다).
namespace rocks::mesh_build {

namespace intro_sort {

// UE QuickSort 구간이 이 수 이하면 선택 정렬로 끝낸다.
inline constexpr usize SmallRange = 8;

// UE RecursionStack 크기다.
inline constexpr usize StackDepth = 32;

// 자연 로그의 2 배를 깊이 한도로 쓴다(UE (uint32)(FMath::Loge((float)Num) * 2.f)). logf 대신 결정적
// Log2 × ln 2를 float로 반올림한다.
inline constexpr double Ln2 = 0.693147180559945309417232121458176568;
inline constexpr float DepthFactor = 2.0f;

template <typename T>
void SwapValues(T& a, T& b) noexcept {
    T moved = a;
    a = b;
    b = moved;
}

template <typename T, typename Predicate>
void SiftDown(T* heap, usize index, usize count, const Predicate& predicate) noexcept {
    while (index * 2 + 1 < count) {
        const usize left = index * 2 + 1;
        const usize right = left + 1;
        usize child = left;
        if (right < count) {
            child = predicate(heap[left], heap[right]) ? left : right;
        }

        if (!predicate(heap[child], heap[index])) {
            break;
        }

        SwapValues(heap[index], heap[child]);
        index = child;
    }
}

// UE HeapSortInternal: 뒤집은 비교로 최대 heap을 만든 뒤 하나씩 뺀다.
template <typename T, typename Predicate>
void HeapSort(T* first, usize count, const Predicate& predicate) noexcept {
    if (count < 2) {
        return;
    }

    const auto reversed = [&predicate](const T& a, const T& b) noexcept { return predicate(b, a); };
    for (usize index = (count - 2) / 2;; --index) {
        SiftDown(first, index, count, reversed);
        if (index == 0) {
            break;
        }
    }

    for (usize index = count - 1; index > 0; --index) {
        SwapValues(first[0], first[index]);
        SiftDown(first, 0, index, reversed);
    }
}

inline uint32 MaxDepth(usize count) noexcept {
    const float logarithm = static_cast<float>(
        deterministic::Log2(static_cast<double>(static_cast<float>(count))) * Ln2);
    return static_cast<uint32>(logarithm * DepthFactor);
}

} // namespace intro_sort

// predicate(a, b)는 a가 b보다 앞이면 true다.
template <typename T, typename Predicate>
void UeIntroSort(Span<T> values, const Predicate& predicate) noexcept {
    struct Range {
        T* min = nullptr;
        T* max = nullptr;
        uint32 maxDepth = 0;
    };

    const usize count = values.Size();
    if (count < 2) {
        return;
    }

    T* const first = values.Data();
    Range stack[intro_sort::StackDepth] = {
        {first, first + (count - 1), intro_sort::MaxDepth(count)}};
    for (Range* top = stack; top >= stack; --top) {
        Range current = *top;
        for (;;) {
            const usize span = static_cast<usize>(current.max - current.min + 1);
            if (current.maxDepth == 0) {
                intro_sort::HeapSort(current.min, span, predicate);
                break;
            }

            if (span <= intro_sort::SmallRange) {
                while (current.max > current.min) {
                    T* largest = current.min;
                    for (T* item = current.min + 1; item <= current.max; ++item) {
                        if (predicate(*largest, *item)) {
                            largest = item;
                        }
                    }

                    intro_sort::SwapValues(*largest, *current.max);
                    --current.max;
                }

                break;
            }

            intro_sort::SwapValues(current.min[span / 2], current.min[0]);
            T* innerMin = current.min;
            T* innerMax = current.max + 1;
            for (;;) {
                while (++innerMin <= current.max && !predicate(*current.min, *innerMin)) {
                }

                while (--innerMax > current.min && !predicate(*innerMax, *current.min)) {
                }

                if (innerMin > innerMax) {
                    break;
                }

                intro_sort::SwapValues(*innerMin, *innerMax);
            }

            intro_sort::SwapValues(*current.min, *innerMax);
            --current.maxDepth;

            // 큰 쪽을 stack에 두고 작은 쪽을 이어서 한다(UE와 같은 순서).
            if (innerMax - 1 - current.min >= current.max - innerMin) {
                if (current.min + 1 < innerMax) {
                    *top = Range{current.min, innerMax - 1, current.maxDepth};
                    ++top;
                }

                if (current.max > innerMin) {
                    current.min = innerMin;
                    continue;
                }
            } else {
                if (current.max > innerMin) {
                    *top = Range{innerMin, current.max, current.maxDepth};
                    ++top;
                }

                if (current.min + 1 < innerMax) {
                    current.max = innerMax - 1;
                    continue;
                }
            }

            break;
        }
    }
}

} // namespace rocks::mesh_build
