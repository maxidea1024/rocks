#pragma once

#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks::editor {

// 확장 패널의 기본 배치 자리다(셸이 기본 배치를 만들 때 쓴다 — Docs/Design/RocksStrata 20장
// STD32: 기본 배치를 바꾸면 셸 배치 판을 올린다).
struct PanelPlacement {
    // 붙일 패널 ID다(비면 독 영역에 따로 연다).
    StringView relativeTo{};
    // Center는 relativeTo와 같은 탭 묶음이다.
    ui::DockSide side = ui::DockSide::Center;
    float share = 0.5f;
};

// 셸 self-test가 부르는 확장 패널 검사다(Docs/Design/RocksStrata 22.4절 6). content는 그 패널이
// 만든 내용, context는 검사 문맥(버려도 되는 프로젝트인지 — 23장 23.5절 세부 6)이다. 실패한
// 검사마다 Error 로그를 남기고 거짓을 돌려준다.
using PanelSelfCheck = Delegate<bool(ui::Element&, const PanelSelfCheckContext&)>;

// 기능 모듈이 등록하는 패널 확장이다(22.2절 STD46). panel의 문자열(id·표시 이름·owner)은 등록을
// 놓을 때까지 산다(모듈 상수). lease는 등록한 모듈의 코드 lease다(ModuleStartContext::Lease 사본 —
// 등록이 남은 동안 내용 함수 코드를 보존한다). selfCheck는 없어도 된다(열지 않는 확장은 셸 검사가
// 처음 닫혀 있는지만 보고 selfCheck를 부르지 않는다). openOnRegister가 거짓이면 등록부에만 올리고
// 열지 않는다(22.4절 4 — 사용자가 Window 메뉴로 연다, UE 기본 배치 밖의 탭 spawner처럼: 예
// Inspector 2–4).
struct PanelExtension {
    PanelDesc panel{};
    PanelPlacement placement{};
    ModuleLease lease{};
    PanelSelfCheck selfCheck{};
    bool openOnRegister = true;
};

// 셸 확장 등록부다(22.2절 STD46 — EditorShell::Extensions()). 기능 모듈이 Startup에서 패널 확장을
// 등록하고 토큰을 쥔다. 셸은 실행할 때 확장을 패널 등록부에 올리고(Attach — 기본 배치 자리에 연다),
// 실행 중 등록된 확장은 바로 올린다. 토큰을 놓으면 그 패널을 닫고 등록부·확장 목록에서 뺀다.
// 등록부 항목의 내용 함수는 이 등록부 중계다(뺀 확장은 NotFound). 소유 스레드에서만 쓴다.
//
// 사용 예(기능 모듈 Startup):
//   auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
//   auto token = shell->Extensions().RegisterPanel(
//       {.panel = {.id = "AssetBrowser",
//                  .displayName = Loc("AssetBrowser.Panel.Name", "Asset Browser"),
//                  .owner = "AssetBrowser",
//                  .makeContent = PanelContentFactory::CreateLambda(...)},
//        .placement = {.relativeTo = "OutputLog"},
//        .lease = context.Lease()});
//   // Shutdown: token_.Reset();
class ROCKS_EDITORFRAMEWORK_API ShellExtensions {
public:
    explicit ShellExtensions(Allocator& allocator) noexcept;
    ~ShellExtensions() noexcept;
    ShellExtensions(const ShellExtensions&) = delete;
    ShellExtensions& operator=(const ShellExtensions&) = delete;

    // 패널 확장을 등록한다(셸이 실행 중이면 바로 패널 등록부에 올리고 연다). 오류: 빈 id·표시
    // 이름·내용 함수 없음 InvalidArgument, 같은 id AlreadyExists, 할당 실패, 실행 중이면 등록부
    // Register의 오류.
    Result<ShellExtensionToken> RegisterPanel(PanelExtension&& extension) noexcept;

    usize PanelCount() const noexcept {
        return entries_.Size();
    }

    // index번째 확장 패널 ID다(등록 순서).
    StringView PanelIdAt(usize index) const noexcept;

    // 셸 실행이 확장을 panels에 올리고 기본 배치 자리에 연다(셸 기본 패널을 연 뒤). 등록 실패는
    // Error와 그 확장만 빠진다(나머지는 계속). 배치 자리(relativeTo)가 열려 있지 않으면 Warning과
    // 따로 연다. panels는 Detach까지 산다.
    void Attach(PanelRegistry& panels) noexcept;

    // 셸 실행이 끝날 때 등록부와 끊는다(등록부보다 먼저).
    void Detach() noexcept;

    // 셸 self-test: 확장 패널마다 기본 배치 자리(Center면 relativeTo와 같은 탭 묶음)에 있는지 보고,
    // 앞으로 해(내용을 만든다) 그 selfCheck를 부른다. 열지 않는 확장(openOnRegister 거짓)은
    // 등록부에 있고 닫혀 있는지만 본다. 붙지 않았거나 패널이 열리지 않았거나(열지 않는 확장은
    // 열렸거나) 자리가 다르면 Error와 거짓이다. 모두 통과하면 참이다. context는 selfCheck에
    // 넘긴다(panels가 비었으면 붙은 등록부를 채운다).
    bool RunSelfChecks(ui::DockManager& area, const PanelSelfCheckContext& context) noexcept;

private:
    friend class ShellExtensionToken;

    struct Entry {
        uint64 handle = 0;
        PanelExtension extension;
        // 패널 등록부에 이 확장으로 올라갔는지다(Attach에서 등록이 실패한 확장 — 셸 패널과 같은 id
        // — 은 거짓이라 놓아도 등록부를 건드리지 않는다).
        bool published = false;
    };

    void Release(uint64 handle) noexcept;
    Entry* FindHandle(uint64 handle) noexcept;
    // entry를 panels_에 올리고 기본 배치 자리에 연다.
    Result<void> Publish(Entry& entry) noexcept;

    Allocator& allocator_;
    Array<UniquePtr<Entry>> entries_;
    PanelRegistry* panels_ = nullptr;
    uint64 nextHandle_ = 1;
};

} // namespace rocks::editor
