#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Result.h>

// AbilityKit 쿠킹 처리기다(Docs/Design/Abilities 11.2.1절). 실행 사본을 만들 때와 같은 검사
// (ValidateAbilityKit)를 쓰기 전에 한다. 문제가 없으면 기본 쓰기 그대로다.
//
// 사용 예(호스트 — 명령 동안 처리기와 태그 사전을 쥔다):
//   AbilityKitCookProcessor kits(allocator);
//   kits.SetTags(&dictionary);
//   if (auto registered = RegisterAbilityKitCookProcessor(&kits, table); !registered) {
//       return registered;
//   }
//
// 스레드: 등록과 Cook은 Registry 소유 스레드(쿠킹 실행기 스레드)다. WriteDerivedKey는 등록할 때
// 정한 값을 읽기만 하므로 준비 스레드에서도 부른다.
namespace rocks {

namespace tags {
class TagDictionary;
} // namespace tags

// 처리기 정체성이다. 출력 의미가 바뀌거나 ValidateAbilityKit이 잡는 잘못이 늘면 버전 Guid를
// 바꾼다.
inline constexpr NuggetProcessorId AbilityKitCookProcessorId{
    Guid{0x524f434b414b4954ull, 0x0000000000000001ull},
    Guid{0x524f434b414b5456ull, 0x0000000000000001ull}};

// AbilityKit에 등록한다. Cook 오류(진단은 context.failure): 에셋의 잘못
// InvalidAbilityKit(error InvalidArgument — 잘못마다 Log Error 한 줄), 태그 사전이 없음
// DependencyFailed(Log Error 한 줄), 대표 에셋이 없거나 다른 타입이면 그 오류, 쓰기 오류.
class ROCKS_ABILITIESCOOK_API AbilityKitCookProcessor final : public CookProcessor {
public:
    explicit AbilityKitCookProcessor(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    // 입력 태그를 찾을 사전이다. 이 처리기보다 오래 살고 바뀌지 않아야 한다. 등록하기 전에
    // 부른다. null이면 태그를 확인할 수 없으므로 모든 AbilityKit의 쿠킹이 실패한다.
    void SetTags(const tags::TagDictionary* dictionary) noexcept {
        dictionary_ = dictionary;
    }

    NuggetProcessorId Identity() const noexcept override {
        return AbilityKitCookProcessorId;
    }

    // 태그 사전의 해시와 등록할 때 있던 수치 묶음들의 수치 이름을 쓴다. 태그나 수치를 지우거나
    // 이름을 바꾸면 다시 검사한다. 사전이 없으면 쓰지 않는다.
    Result<bool> WriteDerivedKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                 const AssetIndex& index) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;

    // AbilityKit에는 언어마다 달라질 값이 없다. 언어별 에셋 판을 받지 않는다.
    bool AcceptsLocalizedVariants() const noexcept override {
        return false;
    }

private:
    friend ROCKS_ABILITIESCOOK_API Result<void>
    RegisterAbilityKitCookProcessor(void* state, CookProcessorTable& table) noexcept;

    Allocator* allocator_;
    const tags::TagDictionary* dictionary_ = nullptr;
    // 등록할 때 있던 수치 묶음과 그 수치 이름의 해시다.
    ContentHash attributes_{};
};

// 쿠킹 처리기 등록이다(state = AbilityKitCookProcessor*, 명령 동안 산다). table의 등록소에서 수치
// 묶음을 모은다. 오류: null state InvalidArgument, 등록소의 목록을 읽는 오류(다른 스레드
// WrongThread, 종료 뒤 ShuttingDown), 할당 실패, CookProcessorTable::Register의 오류.
ROCKS_ABILITIESCOOK_API Result<void>
RegisterAbilityKitCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
