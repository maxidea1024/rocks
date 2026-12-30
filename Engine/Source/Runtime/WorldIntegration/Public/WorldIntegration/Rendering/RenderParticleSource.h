#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Result.h>
#include <RenderData/RenderParticles.h>
#include <RenderData/ViewDesc.h>

namespace rocks {

// World 하나의 입자 프레임을 만드는 쪽이다(Docs/Design/Renderer 23.7절, Docs/Design/Plume
// 10.18.3절 — Plume의 장면 표현이 구현한다). RenderSceneSubsystem::SetParticleSource로 건다.
//
// RenderSceneConnection::BuildFrame이 World마다 view를 채우고 SetStreamingViews를 부른 뒤, 단순
// 요소 앞에서 BuildParticles를 부른다(view가 없는 프레임에도 — 빈 Span). 같은 packet에서 실린
// Particles 행을 묶음이 가리켜도 된다(BuildChanges가 먼저 돈다).
//
// 계약:
// - 값·묶음·덮어쓰기는 arena에 만든다(packet 수명). out은 비어 있는 채로 들어온다.
// - 장면을 읽기만 한다: 안에서 행 추가·제거·자원 바꾸기(SetParticleResources)를 하지 않는다(자원
//   바꾸기는 Fatal).
// - 실패를 돌려주면 그 프레임 만들기가 실패한다(단순 요소와 같다).
//
// 스레드: 게임 lane 전용이다.
class RenderParticleSource {
public:
    virtual ~RenderParticleSource() = default;

    virtual Result<void> BuildParticles(FrameArena& arena, Span<const render::ViewDesc> views,
                                        render::RenderParticleFrame& out) noexcept = 0;
};

} // namespace rocks
