#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 이 모듈의 쿠킹 처리기들이 함께 쓰는 것이다.
namespace rocks {

inline constexpr LogCategory LogAbilitiesCook{"Abilities.Cook"};

// 진단을 적고 error로 실패한다.
Result<void> AbilityCookFail(CookContext& context, AssetDiagnosticCode code,
                             ErrorCode error) noexcept;

// 로그에 적을 에셋의 경로다.
StringView AbilityCookPath(const CookContext& context) noexcept;

// types에 있는 수치 묶음마다 추상 여부와 그 수치 이름을 모은 해시다. 타입 버전은 필드 이름이
// 바뀌어도 그대로라(Docs/Design/ReflectionFoundations 4장) 쿠커의 타입 테이블로는 바뀐 것을 알
// 수 없다. 처리기는 등록할 때 한 번 만들어 쿠킹 키에 쓴다.
Result<ContentHash> HashAbilityAttributeSets(Allocator& allocator, TypeRegistry& types) noexcept;

} // namespace rocks
