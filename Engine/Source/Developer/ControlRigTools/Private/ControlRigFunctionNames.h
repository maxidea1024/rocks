#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNameOrder.h>

namespace rocks {

class ControlRigCatalog;

// 겹치지 않는 이름을 고른다. 대소문자는 구별하지 않는다. 겹치면 번호를 붙인다.
class ControlRigUniqueNames {
public:
    explicit ControlRigUniqueNames(Allocator& allocator) noexcept : names_(allocator) {
    }

    // 이미 쓰는 이름이다. 오류: 할당 실패.
    Result<void> Add(StringView name) noexcept;

    // document의 함수들의 이름을 쓰는 이름으로 더한다. except인 함수는 뺀다. 오류: 할당 실패.
    Result<void> AddFunctions(const nodegraph::GraphDocument& document,
                              const ControlRigCatalog& catalog, Guid except) noexcept;

    // 고른 이름을 out에 쓰고 쓰는 이름에 더한다. name이 비어 있으면 fallback이다. 오류: 할당 실패.
    Result<void> Choose(StringView name, StringView fallback, StringBuilder<>& out) noexcept;

private:
    Array<String> names_;
};

// 두 이름이 같은지다. 대소문자는 구별하지 않는다.
inline bool IsSameControlRigName(StringView left, StringView right) noexcept {
    return nodegraph::CompareNameText(left, right) == 0;
}

// 이름을 적지 않은 함수의 이름이다.
inline constexpr StringView ControlRigDefaultFunctionName = "Function";

} // namespace rocks
