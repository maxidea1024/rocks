#pragma once

#include <Animation/Composition/AnimationComposition.h>
#include <AssetCooker/CookProcessor.h>

// 애니메이션 컴포지션 쿠킹 처리기다(Docs/Design/AnimationComposition 4.3절 — ACM1). 규칙
// (ValidateAnimationComposition)을 어긴 에셋을 거부하고, 통과하면 그대로 쓴다. 저장은 검사하지
// 않으므로(ACD8) 잘못된 에셋은 여기에서 걸린다. 파생 컴포지션은 부모와 합친 내용을 쓴다(14.3절).
// 클립과 스켈레톤은 Build 의존이라 바뀌면 다시 검사한다(AnimationTypeHooks). 너겟은 쓰지 않는다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   AnimationCompositionCookProcessor compositionCook;
//   (void)RegisterAnimationCompositionCookProcessor(&compositionCook, table);
namespace rocks {

// 처리기 정체성이다(검증 규칙이나 출력이 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId AnimationCompositionCookProcessorId{
    Guid{0x524f434b41434d43ull, 0x0000000000000001ull},
    Guid{0x524f434b41434d56ull, 0x0000000000000002ull}};

// TypeIdOf<AnimationComposition>()에 등록한다. 한 스레드에서 쓴다(쿠킹 실행기와 같다).
//
// Cook 오류: AnimationComposition이 아님 TypeMismatch, 규칙 위반 InvalidAnimationComposition(detail
// = index), 비었거나 풀리지 않는 클립·스켈레톤 MissingDependency, Name pool 없음
// InvalidArgument(진단 None), 쓰기 오류, 할당 실패 OutOfMemory(진단 None).
class ROCKS_ANIMATIONTOOLS_API AnimationCompositionCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return AnimationCompositionCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;

    // 파생 컴포지션이 부모에서 가져오는 의존이다(14.3절). 자식의 파일에는 적히지 않는다. 부모의
    // 색인 항목에서 읽고 바꾼 클립은 바꿔 더한다. 부모가 없는 컴포지션은 더하지 않는다.
    Result<void> AppendIndexedCookDependencies(const AssetIndexEntry& entry,
                                               const AssetIndex& index,
                                               Array<AssetId>& out) const noexcept override;
};

// 쿠킹 처리기 등록이다(state = AnimationCompositionCookProcessor*, 명령 동안 산다). 오류: null
// state InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_ANIMATIONTOOLS_API Result<void>
RegisterAnimationCompositionCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
