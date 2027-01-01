#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Hlod/HlodLayerLink.h>
#include <Hlod/HlodLayerProblem.h>

// HLOD 층 에셋의 규칙이다(Docs/Design/Hlod 2.1절). 저장 검사와 굽기가 함께 쓴다. 에셋을 열지
// 않으므로 부모는 부르는 쪽이 따라간다.
namespace rocks {

class HlodLayerAsset;

// HLOD 단계 수의 상한이다. 단계 번호는 0부터다.
inline constexpr uint32 MaxHlodStages = 8;

// 층이 만드는 메시의 머티리얼이 소스의 것인지 구운 것인지다.
ROCKS_HLOD_API HlodLayerMaterials HlodLayerMaterialsOf(const HlodLayerAsset& layer) noexcept;

// 층 하나의 값을 본다. 처음 찾은 잘못을 주고 없으면 None이다. 부모는 보지 않는다. 지금 kind가 쓰지
// 않는 설정도 본다. 종류를 바꾸거나 Component가 빌더를 고르면 쓰이기 때문이다.
ROCKS_HLOD_API HlodLayerProblem CheckHlodLayer(const HlodLayerAsset& layer) noexcept;

// 부모 사슬을 본다. chain은 층 자신부터 부모 차례다. 사슬이 순환하면 처음 되풀이된 층까지, 순환하지
// 않으면 부모가 없는 층까지 넣는다. MaxHlodStages + 1개보다 많이 넣을 필요는 없다.
//
// 예(a의 부모가 b, b의 부모가 a):
//   const HlodLayerLink chain[] = {{a, Source}, {b, Baked}, {a, Source}};
//   CheckHlodLayerChain(chain);   // ParentCycle
ROCKS_HLOD_API HlodLayerProblem CheckHlodLayerChain(Span<const HlodLayerLink> chain) noexcept;

// 로그에 이어 쓸 영어 설명이다("the parent layers form a cycle"). None은 빈 문자열이다.
ROCKS_HLOD_API StringView HlodLayerProblemText(HlodLayerProblem problem) noexcept;

} // namespace rocks
