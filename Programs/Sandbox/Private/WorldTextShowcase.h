#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/NativeClass.h>
#include <World/Actor.h>
#include <World/World.h>

namespace sandbox {

// 월드 글자 장면을 채운다(`Sandbox --engine --window --showcase world-text` — Docs/Design/Font
// 18.11절 TX4). 원점에서 +X를 보는 카메라 앞에 거리장 글꼴의 큰 글자와 작은 글자, 색 페이지, 여러
// 페이지로 나뉜 한글, 비스듬한 글자, 겹치는 반투명 글자, 값이 바뀌는 글자를 놓는다. 노출은 고정하고
// 하늘과 bloom은 없다.
//
// 에셋은 엔진의 글자 글꼴·머티리얼과 쿠킹 매니페스트의 로직 경로(`/Game/WorldText/...` —
// TestContent 쿠킹, 소스는 Sources/WorldText/make_world_text.py)로 찾는다. 하나라도 빠지면 장면이
// 뜻을 잃으므로 실패한다. 게임 스레드에서 populate 중에 부른다.
//
// 오류: AssetManager나 에셋이 없음 NotFound(Error 로그), 스폰의 오류.
rocks::Result<void> PopulateWorldText(rocks::World& world) noexcept;

// 게임 시간으로 수를 세어 보이는 글자다. 자릿수가 같은 동안은 정점만 바뀌고, 늘면 메시를 새로
// 만든다.
//
// 스레드: World의 게임 스레드 전용이다.
class WorldTextCounter final : public rocks::Actor {
    ROCKS_NATIVE_TYPE(WorldTextCounter, rocks::Actor, 0x4d2a8f6710c3e95bull, 0xb76e03d98c5142faull)

public:
    explicit WorldTextCounter(rocks::Allocator& allocator) noexcept;

protected:
    rocks::Result<void> OnAwake() noexcept override;
    void OnTick(const rocks::TickContext& context) noexcept override;

private:
    // 지금 수를 글자에 넣는다.
    rocks::Result<void> ShowCount() noexcept;

    rocks::ObjectHandle label_;
    double seconds_ = 0.0;
    rocks::int64 count_ = 0;
};

} // namespace sandbox
