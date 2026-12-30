#pragma once

#include "SkyCarrierGraphicsOptions.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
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

// 화면 표시(OSD)의 값이다. 순서는 SkyCarrierGraphics.cpp의 OsdNames와 같다.
struct SkyCarrierOsd {
    enum Item : rocks::uint8 {
        FrameRate,
        FrameTime,
        Resolution,
        // 0 왼쪽 위, 1 오른쪽 위, 2 왼쪽 아래, 3 오른쪽 아래다.
        Corner,
        ItemCount
    };

    rocks::uint32 values[ItemCount] = {};
};

// 검증용 화면의 값이다. 순서는 SkyCarrierGraphics.cpp의 DebugNames와 같다.
struct SkyCarrierDebug {
    enum Item : rocks::uint8 {
        // 0–5는 렌더러의 보기 모드, 그 뒤는 아래 넷 가운데 보일 것이다.
        View,
        Polyte,
        Radia,
        DistanceField,
        PostProcess,
        // 1이면 장면을 경로 추적으로 그린다. 보기 모드와 따로 고른다.
        PathTracing,
        ItemCount
    };

    rocks::uint32 values[ItemCount] = {0, 1, 3, 1, 1, 0};
};

// 장면이 스스로 정한 후처리 값과 고른 값을 저장할 파일이다. 옵션창이 아무것도 고르지 않은 동안
// 무엇이 켜져 있는지 안다.
struct SkyCarrierGraphicsStart {
    const char* saveFile = "SkyCarrierGraphics.json";
    // post.gi(0 끔, 1 SVOTI, 2 Radia, 3 광선 추적)와 post.reflections(0 끔, 1 화면 공간, 2 Radia,
    // 3 광선 추적)다.
    float globalIllumination = 0.0f;
    float reflections = 1.0f;
};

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
                       screen::ScreenHost& screen,
                       const SkyCarrierGraphicsStart& start = {}) noexcept;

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
    // Commit한 설정이 아직 들어가지 않았는가다(다음 프레임의 Sync가 넣는다). 그동안 적용된 값은 옛
    // 값이라 창은 보이던 것을 그대로 둔다.
    bool IsApplying() const noexcept;

    // 적용된 줄이 하나라도 있는가다.
    bool HasChoices() const noexcept;
    // Commit하면 이 줄에 보이는 값이 바뀌는가다.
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
    // Commit한 뒤의 값에서 이 줄이 뜻을 갖는가다(SkyCarrierGraphicsOption::shownWhen). 거짓인 줄은
    // 창에 보이지 않는다.
    bool IsShown(rocks::usize option) const noexcept;
    // Commit한 뒤의 값에서 고를 수 있는 값인가다. 연결되지 않은 모니터와 조건
    // (SkyCarrierGraphicsChoice::offeredWhen)이 맞지 않는 값은 거짓이고 창은 그 값을 건너뛴다.
    bool IsOffered(rocks::usize option, rocks::usize choice) const noexcept;
    // 이 값의 조건(offeredWhen)을 초안에서 먼저 고른다. 조건이 없으면 아무것도 하지 않는다.
    void StageNeeds(rocks::usize option, rocks::usize choice) noexcept;
    // 창에 보일 이름을 text에 쓴다. 표의 이름에 이 실행에서만 아는 것을 더한다: 업스케일러의
    // 버전과, 화면 해상도 그대로 돌리는 품질 모드를 그 업스케일러가 부르는 이름(DLSS는 DLAA)이다.
    void WriteLabel(rocks::usize option, rocks::usize choice,
                    rocks::FixedStringBuilder& text) const noexcept;
    // 이 장치에서 쓸 수 없는 값이면 그 이유, 아니면 null이다.
    const char* Blocked(rocks::usize option, rocks::usize choice) const noexcept;

    // 사용자 폴더의 파일(SkyCarrierGraphicsStart::saveFile)에서 고른 값을 읽어 적용한다. 파일이
    // 없으면 아무것도 하지 않고, 읽지 못하면 Warning을 남긴다.
    void Load() noexcept;
    // 고른 값을 쓴다. 실행이 정상으로 끝날 때만 부른다: 멈추게 한 값이 다음 실행에 되살아나지
    // 않는다. 검증용 화면은 쓰지 않는다. 실패는 Warning이다.
    void Save() const noexcept;

    // 초당 프레임의 상한이다(0이면 없음).
    rocks::uint32 FrameLimit() const noexcept {
        return frameLimit_;
    }

    // 화면에 늘 보일 것이다.
    const SkyCarrierOsd& Osd() const noexcept {
        return osd_;
    }

