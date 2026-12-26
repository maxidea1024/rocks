#pragma once

#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityEffectQuery.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::detail {

class EffectSpecState;

// query의 태그 조건이 dictionary가 아닌 사전의 것인지다. 태그의 번호는 사전마다 달라 견줄 수
// 없다. 태그 조건이 없으면 거짓이다. dictionary가 null이면 어떤 태그 조건도 참이다.
bool ReadsOtherDictionary(const AbilityEffectQuery& query,
                          const tags::TagDictionary* dictionary) noexcept;

// query가 적용 값 spec을 고르는지다(Docs/Design/Abilities 5.4절). effect는 붙은 효과의 handle이고,
// 아직 붙지 않았으면 비었다. allocator는 적용 값에 태그를 더한 때만 쓴다. 오류: 태그 조건이 있는
// 질의의 사전이 효과의 것과 다르면 InvalidArgument, 할당 실패.
Result<bool> MatchesQuery(const AbilityEffectQuery& query, const EffectSpecState& spec,
                          const AbilityEffectHandle& effect, Allocator& allocator) noexcept;

// 효과 자신의 태그나 주는 태그 가운데 tags에 드는 것이 있는지다. 적용 값에 더한 태그도 본다.
bool HasAnyOwningTag(const EffectSpecState& spec, const tags::TagIdSet& tags) noexcept;

} // namespace rocks::detail
