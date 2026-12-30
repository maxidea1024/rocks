#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Object/NativeClass.h>
#include <Object/ObjectHandle.h>
#include <UiWidget/Core/UserWidget.h>

namespace rocks {

class TypeRegistry;
class World;

} // namespace rocks

// Sandbox 월드 패널 견본이다(`--world-panel` — Docs/Design/UiToolkit/53-Ut6Completion/
// 53.11-Uh6Design.ko.md 53.11.7절 UH6e4). 게임 맵의 카메라 앞에 떠 있는 패널 하나이고, 제목, 램프,
// 단추, 누른 횟수가 있다. 단추를 누를 때마다 램프가 빨강과 초록을 오간다. 마우스는 게임 화면 입력이
// 광선으로 패널에 전달한다(WorldWidgetComponent::SetReceiveHardwareInput).
namespace sandbox {

using namespace rocks;

// 패널의 위젯이다. 트리는 OnInitializeTree가 코드로 짓는다. 글자는 셰이퍼가 온 뒤
// 화면을 처음 만들 때 더한다. 글꼴을 읽지 못한 실행에는 글자가 없다.
//
// 스레드: 게임 lane이다.
class SandboxWorldPanel final : public ui::UserWidget {
    ROCKS_NATIVE_TYPE(SandboxWorldPanel, rocks::ui::UserWidget, 0x3b7f0c52e81d4a96ull,
                      0x94c2d5e7061fab38ull)

public:
    explicit SandboxWorldPanel(Allocator& allocator) noexcept;

    // 단추를 누른 횟수다.
    uint32 Presses() const noexcept {
        return presses_;
    }

protected:
    Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept override;
    void OnPreConstruct() noexcept override;

private:
    // 단추 클릭 — 횟수를 올리고 램프 색과 횟수 글자를 바꾼다(실패는 Error 로그).
    void Press() noexcept;
    Result<void> ShowPresses() noexcept;
    // 제목, 누른 횟수, 단추의 글자를 더한다.
    Result<void> AddTexts() noexcept;

    ObjectRegistry* objects_ = nullptr;
    ObjectHandle lamp_{};
    ObjectHandle button_{};
    // 횟수 글자다. 글자를 더하기 전에는 null이다.
    ObjectHandle count_{};
    uint32 presses_ = 0;
};

// 자체 검사가 읽는 패널 상태다. 자리는 게임 화면 픽셀이다.
struct SandboxWorldPanelState {
    // 단추와 램프 가운데의 화면 자리다.
    Vec2 button{};
    Vec2 lamp{};
    uint32 presses = 0;
};

// 패널 위젯 클래스를 엔진 TypeRegistry에 등록한다(ui::UserWidget 등록 뒤 —
// EngineConfig::registerTypes). 오류: RegisterNativeClass의 오류.
Result<void> RegisterSandboxWorldPanel(TypeRegistry& types) noexcept;

// 패널을 world의 원점에서 +X를 보는 카메라 앞 왼쪽에 놓고 그 WorldWidgetComponent를 돌려준다.
// 위젯은 컴포넌트가 시작할 때 만들어진다. 오류: Actor나 컴포넌트를 만들지 못함.
Result<ObjectHandle> SpawnSandboxWorldPanel(World& world) noexcept;

// 패널이 장면에 보일 준비가 끝났으면 state를 채우고 참이다. 준비는 그림이 그려졌고, 면이 장면에
// 있고, 첫 플레이어의 시점이 정해졌고, 장면이 에셋을 기다리는 프리미티브가 없는 것이다.
//   panel: SpawnSandboxWorldPanel의 값이다.
bool ReadSandboxWorldPanel(World& world, ObjectHandle panel,
                           SandboxWorldPanelState& state) noexcept;

} // namespace sandbox
