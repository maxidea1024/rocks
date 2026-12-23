#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectRefs.h>
#include <UiWidget/Core/UserWidget.h>

namespace rocks {

class ObjectRegistry;

} // namespace rocks

namespace rocks::inventory_sample {

class InventoryViewModel;

} // namespace rocks::inventory_sample

namespace rocks::ui {

class WidgetTemplate;

} // namespace rocks::ui

namespace sandbox {

using namespace rocks;

// inventory 견본의 에셋 경로다(화면·입력 context는 UiInventorySampleTools InventorySampleAssets.h,
// 여는 액션은 UiSampleContent SandboxInputSample.h와 같다 — Sandbox는 에셋을 쓰는 Developer 모듈을
// 링크하지 않는다).
inline constexpr StringView SandboxInventoryScreenPath = "/Game/Ui/W_Inventory";
inline constexpr StringView SandboxInventoryOpenActionPath = "/Game/Input/IA_SandboxInventory";
// 견본 항목 수다(목록이 보이는 만큼만 엔트리를 만드는 것을 보인다).
inline constexpr uint32 SandboxInventoryItemCount = 10000;
// inventory가 열린 동안 키보드 동작 표시줄의 항목 수다(사용, 보기 전환, 뒤로).
inline constexpr usize SandboxInventoryActionCount = 3;

// Sandbox HUD가 여는 inventory 견본이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.07-Uh3Design.ko.md 53.7.5절 6항 d — UH3e4). 쿠킹된 화면 에셋을 미리 Compile하고(엔트리 에셋
// 포함) 입력 context를 상주시킨다. 처음 열 때 화면과 1만 항목 ViewModel을 만들고, 닫은 뒤 다시 열면
// 같은 화면을 쓴다(수량과 보기가 남고, 고른 항목은 목록 Element와 함께 사라져 첫 항목부터다 — UE
// UListView와 같다).
//
// 사용 예(SandboxGameHud):
//   auto ready = inventory.Prepare(manager, required);       // 프레임 밖(동기 로드)
//   ...
//   (void)inventory.Open(objects, screensHandle);            // HUD 화면 스택에 올린다
//   ...
//   inventory.Release(objects);                              // HUD를 뗀 뒤, HUD 트리를 놓기 전
//
// 수명: manager는 Release까지, objects(엔진 Registry)는 이 객체보다 오래 산다. 스레드: 게임 lane.
class SandboxInventory {
public:
    explicit SandboxInventory(Allocator& allocator) noexcept;
    ~SandboxInventory() noexcept;
    SandboxInventory(const SandboxInventory&) = delete;
    SandboxInventory& operator=(const SandboxInventory&) = delete;

    // 에셋을 찾아 화면을 Compile하고 입력 에셋을 잡는다. 거짓이면 쿠킹에 견본이 없다(required가
    // 아니면 Info, required면 Error와 NotFound). 오류(Error 로그와 함께): 로드·Compile의 오류.
    // 프레임 실행 중에는 부르지 않는다(동기 로드 — AssetManager::LoadBlocking).
    Result<bool> Prepare(AssetManager& manager, bool required) noexcept;

    // Prepare가 참이었는지다.
    bool IsReady() const noexcept {
        return static_cast<bool>(template_);
    }

    // 여는 입력 액션이다(준비 전이면 null id).
    AssetId OpenAction() const noexcept {
        return openAction_;
    }

    // stack(ScreenStackWidget)에 화면을 올린다. 화면은 stack을 바깥 객체로 만들어 그 트리의 글꼴
    // 서비스와 플레이어를 쓴다. 오류: 준비 전 NotReady, 이미 열려 있으면 AlreadyExists, 만들기·
    // 올리기의 오류.
    Result<void> Open(ObjectRegistry& objects, ObjectHandle stack) noexcept;

    // 만든 화면이다(연 적이 없으면 빈 handle).
    ObjectHandle Screen() const noexcept {
        return screen_.Handle();
    }

    // 만든 화면·ViewModel과 잡은 에셋을 놓는다(두 번 불러도 된다).
    void Release(ObjectRegistry& objects) noexcept;

private:
    // 화면과 ViewModel을 만들어 잇는다.
    Result<void> Create(ObjectRegistry& objects, ObjectHandle stack) noexcept;

    Allocator& allocator_;
    SharedPtr<const ui::WidgetTemplate> template_;
    AssetId openAction_{};
    // 화면이 활성인 동안 플레이어에 넣는 입력 context다(Screen::SetInputMapping은 로드하지 않는다).
    AssetLease contextLease_;
    RootRef<ui::UserWidget> screen_;
    RootRef<inventory_sample::InventoryViewModel> model_;
};

} // namespace sandbox
