#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <InputActions/InputKey.h>
#include <UiScreens/ScreenInputDevice.h>
#include <UiWorld/InputIcon.h>

namespace rocks {

class AssetLease;
class AssetManager;
struct InputIconSlot;

// 입력 아이콘 자료를 엔진 수명 동안 상주시키고 key → 아이콘을 찾는다(UE
// UCommonInputPlatformSettings 의 ControllerData 조회 — Docs/Design/UiToolkit 51.7절 UG3a 4–6항).
//
// - 지연 시작: 첫 FindIcon이나 첫 OnFrameBegin에서 설정(InputIconSettings — 설정 문맥이 없거나
//   InputIconSettings가 등록되지 않았으면 기본값과 Warning 한 번)의 iconSets 경로를
//   GameViewportUiSubsystem::InputAssets()로 요청한다(막지 않는다). 매니저가 없으면 Warning 한
//   번이고 매니저가 생기는 OnFrameBegin에 읽는다. 시험·도구는 AddIconSet으로 직접 넣는다.
// - 경로가 매니페스트에 없거나, 형식이 InputIconSet이 아니거나, 로드가 실패하면 Error 한 번 뒤 그
//   항목을 기다리지 않는다. 준비되면 자료 진단을 Warning으로 남기고 OnIconsChanged를 알린다.
// - 설정 문맥의 InputIcons 절이 바뀌면 다음 OnFrameBegin에서 목록을 다시 만든다(새 자료가 준비되는
//   동안은 옛 목록과 AddIconSet 자료가 답하고, 다 준비되면 옛 목록을 놓는다). 다시 읽기가 끝나기
//   전에 또 오면 답하던 옛 목록은 그대로 두고 준비 전 목록만 버린다. CVar `ui.input.show_keys`가
//   바뀌어도 OnIconsChanged를 알린다.
//
// 등록은 InputIconSubsystemType()으로 한다(EngineAssets·GameViewportUi를 선택 의존으로 둔다).
//
// 사용 예(ActionIconWidget이 장치에 맞는 아이콘을 찾는다):
//   const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType(),
//       MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi"),
//       InputIconSubsystemType()};
//   auto* icons = engine.GetSubsystem<InputIconSubsystem>();
//   auto icon = icons->FindIcon(keys, device->Device(), device->GamepadName());
//   if (!icon) { collapse(); }  // NotReady면 OnIconsChanged에 다시 본다
//
// 수명: BeginShutdown이 lease·티켓·설정 구독을 놓는다(모든 Subsystem의 BeginShutdown이 어느
// Deinitialize보다 먼저라 목록 순서와 상관없이 EngineAssetsSubsystem 정리 전이다). 준비 callback은
// 엔진 allocator로 만들어지므로, 엔진보다 오래 사는 매니저(SetInputAssets)는 남은 callback을 엔진
// allocator가 살아 있는 동안 Pump하거나 파괴해야 한다. 스레드: 게임 스레드 전용이다.
class ROCKS_UIWORLD_API InputIconSubsystem final : public EngineSubsystem {
public:
    InputIconSubsystem() noexcept;
    ~InputIconSubsystem() noexcept override;

    Result<void> Initialize(Engine& engine) noexcept override;
    void OnFrameBegin(Engine& engine) noexcept override;
    void BeginShutdown(Engine& engine) noexcept override;
    void Deinitialize(Engine& engine) noexcept override;

    // keys(장치 하나의 key — 보통 첫 key 하나, 묶음 동작은 여러 개)에 맞는 아이콘이다. 설정 순서로
    // 장치가 같고(패드면 패드 이름도 ASCII 대소문자 무시로 같은) 준비된 자료의 첫 성공이다.
    // 오류: Initialize 전·keys 없음 InvalidArgument, 종료 시작 뒤 ShuttingDown, 처음 맞는 자료보다
    // 앞 자료가 아직 준비되지 않았으면 NotReady(OnIconsChanged에 다시 본다), 모두 끝났는데 없으면
    // NotFound(그 key 묶음·장치·패드 이름마다 Warning 한 번 — 부르는 쪽은 진단하지 않는다), 그림이
    // 에셋이 아니면 TypeMismatch.
    Result<InputIcon> FindIcon(Span<const input::InputKey> keys, ui::ScreenInputDevice device,
                               StringView gamepadName) noexcept;

    // 자료 목록·준비 상태·키 보이기가 바뀌면 알린다(다시 찾으라는 뜻). 게임 스레드, OnFrameBegin·
    // AssetManager Pump 안에서 온다.
    MulticastDelegate<void()>& OnIconsChanged() noexcept;

    // CVar `ui.input.show_keys`다(UE CommonInput.ShowKeys — 거짓이면 아이콘 위젯이 모두 접힌다).
    bool ShowKeys() const noexcept;

    // 이미 쥔 아이콘 자료를 설정 목록 뒤에 더한다(시험·도구 — 경로 없이). 지연 시작을 먼저 한다.
    // 자료는 다음 설정 다시 읽기 때 사라지지 않는다. 오류: Initialize 전 InvalidArgument, 빈
    // lease StaleHandle, 종료 시작 뒤 ShuttingDown, 형식이 InputIconSet이 아니면 TypeMismatch,
    // 할당 실패.
    Result<void> AddIconSet(AssetManager& assets, AssetLease&& lease) noexcept;

    // 기다리는 자료 수다(시험 — 0이면 모두 준비되었거나 실패했다).
    usize PendingIconSets() const noexcept;

private:
    struct State;

    void Start() noexcept;
    void Rebuild() noexcept;
    // serial 자료의 요청이 끝났다(AssetManager Pump 안 — 다시 읽기로 버린 요청이면 놓기만 한다).
    void OnIconSetReady(uint64 serial, Result<AssetLease> lease) noexcept;
    // 준비된 lease의 장치·패드 이름을 읽고 진단을 남긴 뒤 slot에 쥔다.
    Result<void> Adopt(InputIconSlot& slot, AssetLease&& lease) noexcept;
    // list에서 맞는 첫 아이콘이다(없으면 NotFound). waitForPending이면 맞는 자료 앞의 준비 전
    // 자료가 NotReady다(아니면 건너뛴다 — 옛 목록).
    Result<InputIcon> FindIn(Array<UniquePtr<InputIconSlot>>& list,
                             Span<const input::InputKey> keys, ui::ScreenInputDevice device,
                             StringView gamepadName, bool waitForPending) noexcept;
    // 자료·티켓·설정 구독을 놓는다(BeginShutdown·Deinitialize — 두 번째부터는 아무것도 안 한다).
    void Release() noexcept;

    UniquePtr<State> state_;
};

// InputIconSubsystem 등록 정보다. EngineAssetsSubsystem·GameViewportUiSubsystem을 선택 의존으로
// 두어 그 뒤에 만들고 먼저 정리한다(목록에 없어도 된다).
ROCKS_UIWORLD_API EngineSubsystemType InputIconSubsystemType() noexcept;

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::InputIconSubsystem, ROCKS_UIWORLD_API)
