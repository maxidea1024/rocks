#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Result.h>

// AbilityDefinition 쿠킹 처리기다(Docs/Design/Abilities 6.1절). 실행 사본을 만들 때와 같은 검사
// (ValidateAbilityDefinition)를 쓰기 전에 한다. 문제가 없으면 기본 쓰기 그대로다.
//
// 사용 예(호스트 — 명령 동안 처리기와 태그 사전을 쥔다):
//   AbilityDefinitionCookProcessor abilities;
//   abilities.SetTags(&dictionary);
//   if (auto registered = RegisterAbilityDefinitionCookProcessor(&abilities, table); !registered) {
//       return registered;
//   }
//
// 스레드: 등록과 Cook은 Registry 소유 스레드(쿠킹 실행기 스레드)다. WriteDerivedKey는 등록할 때
// 정한 값을 읽기만 하므로 준비 스레드에서도 부른다.
namespace rocks {

namespace tags {
class TagDictionary;
} // namespace tags

// 처리기 정체성이다. 출력 의미가 바뀌거나 ValidateAbilityDefinition이 잡는 잘못이 늘면 버전 Guid를
// 바꾼다.
inline constexpr NuggetProcessorId AbilityDefinitionCookProcessorId{
    Guid{0x524f434b41444643ull, 0x0000000000000001ull},
    Guid{0x524f434b41444656ull, 0x0000000000000001ull}};

// AbilityDefinition에 등록한다. Cook 오류(진단은 context.failure): 정의의 잘못
// InvalidAbilityDefinition(error InvalidArgument — 잘못마다 Log Error 한 줄), 태그 사전이 없음
// DependencyFailed(Log Error 한 줄), 대표 에셋이 없거나 다른 타입이면 그 오류, 쓰기 오류.
class ROCKS_ABILITIESCOOK_API AbilityDefinitionCookProcessor final : public CookProcessor {
public:
    // 정의의 태그를 찾을 사전이다. 이 처리기보다 오래 살고 바뀌지 않아야 한다. 등록하기 전에
    // 부른다. null이면 태그를 확인할 수 없으므로 모든 정의의 쿠킹이 실패한다.
    void SetTags(const tags::TagDictionary* dictionary) noexcept {
        dictionary_ = dictionary;
    }

    NuggetProcessorId Identity() const noexcept override {
        return AbilityDefinitionCookProcessorId;
    }

    // 태그 사전의 해시를 쓴다. 태그를 지우거나 이름을 바꾸면 정의를 다시 검사한다. 사전이 없으면
    // 쓰지 않는다.
    Result<bool> WriteDerivedKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                 const AssetIndex& index) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;

    // 정의에는 언어마다 달라질 값이 없다. 언어별 에셋 판을 받지 않는다.
    bool AcceptsLocalizedVariants() const noexcept override {
        return false;
    }

private:
    const tags::TagDictionary* dictionary_ = nullptr;
};

// 쿠킹 처리기 등록이다(state = AbilityDefinitionCookProcessor*, 명령 동안 산다). 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_ABILITIESCOOK_API Result<void>
RegisterAbilityDefinitionCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
