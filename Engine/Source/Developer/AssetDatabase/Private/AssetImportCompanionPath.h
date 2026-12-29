#pragma once

#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>

// 임포트가 만드는 독립 에셋의 경로다(Docs/Design/Font 14.3절 3항).
namespace rocks::asset_database_detail {

// 새 패키지 경로가 비었는지 보는 함수다(AssetService::NewPathFree). 차 있으면 AlreadyExists다.
struct NewPathCheck {
    void* state = nullptr;
    Result<void> (*isFree)(void* state, const LogicalPath& path,
                           AssetDiagnostic* failure) noexcept = nullptr;
};

// 독립 에셋의 이름을 정하는 데 쓰는 것들이다.
struct CompanionPathOptions {
    // 이름 뒤에 붙이는 글이다(예: `_Font`).
    StringView suffix;
    // 거짓이면 첫 이름이 찼을 때 다른 이름을 찾지 않는다.
    bool unique = true;
    NewPathCheck check;
    // 차 있는 것으로 볼 경로의 키(LogicalPath::Key)다.
    Span<const StringView> reservedKeys;
};

// mainPath(논리 경로) 옆의 빈 경로를 찾는다. `<이름><suffix>`부터 복제 이름 규칙(예: `_Font1`)을
// 따르고, 이름 구성 요소나 전체 경로의 상한을 넘으면 이름 쪽을 code point 경계에서 줄인다. unique가
// 거짓이고 첫 이름이 찼으면 비어 있다. 오류: 붙일 자리가 없음 InvalidArgument, 후보를 모두 씀
// AlreadyExists, 할당 실패와 check의 그 밖의 오류. failure는 채워진 채로 온다.
Result<Optional<LogicalPath>> FindCompanionPath(Allocator& allocator, StringView mainPath,
                                                const CompanionPathOptions& options,
                                                AssetDiagnostic& failure) noexcept;

} // namespace rocks::asset_database_detail
