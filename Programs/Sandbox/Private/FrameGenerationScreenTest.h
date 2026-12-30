#pragma once

#include <Base/Types.h>

namespace sandbox {

// 프레임 생성을 켠 게임 창의 화면 시험이다(Docs/Design/Renderer 57.7절). 시험 장면을 자식 엔진으로
// 그려 그린 프레임이 끈 것과 같은 그림인지, 생성 프레임이 앞뒤 그린 프레임의 사이에 있는지를 본다.
// 창 크기를 바꾼 뒤와 그래픽 검증을 켠 실행도 본다. D3D12에서 돈다.
//
// 통과 0, 실패 1이다. TestContent 쿠킹이 없거나 장치가 프레임 생성을 지원하지 않으면 NOT
// RUN(2)이다. 결과는 stdout에 쓴다. 창을 띄우는 다른 화면 시험과 같은 스레드에서 부른다.
rocks::uint32 CheckFrameGenerationScreen() noexcept;

} // namespace sandbox
