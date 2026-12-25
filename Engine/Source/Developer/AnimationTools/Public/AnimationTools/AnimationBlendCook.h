#pragma once

#include <Animation/Blend/AnimationBlend.h>
#include <AssetCooker/CookProcessor.h>

// 애니메이션 블렌드 쿠킹 처리기다(Docs/Design/AnimationBlend 3.2절). 규칙
// (ValidateAnimationBlend)을 어긴 에셋을 거부하고, 통과하면 그대로 쓴다. 저장은 검사하지 않으므로
// 잘못된 에셋은 여기에서 걸린다. 클립과 스켈레톤은 Build 의존이라 바뀌면 다시
// 검사한다(AnimationTypeHooks). 너겟은 쓰지 않는다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   AnimationBlendCookProcessor blendCook;
//   (void)RegisterAnimationBlendCookProcessor(&blendCook, table);
namespace rocks {

// 처리기 정체성이다(검증 규칙이나 출력이 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId AnimationBlendCookProcessorId{
    Guid{0x524f434b41424c43ull, 0x0000000000000001ull},
    Guid{0x524f434b41424c56ull, 0x0000000000000001ull}};

// TypeIdOf<AnimationBlend>()에 등록한다. 한 스레드에서 쓴다(쿠킹 실행기와 같다).
//
// Cook 오류: AnimationBlend이 아님 TypeMismatch, 규칙 위반 InvalidAnimationBlend(detail
// = index), 비었거나 풀리지 않는 클립·스켈레톤 MissingDependency, Name pool 없음
// InvalidArgument(진단 None), 쓰기 오류, 할당 실패 OutOfMemory(진단 None).
class ROCKS_ANIMATIONTOOLS_API AnimationBlendCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return AnimationBlendCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;
};

// 쿠킹 처리기 등록이다(state = AnimationBlendCookProcessor*, 명령 동안 산다). 오류: null
// state InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_ANIMATIONTOOLS_API Result<void>
RegisterAnimationBlendCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
