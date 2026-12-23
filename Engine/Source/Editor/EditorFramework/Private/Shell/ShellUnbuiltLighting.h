#pragma once

#include <EditorFramework/Shell/ShellLightingState.h>
#include <Ignis/UnbuiltLightingCounter.h>

namespace rocks::editor {

class EditorLevelSession;
class ShellLightBake;
class ShellLightingPreferences;
class ShellTryoutState;

// 열린 레벨에서 조명을 다시 구워야 하는 물체를 센다(Docs/Design/Ignis 14.16.7절). 프레임마다 조금씩
// 세고, 다 센 수를 패널에 알린다.
//
// 예(셸 RunWindows):
//   ... 장면을 그리기 직전, 유효성 갱신 뒤: unbuilt.Update(validity.Provider());
//   ... 프레임 갱신: unbuilt.Tick();
//
// 수명: 받은 것은 모두 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellUnbuiltLighting final : public ShellLightingState {
public:
    ShellUnbuiltLighting(Allocator& allocator, EditorLevelSession& levels,
                         const ShellTryoutState& tryout, const ShellLightBake& bake,
                         const ShellLightingPreferences& preferences) noexcept;

    ShellUnbuiltLighting(const ShellUnbuiltLighting&) = delete;
    ShellUnbuiltLighting& operator=(const ShellUnbuiltLighting&) = delete;

    // 센다. provider가 null이면(유효성 판정을 걸지 못했으면) 세지 않는다.
    void Update(IgnisValidityProvider* provider) noexcept;

    // 보일 수가 바뀌었으면 알린다.
    void Tick() noexcept;

    // 셀 것이나 알릴 것이 남았다(셸 유휴 대기 판정).
    bool HasPendingWork() const noexcept {
        return isCounting_ || shown_ != CountToShow();
    }

    usize UnbuiltCount() const noexcept override {
        return shown_;
    }

    MulticastDelegate<void()>& OnUnbuiltCountChanged() noexcept override {
        return changed_;
    }

private:
    usize CountToShow() const noexcept;

    EditorLevelSession& levels_;
    const ShellTryoutState& tryout_;
    const ShellLightBake& bake_;
    const ShellLightingPreferences& preferences_;
    UnbuiltLightingCounter counter_;
    MulticastDelegate<void()> changed_;
    // 마지막으로 센 레벨과 문서, 굽기다.
    uint64 generation_ = 0;
    uint64 revision_ = 0;
    uint32 finishedBakes_ = 0;
    usize shown_ = 0;
    bool isCounting_ = false;
};

} // namespace rocks::editor
