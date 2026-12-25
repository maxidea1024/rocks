#pragma once

#include "SkyCarrierGraphicsOptions.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectRefs.h>
#include <PlatformWindow/Window.h>

namespace rocks {

class Engine;
class GameInstanceClient;

} // namespace rocks

namespace sandbox {

namespace screen {

class ScreenHost;

} // namespace screen

// 그래픽스 옵션의 값을 읽고 바꾼다(Docs/Design/SkyCarrierDemo.ko.md "그래픽스 옵션"). 화면은
// SkyCarrierGraphicsMenu다. 고른 값은 초안에 모으고 Commit이 한꺼번에 적용한다: 값 하나마다 화면을
// 다시 만들지 않는다. 고른 줄만 기억하고, 적용할 때 고른 줄 전부를 표의 순서대로 다시 쓴다: 품질
// 묶음이 표의 맨 앞이라 따로 고른 줄이 묶음을 이긴다.
//
// 사용 예:
//   SkyCarrierGraphics graphics(allocator, engine, client, *window, *screenHost);
//   graphics.Load();
//   graphics.Stage(option, choice);   // 여러 줄을 고른 뒤
//   graphics.Commit();                // 한꺼번에 적용한다
//   ... engine.Run() ...
//   graphics.Save();
//
// 수명: 받은 넷은 이 객체보다 오래 산다. 엔진 Shutdown 전에 지운다. 스레드: 게임 lane.
class SkyCarrierGraphics final {
public:
    // 표에 맞는 값이 없다(시작 인자나 설정 파일로 준 값이다).
    static constexpr rocks::int32 Custom = -1;

    SkyCarrierGraphics(rocks::Allocator& allocator, rocks::Engine& engine,
                       rocks::GameInstanceClient& client, rocks::platform::Window& window,
                       screen::ScreenHost& screen) noexcept;

    // option(표의 자리)을 choice(그 줄의 자리)로 고른다. Commit 전에는 아무것도 바뀌지 않는다.
    void Stage(rocks::usize option, rocks::usize choice) noexcept;
    // 고른 것을 모두 지운다: Commit하면 시작할 때의 값으로 돌아간다.
    void StageReset() noexcept;
    // 초안을 적용한다. 설정은 다음 프레임부터 적용된다. 거부된 값은 Error를 남긴다.
    void Commit() noexcept;
    // 초안을 버리고 적용된 값으로 돌아간다.
    void Discard() noexcept;
    // Stage와 Commit을 이어 부른다.
    void Select(rocks::usize option, rocks::usize choice) noexcept;
    // StageReset과 Commit을 이어 부른다.
    void Reset() noexcept;

    // 적용된 줄이 하나라도 있는가다.
    bool HasChoices() const noexcept;
    // Commit하면 이 줄의 값이 바뀌는가다.
    bool IsPending(rocks::usize option) const noexcept;
    // Commit하면 바뀔 줄이 하나라도 있는가다.
    bool HasPending() const noexcept;
    // 지금 적용된 값에 맞는 자리다. 없으면 Custom이다.
    rocks::int32 Selected(rocks::usize option) const noexcept;
    // Commit한 뒤의 값에 맞는 자리다. 없거나 시작할 때의 값으로 돌아가면 Custom이다.
    rocks::int32 Shown(rocks::usize option) const noexcept;
    // 초안이 이 줄의 값을 하나라도 정하는가다(Shown이 Custom일 때 "사용자 값"과 "시작할 때의 값"을
    // 가른다).
    bool IsAssigned(rocks::usize option) const noexcept;
    // 이 장치에서 쓸 수 없는 값이면 그 이유, 아니면 null이다.
    const char* Blocked(rocks::usize option, rocks::usize choice) const noexcept;

    // 사용자 폴더의 SkyCarrierGraphics.json에서 고른 값을 읽어 적용한다. 파일이 없으면 아무것도
    // 하지 않고, 읽지 못하면 Warning을 남긴다.
    void Load() noexcept;
    // 고른 값을 쓴다. 실행이 정상으로 끝날 때만 부른다: 멈추게 한 값이 다음 실행에 되살아나지
    // 않는다. 실패는 Warning이다.
    void Save() const noexcept;

    // 초당 프레임의 상한이다(0이면 없음).
    rocks::uint32 FrameLimit() const noexcept {
        return frameLimit_;
    }

    // 프레임률을 늘 보일지다.
    bool ShowsFrameRate() const noexcept {
        return showRate_;
    }

private:
    static constexpr rocks::usize PostValueCount = 6;

    // name을 정하는 마지막 줄의 값이다. chosen에 그런 줄이 없으면 거짓이다.
    static bool FindValue(const rocks::int32 (&chosen)[SkyCarrierGraphicsOptionCount],
                          rocks::StringView name, rocks::StringView& value) noexcept;
    // Commit하면 name의 값이 바뀌는가다.
    bool IsPending(rocks::StringView name) const noexcept;
    // 적용된 값이 choice와 같은가다.
    bool Matches(const SkyCarrierGraphicsChoice& choice) const noexcept;
    bool Matches(rocks::StringView name, rocks::StringView value) const noexcept;
    // Commit한 뒤의 값이 choice와 같은가다.
    bool WillMatch(const SkyCarrierGraphicsChoice& choice) const noexcept;
    void Choose(rocks::usize option, rocks::usize choice) noexcept;
    // 적용할 줄의 설정과 후처리 값을 다시 쓴다.
    void Apply() noexcept;
    rocks::Result<void> ApplyPost() noexcept;
    void ApplyWindow(rocks::StringView name, rocks::StringView value) noexcept;
    void ApplyWindow(const SkyCarrierGraphicsChoice& choice) noexcept;
    // 창 모드와 크기를 적용한다.
    void ApplyDisplay() noexcept;
    // 초안이 지운 창의 값을 시작할 때의 값으로 돌린다. 창 모드나 크기가 지워지면
    // 참이다(ApplyDisplay가 돌린다).
    bool RestoreWindow() noexcept;
    void LinkDisplay(rocks::usize option) noexcept;
    // Commit한 뒤의 창 모드다.
    rocks::platform::WindowMode DraftMode() const noexcept;
    rocks::Result<void> SetWindowSize(rocks::uint32 width, rocks::uint32 height) noexcept;

    rocks::Allocator& allocator_;
    rocks::Engine& engine_;
    rocks::GameInstanceClient& client_;
    rocks::platform::Window& window_;
    screen::ScreenHost& screen_;
    // 적용한 줄과 초안이다. 고르지 않은 줄은 Custom이다.
    rocks::int32 chosen_[SkyCarrierGraphicsOptionCount];
    rocks::int32 draft_[SkyCarrierGraphicsOptionCount];
    // 후처리 값(PostNames 순서)과 옵션이 덮은 것이다.
    float post_[PostValueCount];
    bool postChosen_[PostValueCount] = {};
    rocks::ObjectHandle postComponent_;
    // 시작할 때의 창이다.
    rocks::platform::WindowMode startMode_;
    rocks::uint32 startWidth_ = 0;
    rocks::uint32 startHeight_ = 0;
    rocks::uint32 frameLimit_;
    bool showRate_ = false;
};

} // namespace sandbox
