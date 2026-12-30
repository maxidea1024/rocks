#pragma once

#include <Base/Types.h>

namespace rocks {

class Engine;

// 프레임 안에서 동기 로드를 허락하는 구간이다(Docs/Design/WorldStreaming 4.7.2절). 살아 있는 동안
// Engine::IsBlockingAllowed()가 참이라 AssetManager::LoadBlocking이 프레임 안에서도 된다.
// Engine::IsInFrame()은 바뀌지 않는다 — 구간은 OpenWorld의 규칙을 바꾸지 않는다(프레임 안이면
// 미뤄지고, 맵을 여는 중이면 Busy다).
//
// 기다리는 일만 감싼다. 수명 hook과 게임 코드를 부르는 일(편입·Spawn·BeginPlay)은 구간 밖에서
// 한다. 맵 열기와 스트리밍 막고 기다리기만 쓴다. 게임 코드는 AssetManager::RequestAsset을 쓴다.
//
// World Tick 안, 다른 구간 안, 엔진의 게임 스레드가 아닌 곳에서 열면 IsOpen()이 거짓이고 아무것도
// 바뀌지 않는다. 프레임 밖에서 열어도 된다(그때는 원래 동기 로드가 된다). 구간이 열려 있는 동안
// Engine::RunFrame·Shutdown은 Busy다. 닫힐 때 걸린 시간을 Trace 표지와 Debug 로그로 남긴다.
//
// 사용 예:
//   EngineBlockingSection blocking(engine, "OpenWorld.Prepare");
//   auto prepared = loader.PrepareLevelNow(map, options);
class ROCKS_ENGINE_API EngineBlockingSection {
public:
    // reason은 로그에 쓰는 정적 문자열이다. engine은 이 객체보다 오래 산다.
    EngineBlockingSection(Engine& engine, const char* reason) noexcept;
    ~EngineBlockingSection();
    EngineBlockingSection(const EngineBlockingSection&) = delete;
    EngineBlockingSection& operator=(const EngineBlockingSection&) = delete;

    bool IsOpen() const noexcept {
        return open_;
    }

private:
    Engine& engine_;
    const char* reason_;
    uint64 openedAt_ = 0;
    bool open_ = false;
};

} // namespace rocks
