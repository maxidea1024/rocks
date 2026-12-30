#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Platform/Sync.h>
#include <RenderData/RenderIds.h>

// 움직이지 않는데 Mobility가 Movable인 메시의 진단 결과다(Docs/Design/Renderer 43.5h절). 렌더러가
// 세고 게임 lane이 이름을 찾는다.
namespace rocks::render {

// 세는 구성인가다. Release는 세지 않고 설정과 명령도 등록하지 않는다.
inline constexpr bool IdleMovableShadowsEnabled = ROCKS_BUILD_RELEASE == 0;

struct RenderIdleMovable {
    RenderInstanceId instance;
    // 이 물체를 프레임마다 다시 그린 그림자 view 수다(point 광원은 면마다 하나).
    uint32 views = 0;
};

// 장면 하나를 마지막으로 센 결과다.
struct RenderIdleMovableList {
    static constexpr uint32 MaxCasters = 64;

    // 목록에 든 물체다. view 수가 많은 것부터, 같으면 인스턴스 번호 순이다.
    Span<const RenderIdleMovable> Listed() const noexcept {
        return Span<const RenderIdleMovable>(casters, listedCount);
    }

    RenderIdleMovable casters[MaxCasters];
    uint32 listedCount = 0;
    // 목록에 들지 못한 것까지 센 물체 수와 (물체, 그림자 view) 쌍의 수다.
    uint32 casterCount = 0;
    uint32 drawCount = 0;
    // 한 번이라도 세었는가다. 거짓이면 나머지 칸에 뜻이 없다.
    bool isCounted = false;
};

// 렌더러가 장면의 결과를 적고 게임 lane이 읽는 자리다. RendererFramePacket이 가리킨다. 장면 번호를
// 함께 적으므로, 자리를 다른 장면이 이어 써도 앞 장면의 결과를 읽지 않는다.
//
// 사용 예:
//   report.Write(packet.scene.index, list);                       // 렌더 lane, 새로 센 뒤
//   const RenderIdleMovableList list = report.Read(scene.index);  // 게임 lane, 명령이 물을 때
//
// 스레드: Write와 Read는 어느 스레드에서나 부른다.
// 수명: 이 자리를 실은 packet이 렌더 lane에서 끝날 때까지 살아 있어야 한다.
class RenderIdleMovableReport {
public:
    void Write(uint32 sceneIndex, const RenderIdleMovableList& list) noexcept {
        platform::LockGuard lock(gate_);
        sceneIndex_ = sceneIndex;
        list_ = list;
    }

    // 이 장면의 결과가 아직 없으면 세지 않은 목록이다.
    RenderIdleMovableList Read(uint32 sceneIndex) const noexcept {
        platform::LockGuard lock(gate_);
        return sceneIndex_ == sceneIndex ? list_ : RenderIdleMovableList{};
    }

private:
    mutable platform::Mutex gate_;
    uint32 sceneIndex_ = 0;
    RenderIdleMovableList list_;
};

} // namespace rocks::render
