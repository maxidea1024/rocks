#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>

// 움직이지 않는데 Mobility가 Movable인 메시를 찾는다(Docs/Design/Renderer 43.5h절). 그런 메시는
// local 그림자 캐시의 정적 그림에 들지 못해 프레임마다 다시 그려지지만 화면은 똑같다. 장면마다
// 1초(게임 시간)에 한 번 세고, 많으면 Warning을 한 번 남긴다.
//
// 사용 예(Renderer와 RendererGpu — 프레임마다):
//   idle.BeginFrame(view.time, frame, settings);            // 그림자를 만들기 전
//   if (idle.IsCounting() && idle.IsIdle(scene.ShapeFrame(row))) { ... }  //
//   ShadowFrame::idleMovables (void)idle.Count(scene, shadowFrame, modes);            // 그림자
//   캐시의 방식을 정한 뒤
namespace rocks::render {

class RenderScene;
struct ShadowFrame;
enum class ShadowCacheMode : uint8;

// 세는 구성인가다. Release는 세지 않고 설정도 등록하지 않는다.
inline constexpr bool IdleMovableShadowsEnabled = ROCKS_BUILD_RELEASE == 0;

struct IdleMovableShadowSettings {
    // 이만큼(게임 초) 모양과 자리가 그대로면 움직이지 않는 것으로 본다. 0이면 세지 않는다.
    float seconds = 10.0f;
    // (물체, 그림자 view) 쌍이 이만큼이면 알린다.
    uint32 draws = 64;
};

struct IdleMovableShadowCaster {
    RenderInstanceId instance;
    // 이 물체를 프레임마다 다시 그린 그림자 view 수다(point 광원은 면마다 하나).
    uint32 views = 0;
};

// 마지막으로 센 결과다.
struct IdleMovableShadowReport {
    static constexpr usize MaxCasters = 64;

    explicit IdleMovableShadowReport(Allocator& allocator) noexcept : casters(allocator) {
    }

    // view 수가 많은 것부터, 같으면 인스턴스 번호 순이다. MaxCasters개까지다.
    Array<IdleMovableShadowCaster> casters;
    // 전체 물체 수와 (물체, 그림자 view) 쌍의 수다.
    uint32 casterCount = 0;
    uint32 drawCount = 0;
};

// 장면 하나의 진단이다. 렌더 lane 전용이다(동기화 없음).
class ROCKS_RENDERER_API IdleMovableShadows final {
public:
    // allocator는 객체보다 오래 산다.
    explicit IdleMovableShadows(Allocator& allocator) noexcept;

    IdleMovableShadows(const IdleMovableShadows&) = delete;
    IdleMovableShadows& operator=(const IdleMovableShadows&) = delete;

    // 프레임을 시작하고 이번에 셀지 정한다. gameSeconds는 게임 시간, frame은 렌더러 프레임 번호다.
    // 게임 시간이 흐르지 않은 프레임은 세지 않는다. 시간이 거꾸로 갔거나 settings.seconds가
    // 바뀌었으면 처음부터 다시 잰다. 세는 프레임이면 앞 결과를 비운다.
    void BeginFrame(double gameSeconds, uint64 frame,
                    const IdleMovableShadowSettings& settings) noexcept;

    bool IsCounting() const noexcept {
        return isCounting_;
    }

    // 마지막으로 모양이 바뀐 프레임(RenderScene::ShapeFrame)이 기준 시간보다 앞인가다. 세는
    // 프레임에만 뜻이 있다.
    bool IsIdle(uint64 shapeFrame) const noexcept {
        return shapeFrame <= idleFrame_;
    }

    // 캐시를 다시 쓴(ShadowCacheMode::Reuse) 그림자 view의 ShadowFrame::idleMovables로 결과를
    // 만들고, 문턱을 넘었으면 이 장면에서 한 번 알린다. 캐시 없이 그리거나 정적 몫을 다시 그린
    // view는 Mobility를 바꿔도 이득이 없다. modes는 frame.views마다 하나다. 세는 프레임이 아니면
    // 아무 일도 없다. 오류: 할당 실패.
    Result<void> Count(const RenderScene& scene, const ShadowFrame& frame,
                       Span<const ShadowCacheMode> modes) noexcept;

    const IdleMovableShadowReport& Report() const noexcept {
        return report_;
    }

private:
    // 기준 시간을 나눈 칸의 수다. 움직이지 않은 것을 이 간격만큼 늦게 알 수 있다.
    static constexpr uint32 MarkCount = 32;

    // 그 게임 시간에 그린 프레임이다.
    struct Mark {
        double seconds = 0.0;
        uint64 frame = 0;
    };

    void Restart(double gameSeconds, float idleSeconds) noexcept;

    IdleMovableShadowReport report_;
    Array<uint32> rows_;
    // 오래된 것부터다(원형). 기준 시간보다 오래된 것은 하나만 남긴다.
    Mark marks_[MarkCount + 2];
    uint32 firstMark_ = 0;
    uint32 markCount_ = 0;
    double lastSeconds_ = 0.0;
    double nextCountSeconds_ = 0.0;
    float idleSeconds_ = 0.0f;
    uint32 warnDraws_ = 0;
    uint64 idleFrame_ = 0;
    bool isCounting_ = false;
    bool isWarned_ = false;
};

} // namespace rocks::render
