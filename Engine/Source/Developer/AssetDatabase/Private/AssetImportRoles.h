#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/ImportRecord.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

// 임포트 원본 역할의 순서와 찾기다(Docs/Design/AssetSystem 7.1절 18·19 A2f3b, 28 A2m 4항 — 원본이
// 수천 개여도 비교는 n log n이다).
namespace rocks::asset_database_detail {

// 임포터의 고정 역할이다(비면 DefaultImportSourceRole 하나, 가변 원본만 받는 임포터는 없음). 기본
// 역할 하나를 돌려줄 때는 defaultRole이 그 값을 담는다.
inline Span<const StringView> FixedImportRoles(const AssetImporterInfo& info,
                                               StringView& defaultRole) noexcept {
    defaultRole = DefaultImportSourceRole;
    if (info.variableSourcesOnly) {
        return {};
    }

    return info.roles.IsEmpty() ? Span<const StringView>(&defaultRole, 1) : info.roles;
}

// 유일한 고정 역할이다(미리 보는 임포터는 등록이 하나임을 확인했다).
inline StringView FixedRoleOf(const AssetImporterInfo& info) noexcept {
    return info.roles.IsEmpty() ? DefaultImportSourceRole : info.roles[0];
}

// 역할 목록(roleAt(i), i < count)의 번호를 역할 byte 순으로 둔 것이다. 같은 역할은 번호 순이다.
class ImportRoleOrder {
public:
    explicit ImportRoleOrder(Allocator& allocator) noexcept : sorted_(allocator) {
    }

    // 오류: 할당 실패.
    template <class RoleAt>
    Result<void> Build(usize count, RoleAt roleAt) noexcept {
        sorted_.Clear();
        if (auto reserved = sorted_.TryReserve(count); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < count; ++index) {
            (void)sorted_.TryPushBack(index);
        }

        algo::Sort(sorted_.View(), [&](usize left, usize right) noexcept {
            const int32 compared = StringView::CompareBytes(roleAt(left), roleAt(right));
            return compared < 0 || (compared == 0 && left < right);
        });
        return Result<void>::Success();
    }

    // role인 번호 가운데 가장 뒤의 것이다(없으면 IndexNone). roleAt은 Build에 준 것과 같아야 한다.
    template <class RoleAt>
    usize FindLast(StringView role, RoleAt roleAt) const noexcept {
        const usize at =
            algo::UpperBound(sorted_.View(), role, [&](StringView key, usize index) noexcept {
                return StringView::CompareBytes(key, roleAt(index)) < 0;
            });
        return at != 0 && roleAt(sorted_[at - 1]) == role ? sorted_[at - 1] : IndexNone;
    }

    Span<const usize> Sorted() const noexcept {
        return sorted_.View();
    }

private:
    Array<usize> sorted_;
};

// 역할 목록(roleAt(i), i < count)을 임포터 역할 규칙(7.1절 18·19 A2f3b)으로 판정하고 원본 순서를
// order에 둔다: 고정 역할(roles — 비면 DefaultImportSourceRole, 가변만 받는 임포터는 없음)은
// 정확히 한 번씩 roles 순, 그 밖은 접두(rolePrefixes) 하나로 시작하고 접두 뒤가 비지 않으며 서로
// 다른 역할을 byte 순으로. 가변만 받는 임포터는 원본이 하나 이상이다(0개면 bad = 0). 위반이면
// bad에 그 번호(원본이 maxSources를 넘으면 maxSources, 빠진 고정 역할이면 count + 그 고정 역할
// 번호)를 두고 거짓이다. 오류: 할당 실패.
template <class RoleAt>
Result<bool> OrderImportRoles(Allocator& allocator, const AssetImporterInfo& info, usize count,
                              RoleAt roleAt, Array<usize>& order, usize& bad) noexcept {
    order.Clear();
    if (count > info.maxSources) {
        bad = info.maxSources;
        return Result<bool>::Success(false);
    }

    if (info.variableSourcesOnly && count == 0) {
        bad = 0;
        return Result<bool>::Success(false);
    }

    if (auto reserved = order.TryReserve(count); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    ImportRoleOrder roles(allocator);
    if (auto built = roles.Build(count, roleAt); !built) {
        return Result<bool>::Failure(built.Error());
    }

    // 앞에 같은 역할이 있는 원본(repeated)과 고정 역할인 원본(fixed)이다.
    enum class Mark : uint8 {
        None,
        Repeated,
        Fixed,
    };
    Array<Mark> marks(allocator);
    if (auto sized = marks.TryResize(count); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    const Span<const usize> sorted = roles.Sorted();
    for (usize at = 0; at < count; ++at) {
        marks[sorted[at]] =
            at != 0 && roleAt(sorted[at - 1]) == roleAt(sorted[at]) ? Mark::Repeated : Mark::None;
    }

    StringView defaultRole;
    const Span<const StringView> fixed = FixedImportRoles(info, defaultRole);
    for (usize index = 0; index < fixed.Size(); ++index) {
        const usize first =
            algo::LowerBound(sorted, fixed[index], [&](usize item, StringView key) noexcept {
                return StringView::CompareBytes(roleAt(item), key) < 0;
            });
        if (first == count || roleAt(sorted[first]) != fixed[index]) {
            bad = count + index;
            return Result<bool>::Success(false);
        }

        if (first + 1 < count && marks[sorted[first + 1]] == Mark::Repeated) {
            bad = sorted[first + 1];
            return Result<bool>::Success(false);
        }

        marks[sorted[first]] = Mark::Fixed;
        (void)order.TryPushBack(sorted[first]);
    }

    // 고정 역할 밖은 접두 역할이다(같은 역할 둘은 위반).
    for (usize at = 0; at < count; ++at) {
        const StringView role = roleAt(at);
        bool prefixed = marks[at] == Mark::Fixed;
        for (StringView prefix : info.rolePrefixes) {
            prefixed = prefixed || (role.ByteCount() > prefix.ByteCount() &&
                                    role.StartsWith(prefix, StringComparison::CaseSensitive));
        }

        if (!prefixed || marks[at] == Mark::Repeated) {
            bad = at;
            return Result<bool>::Success(false);
        }
    }

    for (usize index : sorted) {
        if (marks[index] != Mark::Fixed) {
            (void)order.TryPushBack(index);
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::asset_database_detail
