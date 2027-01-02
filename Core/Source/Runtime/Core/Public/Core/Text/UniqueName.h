#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 아직 쓰지 않는 이름을 고른다. isTaken(name)이 참이면 `text_1`부터 번호를 센다. text가 이미 번호로
// 끝나면 그 다음부터다. 편집기에서 항목을 더하거나 복제할 때 쓴다. isTaken은 모든 번호에 참을 주면
// 안 된다. 오류: InvalidArgument(빈 글), names의 오류, OutOfMemory. names의 스레드 규칙을 따른다.
//
//   auto name = ChooseUniqueName("IK", names, allocator, [&](Name one) noexcept {
//       return one == taken;
//   }); // taken이 "IK"면 "IK_1"
template <class IsTaken>
Result<Name> ChooseUniqueName(StringView text, NamePool& names, Allocator& allocator,
                              IsTaken&& isTaken) noexcept {
    // 지은 이름이 넉넉히 들어가는 크기다.
    constexpr usize UsualNameBytes = 128;

    auto name = names.TryIntern(text);
    if (!name) {
        return name;
    }

    if (name.Value().IsNone()) {
        return Result<Name>::Failure(ErrorCode::InvalidArgument);
    }

    const NameTextParts parts = SplitNameText(text);
    int64 number = parts.HasNumber() ? parts.GetNumber() : 0;
    while (isTaken(name.Value())) {
        ++number;
        StringBuilder<UsualNameBytes> numbered(allocator);
        if (auto written = numbered.TryAppendFormat("{}_{}", parts.base, number); !written) {
            return Result<Name>::Failure(written.Error());
        }

        name = names.TryIntern(numbered.View());
        if (!name) {
            return name;
        }
    }

    return name;
}

} // namespace rocks