private:
    static constexpr rocks::usize PostValueCount = 7;

    // name을 정하는 마지막 줄의 값이다. chosen에 그런 줄이 없으면 거짓이다.
    static bool FindValue(const rocks::int32 (&chosen)[SkyCarrierGraphicsOptionCount],
                          rocks::StringView name, rocks::StringView& value) noexcept;
    // Commit하면 name의 값이 바뀌는가다.
    bool IsPending(rocks::StringView name) const noexcept;
    // 적용된 값이 choice와 같은가다.
    bool Matches(const SkyCarrierGraphicsChoice& choice) const noexcept;
    bool Matches(rocks::StringView name, rocks::StringView value) const noexcept;
    // 적용된 name의 값이 value인가다. Matches와 달리 반사가 간접광을 따르는 것을 보지 않는다.
    bool Holds(rocks::StringView name, rocks::StringView value) const noexcept;
    // Commit한 뒤의 값이 choice와 같은가다.
    bool WillMatch(const SkyCarrierGraphicsChoice& choice) const noexcept;
    // Commit한 뒤 name의 값이 value인가다.
    bool WillMatch(rocks::StringView name, rocks::StringView value) const noexcept;
    // Commit한 뒤의 Holds다.
    bool WillHold(rocks::StringView name, rocks::StringView value) const noexcept;
    // 연결되지 않은 모니터가 아닌가다.
    bool IsConnected(rocks::usize option, rocks::usize choice) const noexcept;
    // conditions(빈칸으로 이은 `이름=값`과 `이름!=값`)가 Commit한 뒤의 값에서 모두 맞는가다.
    bool MeetsAll(rocks::StringView conditions) const noexcept;
    void Choose(rocks::usize option, rocks::usize choice) noexcept;
    // 적용할 줄의 설정과 후처리 값을 다시 쓴다.
    void Apply() noexcept;
    rocks::Result<void> ApplyPost() noexcept;
    void ApplyWindow(rocks::StringView name, rocks::StringView value) noexcept;
    void ApplyWindow(const SkyCarrierGraphicsChoice& choice) noexcept;
    // 고른 줄을 모두 로그에 남긴다: 다른 컴퓨터의 로그만으로 무엇을 켰는지 안다.
    void LogChoices() const noexcept;
    // 검증용 화면을 화면에 준다.
    void ApplyDebug() noexcept;
    // 창 모드와 크기를 적용한다. 크기는 픽셀이다.
    void ApplyDisplay() noexcept;
    // 고른 모니터로 옮긴다. 고르지 않았으면 시작한 모니터다.
    void ApplyMonitor() noexcept;
    // 초안이 지운 창의 값을 시작할 때의 값으로 돌린다. 창 모드나 크기가 지워지면
    // 참이다(ApplyDisplay가 돌린다).
    bool RestoreWindow() noexcept;
    void LinkDisplay(rocks::usize option) noexcept;
    // 업스케일과 맞지 않는 배율과 안티에일리어싱을 맞춘다.
    void LinkScaling() noexcept;
    // 첫 대입이 name인 줄이다. 표에 늘 있는 이름만 묻는다(없으면 Fatal).
    static rocks::int32 OptionOf(rocks::StringView name) noexcept;
    // choice가 name에 넣는 값이다. 넣지 않으면 거짓이다.
    static bool FindAssignment(const SkyCarrierGraphicsChoice& choice, rocks::StringView name,
                               rocks::StringView& value) noexcept;
    // 이 값 하나만 정하는 줄을 찾아 고른다.
    void DraftSingle(rocks::StringView name, rocks::StringView value) noexcept;
    // 고른 해상도를 초안에서 지운다.
    void DropSize() noexcept;
    // Commit한 뒤의 창 모드다.
    rocks::platform::WindowMode DraftMode() const noexcept;
    rocks::Result<void> SetWindowSize(rocks::uint32 width, rocks::uint32 height) noexcept;

    rocks::Allocator& allocator_;
    rocks::Engine& engine_;
    rocks::GameInstanceClient& client_;
    rocks::platform::Window& window_;
    screen::ScreenHost& screen_;
    const char* saveFile_;
    // 적용한 줄과 초안이다. 고르지 않은 줄은 Custom이다.
    rocks::int32 chosen_[SkyCarrierGraphicsOptionCount];
    rocks::int32 draft_[SkyCarrierGraphicsOptionCount];
    // 시작할 때의 값에 맞던 자리다. 초안이 지운 값이 무엇으로 돌아가는지 안다.
    rocks::int32 start_[SkyCarrierGraphicsOptionCount];
    // Stage가 다시 적용하려고 chosen_에서 뺀 자리다. 없으면 Custom이다.
    rocks::int32 repicked_[SkyCarrierGraphicsOptionCount];
    // 시작할 때의 render.ssr.quality다.
    rocks::StringView startScreenReflections_ = "3";
    // 후처리 값(PostNames 순서)과 옵션이 덮은 것이다.
    float post_[PostValueCount];
    float postStart_[PostValueCount];
    bool postChosen_[PostValueCount] = {};
    rocks::ObjectHandle postComponent_;
    // 시작할 때의 창이다.
    rocks::platform::WindowMode startMode_;
    rocks::uint32 startMonitor_ = 0;
    rocks::uint32 startWidth_ = 0;
    rocks::uint32 startHeight_ = 0;
    rocks::uint32 frameLimit_;
    SkyCarrierOsd osd_;
    // 검증용 화면과 시작할 때의 값이다.
    SkyCarrierDebug debug_;
    SkyCarrierDebug startDebug_;
    // 업스케일을 골랐는지다. 꺼도 렌더러의 값(업스케일러 0, 배율 100 %)은 내장 업스케일러의 100 %와
    // 같아 설정만으로는 가릴 수 없다.
    bool upscaling_ = false;
    bool startUpscaling_ = false;
    // Commit이 모니터를 옮겨야 하는지다: 사용자가 끌어 옮긴 창을 다른 값 때문에 되돌리지 않는다.
    bool movesMonitor_ = false;
    // 옵션이 창의 크기를 바꿨는지다. 바꾸지 않았으면 창이 기억한 자리로 돌아간다.
    bool sizedWindow_ = false;
};

} // namespace sandbox
