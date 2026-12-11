#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Prefab/PrefabOverride.h>

// override 집합 값·key 항목의 정렬 순서다(Docs/Design/Prefab/17-Pf7cApply.ko.md 16.29.9절 — 수집과
// 병합이 같은 순서를 쓴다).
namespace rocks::prefab_editor_detail {

// byte 사전 순서다(짧은 쪽이 접두면 앞이다).
inline bool OverrideBytesLess(Span<const uint8> left, Span<const uint8> right) noexcept {
    const usize count = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < count; ++index) {
        if (left[index] != right[index]) {
            return left[index] < right[index];
        }
    }

    return left.Size() < right.Size();
}

// 두 byte 열이 같은지다.
inline bool OverrideSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 단위 경로(필드 ID 사슬) 사전 순서다.
inline bool OverridePathLess(Span<const Guid> left, Span<const Guid> right) noexcept {
    const usize count = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < count; ++index) {
        if (GuidLess(left[index], right[index])) {
            return true;
        }

        if (GuidLess(right[index], left[index])) {
            return false;
        }
    }

    return left.Size() < right.Size();
}

inline bool OverrideSamePath(Span<const Guid> left, Span<const Guid> right) noexcept {
    return !OverridePathLess(left, right) && !OverridePathLess(right, left);
}

// prefix가 path의 접두(같음 포함)다.
inline bool OverridePathStartsWith(Span<const Guid> path, Span<const Guid> prefix) noexcept {
    if (prefix.Size() > path.Size()) {
        return false;
    }

    for (usize index = 0; index < prefix.Size(); ++index) {
        if (!(path[index] == prefix[index])) {
            return false;
        }
    }

    return true;
}

// 값 항목 정렬 순서다(주소, 경로) — 한 집합에서 유일하다.
inline bool ValueOverrideLess(const PrefabValueOverride& left,
                              const PrefabValueOverride& right) noexcept {
    return left.address != right.address ? left.address < right.address
                                         : OverridePathLess(left.path.View(), right.path.View());
}

// key 항목 정렬 순서다(주소, 경로, key 종류, key) — 한 집합에서 유일하다.
inline bool KeyOverrideLess(const PrefabKeyOverride& left,
                            const PrefabKeyOverride& right) noexcept {
    if (left.address != right.address) {
        return left.address < right.address;
    }

    if (!OverrideSamePath(left.path.View(), right.path.View())) {
        return OverridePathLess(left.path.View(), right.path.View());
    }

    if (left.keyKind != right.keyKind) {
        return left.keyKind < right.keyKind;
    }

    return OverrideBytesLess(left.key.View(), right.key.View());
}

} // namespace rocks::prefab_editor_detail
