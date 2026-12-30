#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// AbilityCue 쿠킹 처리기다(Docs/Design/Abilities 8.5절). 실행 사본을 만들 때와 같은 검사
// (MakeAbilityCueTemplate)를 쓰기 전에 하고, 같은 태그를 맡은 에셋이 또 있는지 색인에서 찾는다.
// 문제가 없으면 기본 쓰기 그대로다.
//
// 사용 예(호스트 — 명령 동안 처리기와 태그 사전을 쥔다):
//   AbilityCueCookProcessor cues(allocator);
//   cues.SetTags(&dictionary);
//   if (auto registered = RegisterAbilityCueCookProcessor(&cues, table); !registered) {
//       return registered;
//   }
//
// 스레드: 등록과 Cook은 Registry 소유 스레드(쿠킹 실행기 스레드)다. WriteDerivedKey와
// AlwaysPrimary는 등록할 때 정한 값을 읽기만 하므로 준비 스레드에서도 부른다. allocator는 여러
// 스레드가 함께 쓸 수 있어야 한다.
namespace rocks {

namespace tags {
class TagDictionary;
} // namespace tags

// 처리기 정체성이다. 출력 의미가 바뀌거나 검사가 잡는 잘못이 늘면 버전 Guid를 바꾼다.
inline constexpr NuggetProcessorId AbilityCueCookProcessorId{
    Guid{0x524f434b41435545ull, 0x0000000000000001ull},
    Guid{0x524f434b41435556ull, 0x0000000000000001ull}};

// AbilityCue에 등록한다. Cook 오류(진단은 context.failure): 에셋의 잘못 InvalidAbilityCue(error
// InvalidArgument — 잘못마다 Log Error 한 줄), 같은 태그를 다른 에셋도 맡음
// DuplicateAbilityCueTag(error AlreadyExists, related는 그 에셋 — 그런 에셋마다 Log Error 한 줄),
// 태그 사전이 없음 DependencyFailed(Log Error 한 줄), 색인이 아는 태그가 에셋의 것과 다름
// CorruptData(타입 hook 없이 저장한 에셋이다. 다시 저장하면 낫는다 — Log Error 한 줄), 대표 에셋이
// 없거나 다른 타입이면 그 오류, 쓰기 오류.
class ROCKS_ABILITIESCOOK_API AbilityCueCookProcessor final : public CookProcessor {
public:
    explicit AbilityCueCookProcessor(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    // 태그를 찾을 사전이다. 이 처리기보다 오래 살고 바뀌지 않아야 한다. 등록하기 전에 부른다.
    // null이면 태그를 확인할 수 없으므로 모든 연출 에셋의 쿠킹이 실패한다.
    void SetTags(const tags::TagDictionary* dictionary) noexcept {
        dictionary_ = dictionary;
    }

    // 참이면 같은 태그를 맡은 에셋이 또 있어도 쿠킹한다. 에디터에서 실행할 때만 켠다. 게임이 겹친
    // 것을 Error로 알리고 하나를 골라 쓰므로, 태그를 고치기 전에도 실행해 볼 수 있다. 등록하기
    // 전에 부른다.
    void SetAllowsSharedTags(bool allows) noexcept {
        allowsSharedTags_ = allows;
    }

    NuggetProcessorId Identity() const noexcept override {
        return AbilityCueCookProcessorId;
    }

    // 태그 사전의 해시와, 같은 태그를 맡은 다른 에셋의 id를 쓴다. 다른 에셋이 태그를 바꿔도 다시
    // 검사한다. 겹친 것이 있으면 겹침을 받는지도 쓴다. 사전이 없으면 쓰지 않는다.
    Result<bool> WriteDerivedKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                 const AssetIndex& index) const noexcept override;

    // 연출 에셋은 태그로 찾으므로 아무도 가리키지 않는다. 그래서 규칙이 없어도 모두 쿠킹한다.
    // 화면이 없는 프로파일(graphicsBackends가 빔 — 전용 서버)에서는 연출을 내지 않으므로 거짓이다.
    bool AlwaysPrimary(const TargetProfile& profile) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;

    // 태그 하나를 에셋 하나가 맡는다. 언어별 에셋 판을 받지 않는다. 언어마다 다른 소리는 항목이
    // 가리키는 소리 에셋이 판을 갖는다.
    bool AcceptsLocalizedVariants() const noexcept override {
        return false;
    }

private:
    Allocator& allocator_;
    const tags::TagDictionary* dictionary_ = nullptr;
    bool allowsSharedTags_ = false;
};

// 쿠킹 처리기 등록이다(state = AbilityCueCookProcessor*, 명령 동안 산다). 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_ABILITIESCOOK_API Result<void>
RegisterAbilityCueCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
