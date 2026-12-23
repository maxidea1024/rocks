#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

// World의 자막을 게임 viewport에 그리는 Subsystem이다(Docs/Design/AudioSystem 3.59.4절 — UE
// USubtitlesSubsystem의 Widget 몫). SubtitleWorldSubsystem이 정한 자막 셋을 SubtitleWidget에
// 넣는다.
//
// viewport(GameViewportUiSubsystem)나 붙은 창이 없으면 아무것도 하지 않는다. 게임이 자막을 직접
// 그리려면 이 Subsystem을 끄지 않고 SubtitleWorldSubsystem::Visible을 읽으면 된다.
//
// 사용 예(실행 중 Widget 바꾸기):
//   auto* display = world.GetSubsystem<SubtitleDisplaySubsystem>();
//   (void)display->SetWidget(cinematicSubtitles.Handle());   // 떠 있는 자막도 옮긴다
//   (void)display->SetWidget({});                            // 설정의 Widget으로 돌아간다
//
// 스레드: World의 게임 스레드 전용이다.
namespace rocks {

class ROCKS_SUBTITLEUI_API SubtitleDisplaySubsystem final : public WorldSubsystem {
public:
    explicit SubtitleDisplaySubsystem(Allocator& allocator) noexcept;
    ~SubtitleDisplaySubsystem() override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "SubtitleDisplay"). SubtitleWorldSubsystem 뒤에
    // 만든다.
    static WorldSubsystemType Type() noexcept;

    // 쓸 Widget을 바꾼다(UE ReplaceWidget). widget은 엔진 Registry(Engine::Objects — World의
    // Registry가 아니다)의 SubtitleWidget(파생 포함)이고 viewport에 붙지 않은 것이어야 한다. 이
    // Subsystem이 강한 참조로 쥔다. 떠 있는 자막은 새 Widget으로 옮긴다. 빈 handle이면 설정
    // (SubtitleUiSettings::widget)의 Widget으로 돌아간다. 지금 쓰는 Widget을 다시 주면 아무것도
    // 하지 않는다. 오류: 화면이 없는 구성·World 종료 중 NotReady, SubtitleWidget이 아니면
    // TypeMismatch, 이미 다른 곳에 붙었거나 다른 World의 자막 화면이면 AlreadyExists, 낡은
    // handle은 Resolve 오류다. 이 오류들은 쓰던 Widget을 그대로 둔다. 바꾼 뒤 그리다 난 오류도
    // 돌려주지만 그때는 새 Widget을 계속 쥐고, 자막 목록이나 창이 바뀔 때 다시 해 본다.
    Result<void> SetWidget(ObjectHandle widget) noexcept;

    // 지금 viewport에 붙인 Widget이다. 아직 보일 자막이 없었거나 창이 없으면 빈 handle이다.
    ObjectHandle DisplayedWidget() const noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void OnWorldEndPlay(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // pause 중에도 불려 자막 끄기와 창 재부착을 반영한다.
    bool TickWhenPaused() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

private:
    struct State;

    void Release() noexcept;

    Allocator& allocator_;
    UniquePtr<State> state_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::SubtitleDisplaySubsystem, ROCKS_SUBTITLEUI_API)
