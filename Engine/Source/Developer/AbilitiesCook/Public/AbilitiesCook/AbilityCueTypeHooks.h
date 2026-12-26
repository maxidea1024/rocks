#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// AbilityCue의 타입 hook이다(Docs/Design/Abilities 8.5절). 에셋을 저장할 때 맡은 태그를 패키지
// 태그로도 적는다. 쿠킹이 패키지를 열지 않고 색인에서 같은 태그를 맡은 에셋을 찾는다.
namespace rocks {

// 맡은 태그를 적는 패키지 태그의 키다. 값은 태그 id의 표준 문자열이다. 태그가 비었으면 적지
// 않는다.
inline constexpr StringView AbilityCueTagKey = "AbilityCue.Tag";

// table에 hook을 걸고 등록 token을 tokens에 더한다. token이 살아 있는 동안 걸려 있다. 오류: 이미
// 걸었으면 AlreadyExists, 할당 실패.
ROCKS_ABILITIESCOOK_API Result<void>
RegisterAbilityCueTypeHooks(AssetTypeHookTable& table,
                            Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
