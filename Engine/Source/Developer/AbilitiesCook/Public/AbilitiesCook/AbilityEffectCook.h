#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Result.h>

// AbilityEffect 쿠킹 처리기다(Docs/Design/Abilities 3.6절). 실행 사본을 만들 때와 같은 검사
// (ValidateAbilityEffect)를 쓰기 전에 한다. 적용할 수 없는 효과는 게임이 아니라 쿠킹에서 드러난다.
// 문제가 없으면 기본 쓰기 그대로다.
//
// 사용 예(호스트 — 명령 동안 처리기와 태그 사전을 쥔다):
//   AbilityEffectCookProcessor effect;
//   effect.SetTags(&dictionary);
//   if (auto registered = RegisterAbilityEffectCookProcessor(&effect, table); !registered) {
//       return registered;
//   }
//
// 스레드: Cook은 쿠킹 실행기 스레드(Registry 소유 스레드)다. WriteDerivedKey는 사전을 읽기만 하므로
// 준비 스레드에서도 부른다.
namespace rocks {

namespace tags {
class TagDictionary;
} // namespace tags

// 처리기 정체성이다(출력 의미가 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId AbilityEffectCookProcessorId{
    Guid{0x524f434b41424643ull, 0x0000000000000001ull},
    Guid{0x524f434b41424656ull, 0x0000000000000001ull}};

// AbilityEffect에 등록한다. Cook 오류(진단은 context.failure): 효과의 잘못 InvalidAbilityEffect
// (error InvalidArgument — 잘못마다 Log Error 한 줄), 태그 사전이 없음 DependencyFailed(Log Error
// 한 줄), 대표 에셋이 없거나 다른 타입이면 그 오류, 쓰기 오류.
class ROCKS_ABILITIESCOOK_API AbilityEffectCookProcessor final : public CookProcessor {
public:
    // 효과의 태그를 찾을 사전이다. 이 처리기보다 오래 살고 바뀌지 않아야 한다. 등록하기 전에
    // 부른다. null이면 태그를 확인할 수 없으므로 모든 효과의 쿠킹이 실패한다.
    void SetTags(const tags::TagDictionary* dictionary) noexcept {
        dictionary_ = dictionary;
    }

    NuggetProcessorId Identity() const noexcept override {
        return AbilityEffectCookProcessorId;
    }

    // 태그 사전의 해시를 쓴다. 태그를 지우거나 이름을 바꾸면 효과를 다시 검사한다. 효과를 가리키는
    // 에셋의 키는 바뀌지 않는다. 사전이 없으면 쓰지 않는다.
    Result<bool> WriteDerivedKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                 const AssetIndex& index) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;

    // 효과에는 언어마다 달라질 값이 없다. 언어별 에셋 판을 받지 않는다.
    bool AcceptsLocalizedVariants() const noexcept override {
        return false;
    }

private:
    const tags::TagDictionary* dictionary_ = nullptr;
};

// 쿠킹 처리기 등록이다(state = AbilityEffectCookProcessor*, 명령 동안 산다). 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_ABILITIESCOOK_API Result<void>
RegisterAbilityEffectCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
