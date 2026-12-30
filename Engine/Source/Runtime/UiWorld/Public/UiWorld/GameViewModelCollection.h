#pragma once

#include <Gameplay/GameInstance.h>
#include <Core/TypeKey.h>
#include <Object/ObjectRefs.h>
#include <UiWidget/ViewModel/ViewModelCollection.h>

namespace rocks {

class Engine;

// 게임의 전역 ViewModel 모음이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md
// 53.5.1절 6·10항 — UE UMVVMGameSubsystem). 호스트가 GameInstanceConfig에 넣는다. Initialize가
// 엔진 Registry에 ViewModelCollection 하나를 만들어 쥐고 GameViewportUiSubsystem에 알린다 —
// viewport에 붙는 화면은 모음이 없으면 이것을 받아 생성 방식 GlobalCollection 정의가 여기서
// 찾는다. Deinitialize가 알림을 거두고 모음을 놓는다. viewport Subsystem이 없으면(헤드리스) 모음만
// 만들고 화면에 주지 않는다(코드가 SetViewModelCollection으로 직접 줄 수 있다).
//
// 사용 예:
//   auto* models = GetGameInstanceSubsystem<GameViewModelCollection>(world);
//   auto collection = objects.ResolveForWrite<ui::ViewModelCollection>(access,
//   models->Collection()); (void)collection.Value().Get().Value()->Add(objects, partyType, "Party",
//   party);
//
// 스레드: 엔진 게임 스레드 전용이다.
class ROCKS_UIWORLD_API GameViewModelCollection final : public GameInstanceSubsystem {
public:
    // 모음을 만들고 viewport Subsystem에 알린다. 다른 GameInstance가 이미 알렸으면 알리지 않고
    // Warning이다. 오류: 모음 생성 오류.
    Result<void> Initialize(GameInstance& instance) noexcept override;
    void Deinitialize(GameInstance& instance) noexcept override;

    // 엔진 Registry의 ViewModelCollection handle이다. Initialize 전·Deinitialize 뒤는 빈
    // handle이다.
    ObjectHandle Collection() const noexcept;

private:
    Engine* engine_ = nullptr;
    RootRef<ui::ViewModelCollection> collection_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::GameViewModelCollection, ROCKS_UIWORLD_API)
