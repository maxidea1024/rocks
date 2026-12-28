#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <Object/ObjectHandle.h>
#include <World/Streaming/IStreamingSourceProvider.h>

namespace rocks {

struct StreamingSource;

} // namespace rocks

namespace rocks::editor {

// 조종을 놓은 화면의 카메라를 게임 World의 스트리밍 소스로 낸다(Docs/Design/RocksStrata 54장
// STD397 — UE Simulate의 "SIE" 소스). 놓은 동안은 플레이어의 소스를 대신하고, 놓지 않은 동안에는
// 아무것도 내지 않는다. 그래서 World마다 한 번 등록해 두면 된다.
//
// 사용 예(TryoutGameScreen):
//   (void)world.AddStreamingSourceProvider(streamingView_);  // OnWorldCreated
//   streamingView_.FinishStart();                            // 처음 놓거나 놓지 못했을 때
//
// 수명: 등록한 World와 viewports보다 짧게 살지 않는 게임 화면이 쥔다. 셸 UI 스레드 전용이다.
class TryoutStreamingView final : public IStreamingSourceProvider {
public:
    // viewports가 null이면 늘 플레이어의 소스를 쓴다. startsEjected는 놓은 화면으로 시작하는
    // 게임이다(Simulate). 이때는 화면을 놓기 전에도 편집 카메라를 낸다.
    TryoutStreamingView(const TryoutViewports* viewports, bool startsEjected) noexcept
        : viewports_(viewports), starting_(startsEjected) {
    }

    // 시작이 끝났다. 이제 놓은 동안에만 낸다.
    void FinishStart() noexcept {
        starting_ = false;
    }

    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override;
    ObjectHandle StreamingSourceOwner() const noexcept override;
    bool ReplacesPlayerViews() const noexcept override;

private:
    // 지금 낼 자리다(낼 것이 없으면 비어 있다).
    Optional<TryoutViewPoint> ViewPoint() const noexcept;

    const TryoutViewports* viewports_;
    bool starting_;
};

} // namespace rocks::editor
