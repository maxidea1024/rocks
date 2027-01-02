#pragma once

#include <Core/Result.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks::render {

class RenderTargetPasses;

} // namespace rocks::render

namespace rocks {

class FrameArena;

// 다른 모듈이 render target에 그리는 요청 하나의 내용이다(Docs/Design/ScreenCanvas 7장).
// RenderTargetScene::DrawPasses에 넘기면 요청이 끝날 때까지 줄이 갖고, 그 뒤에 지운다.
//
// 그릴 것은 부른 때의 값으로 모두 담아 둔다. 읽는 에셋의 사용자도 만들 때 잡고 소멸자에서 놓는다.
// Preload, Prepare, Record는 packet을 만드는 동안 불리므로 그 안에서 RenderTargetScene의 쓰기나
// 취소를 부르면 치명 오류다.
//
// 스레드: 게임 lane 전용이다.
class RenderTargetPassSource {
public:
    virtual ~RenderTargetPassSource() noexcept = default;

    // target을 텍스처로 읽는가다. 머티리얼이 읽는 것도 본다. 참이면 InvalidArgument로 거절된다.
    virtual bool ReadsTarget(const RenderTargetRef& target) const noexcept = 0;
    // 앞 요청을 기다리는 동안 프레임마다 불린다. 쓸 에셋을 미리 읽는다.
    virtual void Preload() noexcept {
    }

    // 지금 그릴 수 있는가다. 에셋을 읽는 중이면 NotReady이고 다음 프레임에 다시 불린다. 그 밖의
    // 오류는 요청의 결과가 된다. 끝내 오지 않을 것을 NotReady로 기다리면 이 World의 뒤 요청이
    // 모두 막힌다.
    virtual Result<void> Prepare() noexcept = 0;
    // 렌더 lane에 보낼 사본을 arena에 만든다. Prepare가 성공한 뒤에 불린다. packet이 거절되거나
    // 렌더러가 NotReady를 돌려주면 다시 불리므로, 몇 번을 불러도 같은 그림이어야 한다.
    virtual Result<const render::RenderTargetPasses*> Record(FrameArena& arena) noexcept = 0;
};

} // namespace rocks
