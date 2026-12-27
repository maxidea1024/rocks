#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "HapticPreviewPlayer.h"
#include "InputGamepadLink.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class EditorNotifications;
class ShellExtensions;

// 에디터에서 진동 효과 에셋을 틀어 본다(Docs/Design/InputActions 9.8절 — UE
// FAssetTypeActions_ForceFeedbackEffect). 한 번에 하나다. 편집 집합에 연 값을 쓰므로 저장하지 않은
// 값도 재생한다. Tryout이 도는 동안에는 게임과 같은 패드를 두고 다투지 않게 재생하지 않는다.
// 실패는 셸 알림과 로그로 알린다. 게임 스레드 전용이다.
//
// 사용 예(기능 모듈 — 메뉴와 프레임 확장에 잇는다):
//   HapticPreview preview(allocator, link);
//   preview.Attach(extensions, notifications);
//   preview.Toggle(asset);                             // Space 키·타일 단추
//   preview.Tick(platform::MonotonicNanoseconds());    // 셸 프레임마다
//   preview.Detach();
class HapticPreview final {
public:
    HapticPreview(Allocator& allocator, SharedPtr<InputGamepadLink> link) noexcept;

    // extensions와 notifications는 Detach까지 산다.
    void Attach(ShellExtensions& extensions, EditorNotifications& notifications) noexcept;
    // 멈추고 놓는다.
    void Detach() noexcept;

    // effect를 처음부터 재생한다. 재생하던 것은 멈춘다.
    void Play(AssetId effect) noexcept;
    void Stop() noexcept;
    // effect가 재생 중이면 멈추고 아니면 재생한다.
    void Toggle(AssetId effect) noexcept;

    // nowNanoseconds는 단조 시계의 지금이다. 앞 Tick부터 흐른 만큼 나아간다.
    void Tick(uint64 nowNanoseconds) noexcept;
    // 앱이 뒤로 가면 멈춘다. 패드를 쥔 채 두지 않는다.
    void SetForeground(bool isForeground) noexcept;
    // Tryout이 시작하면 멈추고, 끝날 때까지 재생하지 않는다.
    void SetTryoutRunning(bool isRunning) noexcept;

    bool IsPlaying(AssetId effect) const noexcept {
        return !effect.IsNull() && player_.PlayingEffect() == effect.value;
    }

    // 재생하는 효과다. 없으면 null이다.
    AssetId Playing() const noexcept {
        return AssetId{player_.PlayingEffect()};
    }

private:
    // effect의 지금 값을 커브 에셋까지 풀어 읽는다.
    Result<void> Load(AssetId effect, input::HapticEffect& values) noexcept;
    void Report(AssetId effect, ErrorCode error, const Text& reason) noexcept;

    Allocator& allocator_;
    HapticPreviewPlayer player_;
    ShellExtensions* extensions_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    // 재생을 시작한 뒤 첫 Tick 전이면 0이다.
    uint64 lastTick_ = 0;
    bool isTryoutRunning_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
