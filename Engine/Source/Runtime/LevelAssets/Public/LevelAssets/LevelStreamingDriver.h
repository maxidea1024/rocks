#pragma once

namespace rocks {

class World;
struct TickContext;

// LevelStreaming 엔진 단계에서 LevelLoader의 진행 앞뒤에 끼는 스트리밍 정책이다(Docs/Design/
// WorldStreaming 4.3.2절). 엔진 단계의 콜백은 자리마다 하나이고 LevelLoader가 쥐므로, 정책은
// LevelLoader::SetStreamingDriver로 단다. 두 함수 모두 World::CanAdoptLevelNow()인 자리에서 게임
// 스레드로 불린다.
//
// 사용 예:
//   class Policy final : public LevelStreamingDriver { ... };
//   (void)loader->SetStreamingDriver(&policy);
//   (void)loader->SetStreamingDriver(nullptr);   // policy를 없애기 전에
class LevelStreamingDriver {
public:
    // 로더가 요청을 진행하기 전이다: 무엇을 읽고 내릴지 정하고 요청을 걸거나 취소한다.
    virtual void BeforeAdvance(World& world, const TickContext& context) noexcept = 0;
    // 로더가 요청을 진행한 뒤다: 이번에 준비된 것까지 편입한다.
    virtual void AfterAdvance(World& world, const TickContext& context) noexcept = 0;

protected:
    ~LevelStreamingDriver() = default;
};

} // namespace rocks
