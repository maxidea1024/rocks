#pragma once

#include <Object/PropertyPath.h>
#include <Prefab/PrefabAsset.h>

// 본문 → 중첩 참조 행(PrefabCrossReference)의 자리 분류와 정렬 비교다(Docs/Design/Prefab
// 15.24절·15.29.3절). 펼치기의 행 채우기(PrefabExpand.cpp), 모양 규칙(PrefabComposition.cpp),
// 편집기 저장의 행 만들기(PrefabBody.cpp)가 같은 규칙을 쓴다.
namespace rocks {

// 참조 행 자리 종류다(15.24절).
enum class ExpandRowSlot : uint8 {
    // 쓰지 않는다(대상 없음·진단).
    Skip,
    // 강한 단일 자리(최상위·struct 멤버·struct 배열 원소의 멤버) — staged PathWrite.
    Strong,
    // ObjectRefArray 원소 — 준비 사본을 거친 staged 쓰기.
    StrongElement,
    // weak 자리(단일·배열 원소) — Commit 뒤 PathRestoreWeakReference.
    Weak,
    // 위 셋이 아닌 끝·중간(타입 진단).
    Mismatch
};

// 풀린 필드 사슬로 행 자리를 가른다: 중간 단계는 struct 필드(index 없음)나 원소가 struct인 Array의
// 원소(index 있음)만 되고, 끝은 강한 단일·ObjectRefArray 원소·weak(단일·Array 원소)다.
// steps는 단계 수, indexed(i)는 i번 단계가 원소 index인지다.
template <class Indexed>
ExpandRowSlot ExpandClassifyChain(const PathFieldChain& chain, usize steps,
                                  Indexed indexed) noexcept {
    const usize count = chain.count;
    if (count == 0 || count != steps) {
        return ExpandRowSlot::Mismatch;
    }

    for (usize index = 0; index + 1 < count; ++index) {
        const FieldSchema& field = *chain.fields[index];
        const bool elementStep = indexed(index);
        const bool member = field.value.kind == ValueKind::Struct && !elementStep;
        const bool element = field.value.kind == ValueKind::Array &&
                             field.element.kind == ValueKind::Struct && elementStep;
        if (!member && !element) {
            return ExpandRowSlot::Mismatch;
        }
    }

    const FieldSchema& last = *chain.fields[count - 1];
    const bool lastIndexed = indexed(count - 1);
    const bool array = last.value.kind == ValueKind::Array;
    if (!lastIndexed && last.value.kind == ValueKind::ObjectReference) {
        return ExpandRowSlot::Strong;
    }

    if (lastIndexed && array && last.element.kind == ValueKind::ObjectReference) {
        return ExpandRowSlot::StrongElement;
    }

    if ((!lastIndexed && last.value.kind == ValueKind::WeakObjectReference) ||
        (lastIndexed && array && last.element.kind == ValueKind::WeakObjectReference)) {
        return ExpandRowSlot::Weak;
    }

    return ExpandRowSlot::Mismatch;
}

// 행 단계 대신 PathStep 사슬로 가른다(Index selector가 원소 단계 — 그 밖 selector는 Mismatch).
inline ExpandRowSlot ExpandClassifyPath(const PathFieldChain& chain,
                                        Span<const PathStep> path) noexcept {
    for (const PathStep& step : path) {
        if (step.selector != PathSelector::None && step.selector != PathSelector::Index) {
            return ExpandRowSlot::Mismatch;
        }
    }

    return ExpandClassifyChain(chain, path.Size(), [&path](usize index) noexcept {
        return path[index].selector == PathSelector::Index;
    });
}

inline ExpandRowSlot ExpandClassifyRow(const PathFieldChain& chain,
                                       const PrefabCrossReference& row) noexcept {
    return ExpandClassifyChain(chain, row.path.Size(),
                               [&row](usize index) noexcept { return row.path[index].indexed; });
}

// 행 정렬의 Guid 비교다(high, low 순).
inline bool PrefabRowGuidLess(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

// 참조 행 경로 단계 비교다(field, indexed, index 순 — -1·0·1).
inline int CompareCrossReferenceStep(const LevelExpandedReferenceStep& left,
                                     const LevelExpandedReferenceStep& right) noexcept {
    if (PrefabRowGuidLess(left.field, right.field)) {
        return -1;
    }

    if (PrefabRowGuidLess(right.field, left.field)) {
        return 1;
    }

    if (left.indexed != right.indexed) {
        return left.indexed ? 1 : -1;
    }

    return left.index < right.index ? -1 : (left.index > right.index ? 1 : 0);
}

// 참조 행 (referrer, path) 비교다(-1·0·1 — 15.12절 정렬 규칙).
inline int CompareCrossReference(const PrefabCrossReference& left,
                                 const PrefabCrossReference& right) noexcept {
    if (left.referrer != right.referrer) {
        return left.referrer < right.referrer ? -1 : 1;
    }

    const usize shared =
        left.path.Size() < right.path.Size() ? left.path.Size() : right.path.Size();
    for (usize index = 0; index < shared; ++index) {
        if (const int step = CompareCrossReferenceStep(left.path[index], right.path[index]);
            step != 0) {
            return step;
        }
    }

    return left.path.Size() < right.path.Size() ? -1
                                                : (left.path.Size() > right.path.Size() ? 1 : 0);
}

} // namespace rocks
