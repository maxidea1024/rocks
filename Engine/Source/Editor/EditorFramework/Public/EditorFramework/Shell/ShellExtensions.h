#pragma once

#include <EditorFramework/Panels/PanelDrawer.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetEditorListener.h>
#include <EditorFramework/Shell/AssetPickerExtension.h>
#include <EditorFramework/Shell/AssetPreSaveExtension.h>
#include <EditorFramework/Shell/CommandletExtension.h>
#include <EditorFramework/Shell/ElementHelpExtension.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/PathPickerExtension.h>
#include <EditorFramework/Shell/ReferenceViewerExtension.h>
#include <EditorFramework/Shell/ShellEngineContext.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <EditorFramework/Shell/ShellFrameExtension.h>
#include <EditorFramework/Shell/ActiveViewportExtension.h>
#include <EditorFramework/Shell/TextPickerExtension.h>
#include <EditorFramework/Shell/TryoutExtension.h>
#include <EditorFramework/Shell/UnsavedWorkExtension.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>
#include <EditorFramework/Thumbnails/AssetThumbnailStage.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetPreSaveHooks.h>
#include <EditorBackend/InlineObjects/InlineObjectInitializers.h>
#include <EditorFramework/Shell/InlineObjectInitializerExtension.h>

namespace rocks::ui {

class Application;
class CommandList;

} // namespace rocks::ui

namespace rocks::editor {

class EditorAssetSession;
class ShellSceneRendering;
class ShellTryoutHost;

// 확장 패널의 기본 배치 자리다(셸이 기본 배치를 만들 때 쓴다 — Docs/Design/RocksStrata 20장
// STD32: 기본 배치를 바꾸면 셸 배치 판을 올린다).
struct PanelPlacement {
    // 붙일 패널 ID다(비면 독 영역에 따로 연다).
    StringView relativeTo{};
    // Center는 relativeTo와 같은 탭 묶음이다.
    ui::DockSide side = ui::DockSide::Center;
    float share = 0.5f;
    // 참이면 relativeTo 대신 독 영역 가장자리 side에 붙인다(지금 배치 전체 옆 — UE 기본 배치의
    // 오른쪽 기둥, 20.9절). side는 Center가 아니다.
    bool edge = false;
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
// Inspector 2–4). drawer.id가 있으면 셸이 상태 표시줄 서랍도 단다(20.10절 STD163 — UE Content
// Drawer, 서랍 내용은 같은 내용 함수로 따로 만든다). transient면 배치 파일로 열린 채 되살아나지
// 않는다(51장 51.7절 — 편집 모드처럼 실행마다 처음 상태로 돌아가는 것의 패널. 닫힌 자리는 남는다).
struct PanelExtension {
    PanelDesc panel{};
    PanelPlacement placement{};
    ModuleLease lease{};
    PanelSelfCheck selfCheck{};
    bool openOnRegister = true;
    PanelDrawer drawer{};
    bool transient = false;
};

// 기능 모듈이 부품 갤러리 패널(ToolParts — STD12)에 다는 쪽이다(Docs/Design/RocksStrata 29장
// ST6e1). 문자열(id·owner)은 등록을 놓을 때까지 산다(모듈 상수). 표시 이름은 Text(보통 Loc)이고
// 등록부가 쥔다. makeContent는 그 쪽을
// 고를 때 부른다(패널과 같은 PanelContext). lease·selfCheck는 패널 확장과 같다(selfCheck는 셸
// self-test가 쪽을 골라 만든 내용으로 부른다 — 없어도 된다).
struct GalleryPageExtension {
    StringView id{};
    Text displayName{};
    StringView owner{};
    PanelContentFactory makeContent{};
    ModuleLease lease{};
    PanelSelfCheck selfCheck{};
};

// 갤러리 쪽 목록이 바뀌면(등록·놓기) 알림을 받는 쪽이다(부품 갤러리 패널 내용). 소유 스레드에서
// 부른다.
class ShellGalleryListener {
public:
    virtual void OnGalleryPagesChanged() noexcept = 0;

protected:
    ~ShellGalleryListener() = default;
};

// 셸 확장 등록부다(22.2절 STD46 — EditorShell::Extensions()). 기능 모듈이 Startup에서 패널 확장을
// 등록하고 토큰을 쥔다. 셸은 실행할 때 확장을 패널 등록부에 올리고(Attach — 기본 배치 자리에 연다),
// 실행 중 등록된 확장은 바로 올린다. 토큰을 놓으면 그 패널을 닫고 등록부·확장 목록에서 뺀다.
// 등록부 항목의 내용 함수는 이 등록부 중계다(뺀 확장은 NotFound). 부품 갤러리 쪽(29장 ST6e1)도
// 여기에 등록하고 같은 토큰으로 놓는다(갤러리 패널이 목록을 읽고 알림을 받는다). 소유 스레드에서만
// 쓴다.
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

    // 패널을 연다(이미 열렸으면 앞으로 — 메뉴 항목이 쓴다, 31장 세부 13). 오류: 셸에 붙기 전
    // NotReady, 그 밖은 패널 등록부 Open의 오류(모르는 id NotFound).
    Result<void> OpenPanel(StringView id) noexcept;
    // 열린 패널을 닫는다(OpenPanel의 짝 — self-test가 연 패널을 되돌린다, Docs/Design/RocksStrata
    // 41장 41.4절 7). 오류: 셸에 붙기 전 NotReady, 그 밖은 패널 등록부 Close의 오류.
    Result<void> ClosePanel(StringView id) noexcept;

    // 패널을 닫거나 연다(상태 표시줄 단추 — RocksStrata 20.13절 10). 지금 보고 있는 자리에 열려
    // 있으면 닫고, 닫혔거나 다른 탭 뒤거나 다른 창에 있으면 앞으로 낸다. 오류는
    // OpenPanel·ClosePanel과 같다.
    Result<void> TogglePanel(StringView id) noexcept;
    // 패널의 내용이 어느 창에 보이는지다. 닫혔거나 다른 탭 뒤에 있거나 셸에 붙기 전이면 거짓이다.
    bool IsPanelShown(StringView id) const noexcept;

    // 열린 탭의 이름을 바꾼다(51장 51.7절 — 편집 모드 이름). Window 메뉴의 이름은 그대로다. 닫혔다
    // 다시 열려도 남는다. 빈 title이면 등록한 이름으로 돌아간다. 오류: 셸에 붙기 전 NotReady, 그
    // 밖은 패널 등록부 SetTitle의 오류.
    Result<void> SetPanelTitle(StringView id, Text&& title) noexcept;

    // 셸 재료다(패널 내용 함수가 PanelContext로 받는 것과 같다 — 패널 없이 셸 재료가 필요한 기능
    // 모듈이 쓴다, 51장 51.4절). 셸에 붙기 전과 Detach 뒤는 null이다. 쥐지 말고 쓸 때마다 묻는다.
    const PanelServices* Services() const noexcept;

    // 셸 실행이 끝나기 직전 알림이다(Detach 맨 앞 — 패널, 창, 셸 재료, 레벨 세션이 모두 살아 있다).
    // 셸 재료를 쥔 모듈이 여기서 놓는다.
    MulticastDelegate<void()>& OnDetaching() noexcept {
        return detaching_;
    }

    // transient 패널을 모두 닫는다(셸 — 배치를 되살린 뒤와 끝낼 때 저장하기 전).
    void CloseTransientPanels() noexcept;

    // 주 창 어디서나 듣는 명령 목록을 더한다(51장 51.6절 — 초점이 받지 않은 키). 셸이 실행 중이면
    // 바로 듣고, 아니면 창에 붙을 때부터다. 토큰을 놓으면 뗀다. 목록의 명령 셋은 셸 명령
    // 등록부(EditorCommands::RegisterSet)에 따로 올린다 — 이 토큰을 그 토큰보다 먼저 놓는다. 오류:
    // 빈 목록 InvalidArgument, 같은 목록 AlreadyExists, 할당 실패.
    Result<ShellExtensionToken> RegisterWindowCommands(SharedPtr<ui::CommandList> commands,
                                                       ModuleLease lease) noexcept;

    // 셸 실행이 주 창에 명령 목록을 건다(Detach가 뗀다 — app은 그때까지 산다). scope가 있으면 그
    // 요소가 보일 때만 듣는다(레벨 탭 내용 — Docs/Design/RocksStrata 43.4.4절 STD394). 나중에 더한
    // 목록도 같다. 더하지 못한 목록은 Error 로그와 함께 빠진다.
    void AttachWindowCommands(ui::Application& app,
                              const SharedPtr<ui::Element>& scope = {}) noexcept;

    // 셸 재시작 동작이다(31장 세부 14 c3 — 저장 물음 뒤 같은 인자로 다시 띄우고 닫는다).
    using RestartAction = Delegate<Result<void>()>;

    // Strata 재시작을 요청한다(설정 화면 Restart Now — UE FUnrealEdMisc::RestartEditor). 오류: 셸
    // 재시작 동작이 붙기 전 NotReady, 그 밖은 동작의 오류(실행 경로 없음 Unsupported).
    Result<void> RequestRestart() noexcept;

    // 셸 실행이 재시작 동작을 단다(Detach가 뗀다).
    void AttachRestart(RestartAction&& restart) noexcept;

    // 셸 그래프 편집 기반을 건다(Docs/Design/MaterialEditor 5.8절 ME1c 세부 8 — 셸 RunWindows가
    // 걸고 Detach가 비운다). 편집기 모듈은 Shutdown에서 Graphs()가 있을 때만(셸이 살아 있을 때)
    // 자기 등록부의 그래프 세션을 닫는다. graphs는 Detach까지 산다.
    void AttachGraphEditing(GraphEditing* graphs) noexcept {
        graphs_ = graphs;
    }

    // 셸 그래프 편집 기반이다(셸이 걸기 전이나 Detach 뒤면 null).
    GraphEditing* Graphs() const noexcept {
        return graphs_;
    }

    // 셸 에셋 세션을 건다(Docs/Design/MaterialEditor 5.8절 ME1d 세부 1 — 셸 RunWindows가 걸고
    // Detach가 비운다). 편집기 모듈의 종류 만드는 함수(AssetCreator)가 새 에셋을 만들 때 쓴다.
    // session은 Detach까지 산다.
    void AttachAssetSession(EditorAssetSession* session) noexcept {
        assetSession_ = session;
    }

    // 셸 에셋 세션이다(셸이 걸기 전이나 Detach 뒤면 null).
    EditorAssetSession* AssetSession() const noexcept {
        return assetSession_;
    }

    // 기능 모듈의 Engine이 셸과 나눌 것을 건다(셸 RunWindows가 걸고 Detach가 비운다).
    void AttachEngineContext(const ShellEngineContext& context) noexcept {
        engineContext_ = context;
    }

    // 셸이 건 엔진 재료다(걸기 전이나 Detach 뒤면 모두 null).
    const ShellEngineContext& EngineContext() const noexcept {
        return engineContext_;
    }

    // 셸의 Tryout을 건다(셸 RunWindows가 걸고 null로 뗀다). host는 뗄 때까지 산다.
    void AttachTryout(ShellTryoutHost* host) noexcept {
        tryoutHost_ = host;
    }

    // 셸의 Tryout이다(걸기 전이나 뗀 뒤면 null). Detach와 무관하다.
    ShellTryoutHost* Tryout() const noexcept {
        return tryoutHost_;
    }

    // 셸의 장면 렌더 서비스를 건다(장치를 연 셸 실행이나 장면을 그리는 명령이 걸고 null로 뗀다).
    // scenes는 뗄 때까지 산다.
    void AttachScenes(ShellSceneRendering* scenes) noexcept {
        scenes_ = scenes;
    }

    // 셸의 장면 렌더 서비스다(걸기 전이나 뗀 뒤, 장치가 없는 명령이면 null). Detach와 무관하다.
    ShellSceneRendering* Scenes() const noexcept {
        return scenes_;
    }

    // 셸 실행이 확장을 panels에 올리고 기본 배치 자리에 연다(셸 기본 패널을 연 뒤). 순서는 배치
    // 기준 순이다(relativeTo가 다른 확장이면 그 확장 뒤 — 모듈 시작 순서와 무관, 순환이면 등록이
    // 가장 앞선 하나를 올려 끊는다). 등록 실패는 Error와 그 확장만 빠진다(나머지는 계속). 배치
    // 자리(relativeTo)가 열려 있지 않으면 Warning과 따로 연다. drawers가 있으면 서랍이 있는 확장의
    // 서랍을 단다(실패는 Error — 패널은 남는다). drawers는 서랍 자리 목록의 첫 자리다(주 창 — 이미
    // AttachDrawerHost로 붙었으면 첫 자리로 옮긴다). panels·drawers는 Detach까지 산다.
    void Attach(PanelRegistry& panels, PanelDrawerHost* drawers = nullptr) noexcept;

    // 서랍 자리 목록의 index 번째 자리다(시험 — 범위 밖이면 null).
    const PanelDrawerHost* DrawerHostAt(usize index) const noexcept {
        return index < drawerHosts_.Size() ? drawerHosts_[index] : nullptr;
    }

    // 서랍 자리를 더한다(Docs/Design/MaterialEditor 5.7절 ME1b3a 세부 1 — 에셋 편집기 창 서랍).
    // 올라간 확장의 서랍을 모두 달고(실패는 그 서랍만 Error), 뒤에 올라가는 확장도 단다. 확장을
    // 풀면 모든 자리에서 뗀다. host는 DetachDrawerHost나 Detach까지 산다. 오류: 같은 자리 두 번
    // AlreadyExists, 할당 실패.
    Result<void> AttachDrawerHost(PanelDrawerHost& host) noexcept;
    // 자리에서 확장 서랍을 모두 떼고 목록에서 뺀다. 목록에 없으면 아무것도 하지 않는다(Detach가
    // 목록을 비운 뒤 — 셸 끝에는 확장 Detach가 창보다 먼저다).
    void DetachDrawerHost(PanelDrawerHost& host) noexcept;

    // 붙은 서랍 자리 수다(주 창 포함 — 시험·self-test).
    usize DrawerHostCount() const noexcept {
        return drawerHosts_.Size();
    }

    // 셸 실행이 끝날 때 모든 자리에서 서랍을 떼고(자리 목록을 비운다) 등록부·재시작 동작과
    // 끊는다(등록부보다 먼저).
    void Detach() noexcept;

    // 셸 self-test: 확장 패널마다 기본 배치 자리(Center면 relativeTo와 같은 탭 묶음)에 있는지 보고,
    // 앞으로 해(내용을 만든다) 그 selfCheck를 부른다. 열지 않는 확장(openOnRegister 거짓)은
    // 등록부에 있고 닫혀 있는지 보고, selfCheck가 있으면 등록부 Open(메뉴 항목과 같은 길)으로 열어
    // 부른 뒤 탭을 닫는다. 붙지 않았거나 패널이 열리지 않았거나(열지 않는 확장은
    // 열렸거나) 자리가 다르면 Error와 거짓이다. 모두 통과하면 참이다. context는 selfCheck에
    // 넘긴다(panels가 비었으면 붙은 등록부를 채운다).
    bool RunSelfChecks(ui::DockManager& area, const PanelSelfCheckContext& context) noexcept;
    // 열린 확장 패널 하나의 selfCheck를 다시 부른다(Docs/Design/RocksStrata 42.9절 6 — 셸
    // self-test가 레벨을 연 상태에서 레벨 viewport를 본다). context는 그대로 넘긴다(panels도
    // 부르는 쪽이 채운다). 붙지 않았거나, 모르는 id거나, selfCheck가 없거나, 닫혀 있으면 Error와
    // 거짓이다.
    bool RunSelfCheck(StringView id, const PanelSelfCheckContext& context) noexcept;
    // RunSelfChecks가 지금 검사 중인 패널 내용이다(그 밖에는 null). 셸 캡처가 이 내용이 든 창을
    // 찍는다(새 창에 열린 패널 — 20.12절 STD167).
    const ui::Element* CheckSubject() const noexcept {
        return checkSubject_;
    }

    // 부품 갤러리 쪽을 등록한다(29장 ST6e1 — 셸 실행 여부와 무관하게 바로 목록에 들고 갤러리
    // 알림을 부른다). 토큰을 놓으면 목록에서 빼고 알린다. 오류: 빈 id·표시 이름·내용 함수 없음
    // InvalidArgument, 같은 id의 쪽 AlreadyExists, 할당 실패.
    Result<ShellExtensionToken> RegisterGalleryPage(GalleryPageExtension&& page) noexcept;

    usize GalleryPageCount() const noexcept {
        return pages_.Size();
    }

    // index번째 쪽의 ID·표시 이름이다(등록 순서 — 범위 밖이면 빈 값). 이름은 등록한 Text 자신이다
    // (쪽을 놓을 때까지 산다).
    StringView GalleryPageIdAt(usize index) const noexcept;
    const Text& GalleryPageNameAt(usize index) const noexcept;

    // id 쪽의 내용을 만든다(등록 중계 — 뺀 쪽은 NotFound, 그 밖은 내용 함수 오류).
    Result<SharedPtr<ui::Element>> MakeGalleryPage(StringView id,
                                                   const PanelContext& context) noexcept;

    // id 쪽의 selfCheck를 content로 부른다(없으면 참, 모르는 id는 Error와 거짓).
    bool RunGalleryPageCheck(StringView id, ui::Element& content,
                             const PanelSelfCheckContext& context) noexcept;

    // 갤러리 쪽 목록 알림을 받는다(같은 것 두 번은 AlreadyExists, 할당 실패). 받는 쪽은 놓기 전에
    // RemoveGalleryListener를 부른다(모르는 것은 무시).
    Result<void> AddGalleryListener(ShellGalleryListener& listener) noexcept;
    void RemoveGalleryListener(ShellGalleryListener& listener) noexcept;

    // 일반 에셋 창의 내용 공장을 등록한다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.10절 3 —
    // 하나). 토큰을 놓으면 알림 쪽(SetAssetDetailsListener)을 먼저 부르고 공장(그 lease)을 놓는다.
    // 오류: 공장 없음 InvalidArgument, 이미 있음 AlreadyExists.
    Result<ShellExtensionToken> RegisterAssetDetails(AssetDetailsExtension&& extension) noexcept;

    bool HasAssetDetails() const noexcept {
        return details_.make.IsBound();
    }

    // 등록한 공장으로 창 내용을 만든다(등록 중계 — content.lease에 확장 lease 사본을 넣는다).
    // 오류: 공장 없음 NotFound, 공장이 빈 element를 돌려줌 InvalidArgument, 그 밖은 공장의 오류.
    Result<AssetDetailsContent> MakeAssetDetails(const AssetDetailsArgs& args) noexcept;

    // 공장이 빠지기 직전 알림을 받는 쪽이다(셸 에셋 창 하나 — null이면 뗀다). 받는 쪽은 이
    // 등록부보다 먼저 null로 뗀다.
    void SetAssetDetailsListener(AssetDetailsListener* listener) noexcept {
        detailsListener_ = listener;
    }

    // type 에셋의 편집기를 등록한다(Docs/Design/MaterialEditor 5.7절 — 타입마다 하나, 셸 에셋
    // 편집기 host가 정확한 타입으로 찾는다). 토큰을 놓으면 알림 쪽(SetAssetEditorListener)을 먼저
    // 부르고 등록(그 lease)을 놓는다. 오류: 빈 type·공장 없음·이름 규칙 밖(영문자·숫자 1–52바이트,
    // 예약 이름 GenericAssetEditor)·빈 표시 이름·창 크기 0 InvalidArgument, 같은 type·같은 이름
    // AlreadyExists, 할당 실패.
    Result<ShellExtensionToken> RegisterAssetEditor(TypeId type, AssetEditorDesc&& desc) noexcept;

    // 여러 타입이 나눠 쓰는 편집기 하나를 등록한다(텍스처 종류 다섯이 Texture Editor 하나를 연다 —
    // Docs/Design/TextureEditor.ko.md 7.3절). 이름·메뉴·툴바·배치 파일도 하나다. types는 복사한다.
    // 토큰을 놓으면 types를 한 번에 알린다. 오류: types가 비었거나 같은 타입이 두 번
    // InvalidArgument, 타입 하나라도 편집기가 이미 있음 AlreadyExists, 그 밖은 위와 같다.
    //
    // 사용 예:
    //   const TypeId types[] = {ObjectTypeIdOf<Texture2D>(), ObjectTypeIdOf<TextureCube>()};
    //   auto token = extensions.RegisterAssetEditor(types, {.name = "TextureEditor", …});
    Result<ShellExtensionToken> RegisterAssetEditor(Span<const TypeId> types,
                                                    AssetEditorDesc&& desc) noexcept;

    // type에 정확히 등록된 편집기의 이름이다(없으면 빈 값 — 이름은 등록을 놓을 때까지 산다).
    StringView AssetEditorName(TypeId type) const noexcept;
    // type 편집기의 표시 이름이다(없으면 null — 등록을 놓을 때까지 산다).
    const Text* AssetEditorDisplayName(TypeId type) const noexcept;
    // type 편집기의 배치 판이다(없으면 0).
    uint32 AssetEditorLayoutVersion(TypeId type) const noexcept;
    // type 편집기의 첫 창 크기다(없으면 거짓). 둘 다 0이면 작업 영역으로 정한다(AssetEditorDesc).
    bool AssetEditorWindowSize(TypeId type, uint32& width, uint32& height) const noexcept;

    // type 편집기로 창 내용을 만든다(등록 중계 — content.lease에 등록 lease 사본을 넣는다). 오류:
    // 등록 없음 NotFound, 공장이 빈 element를 돌려줌 InvalidArgument(release는 부른다), 그 밖은
    // 공장의 오류.
    Result<AssetEditorContent> MakeAssetEditor(TypeId type, const AssetEditorArgs& args) noexcept;
    // type 편집기의 self-test 내용 검사를 부른다(content는 그 편집기 창 내용). 편집기 등록이
    // 없으면 Error와 거짓, 검사가 없으면 참(할 것이 없다)이다.
    bool RunAssetEditorSelfCheck(TypeId type, ui::Element& content,
                                 const PanelSelfCheckContext& context) const noexcept;
    // type 편집기의 self-test가 볼 에셋을 만든다(AssetEditorDesc::makeSample). 오류: 편집기
    // 등록이나 그 함수가 없음 NotFound, 만드는 함수의 오류.
    Result<AssetId> MakeAssetEditorSample(TypeId type,
                                          const AssetEditorSampleArgs& args) const noexcept;

    // 편집기 등록이 빠지기 직전 알림을 받는 쪽이다(셸 에셋 편집기 host 하나 — null이면 뗀다).
    // 받는 쪽은 이 등록부보다 먼저 null로 뗀다.
    void SetAssetEditorListener(AssetEditorListener* listener) noexcept {
        editorListener_ = listener;
    }

    // 에셋 선택기 공장을 등록한다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.13절 4 — 하나).
    // 토큰을 놓으면 공장(그 lease)을 놓는다 — 이미 만든 선택기는 lease 사본으로 코드를 보존한다.
    // 오류: 공장 없음 InvalidArgument, 이미 있음 AlreadyExists.
    Result<ShellExtensionToken> RegisterAssetPicker(AssetPickerExtension&& extension) noexcept;

    bool HasAssetPicker() const noexcept {
        return picker_.make.IsBound();
    }

    // 등록한 공장으로 선택기를 만든다(args.lease에 확장 lease 사본을 넣는다). 오류: 공장 없음
    // NotFound, 공장이 빈 element를 돌려줌 InvalidArgument, 그 밖은 공장의 오류.
    Result<SharedPtr<ui::Element>> MakeAssetPicker(AssetPickerArgs args,
                                                   AssetPickerConfig&& config) noexcept;

    // 경로 선택기 공장을 등록한다(Docs/Design/RocksStrata/38-StartupLevel.ko.md 세부 5 — 하나).
    // 토큰을 놓으면 공장(그 lease)을 놓는다 — 이미 만든 선택기는 lease 사본으로 코드를 보존한다.
    // 오류: 공장 없음 InvalidArgument, 이미 있음 AlreadyExists.
    Result<ShellExtensionToken> RegisterPathPicker(PathPickerExtension&& extension) noexcept;

    bool HasPathPicker() const noexcept {
        return pathPicker_.make.IsBound();
    }

    // 등록한 공장으로 경로 선택기를 만든다(args.lease에 확장 lease 사본을 넣는다). 오류: 공장 없음
    // NotFound, 공장이 빈 element를 돌려줌 InvalidArgument, 그 밖은 공장의 오류.
    Result<SharedPtr<ui::Element>> MakePathPicker(AssetPickerArgs args,
                                                  PathPickerConfig&& config) noexcept;

    // Reference Viewer 열기를 등록한다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.14절 4 —
    // 하나). 토큰을 놓으면 함수(그 lease)를 놓는다. 오류: 함수 없음 InvalidArgument, 이미 있음
    // AlreadyExists.
    Result<ShellExtensionToken>
    RegisterReferenceViewer(ReferenceViewerExtension&& extension) noexcept;

    bool HasReferenceViewer() const noexcept {
        return referenceViewer_.show.IsBound();
    }

    // assets를 뿌리로 Reference Viewer를 보인다. 오류: 등록 없음 NotFound, 빈 목록
    // InvalidArgument, 그 밖은 등록한 함수의 오류.
    Result<void> ShowReferences(Span<const AssetId> assets) noexcept;

    // 에셋 타입의 저장 전 hook을 등록한다(Docs/Design/MaterialEditor 5.4절 — 셸 에셋 편집 기반이
    // AssetPreSave() 테이블로 부른다). 토큰을 놓으면 hook(그 lease)을 놓는다. 오류: 빈 type·hook
    // 없음 InvalidArgument, 같은 type AlreadyExists, 할당 실패.
    Result<ShellExtensionToken> RegisterAssetPreSave(AssetPreSaveExtension&& extension) noexcept;

    // 저장 전 hook 테이블이다(셸 에셋 편집 기반이 쥔다 — 이 등록부와 같은 수명).
    const AssetPreSaveHooks& AssetPreSave() const noexcept {
        return preSaveHooks_;
    }

    // 새 안쪽 객체를 고치는 함수를 등록한다. 셸의 에셋 편집 기반이 만들기와 복제 뒤에 부른다.
    // 토큰을 놓으면 뗀다. 오류: 빈 type이나 묶이지 않은 함수 InvalidArgument, 같은 type
    // AlreadyExists, 할당 실패.
    Result<ShellExtensionToken>
    RegisterInlineObjectInitializer(InlineObjectInitializerExtension&& extension) noexcept;

    // 안쪽 객체 초기화 함수의 테이블이다(이 등록부와 같은 수명).
    const InlineObjectInitializers& InlineInitializers() const noexcept {
        return inlineInitializers_;
    }

    // 창 없이 부를 명령을 등록한다(Docs/Design/RocksStrata 55장 — `--run=<이름>`). 토큰을 놓으면
    // 명령(그 lease)을 놓는다. 오류: 이름 규칙 위반이나 함수 없음 InvalidArgument, 같은 이름
    // AlreadyExists, 할당 실패.
    Result<ShellExtensionToken> RegisterCommandlet(CommandletExtension&& extension) noexcept;

    bool HasCommandlet(StringView name) const noexcept;

    // name 명령이 장면을 그리는가다(CommandletExtension::needsScene — 없는 이름은 거짓).
    bool CommandletNeedsScene(StringView name) const noexcept;

    // name 명령이 멈추라는 요청을 스스로 묻는가다(CommandletExtension::stopsOnRequest — 없는 이름은
    // 거짓).
    bool CommandletStopsOnRequest(StringView name) const noexcept;

    usize CommandletCount() const noexcept {
        return commandlets_.Size();
    }

    // index번째 명령의 이름이다(등록 순서 — 범위 밖이면 빈 값).
    StringView CommandletNameAt(usize index) const noexcept;

    // name 명령을 부른다. 오류: 없는 이름 NotFound, 그 밖은 명령의 오류. 명령 안에서 명령을
    // 등록하거나 놓지 않는다.
    Result<int32> RunCommandlet(StringView name, ShellCommandletContext& context,
                                Span<const StringView> arguments) noexcept;

    // 에셋 타입들의 썸네일 그리는 법을 등록한다(Docs/Design/RocksStrata 52장 STD344 — 타입마다
    // 하나). types는 복사한다. 토큰을 놓으면 등록(그 lease)을 놓는다 — 이미 만든 일감은 lease
    // 사본으로 코드를 보존한다. 오류: types가 비었거나 빈 타입·같은 타입이 두 번이거나 함수 없음
    // InvalidArgument, 타입 하나라도 이미 있음 AlreadyExists, 할당 실패.
    Result<ShellExtensionToken>
    RegisterAssetThumbnail(Span<const TypeId> types, AssetThumbnailExtension&& extension) noexcept;

    // type에 정확히 등록한 썸네일이다(없으면 null — 등록을 놓을 때까지 산다).
    const AssetThumbnailExtension* FindAssetThumbnail(TypeId type) const noexcept;

    // 장면으로 그리는 썸네일의 무대를 만드는 법을 등록한다(52.4절 3 — 하나). 토큰을 놓으면 등록을
    // 놓는다. 오류: 함수 없음 InvalidArgument, 이미 있음 AlreadyExists.
    Result<ShellExtensionToken>
    RegisterAssetThumbnailStage(AssetThumbnailStageExtension&& extension) noexcept;

    // 등록한 무대다(없으면 null — 등록을 놓을 때까지 산다).
    const AssetThumbnailStageExtension* FindAssetThumbnailStage() const noexcept {
        return stageHandle_ != 0 ? &thumbnailStage_ : nullptr;
    }

    // 썸네일이나 무대 등록이 바뀔 때마다 오른다(썸네일 서비스가 그림을 다시 고른다).
    uint64 AssetThumbnailRevision() const noexcept {
        return thumbnailRevision_;
    }

    // 프레임마다 할 일을 등록한다(설명은 ShellFrameExtension). 셸에 붙어 있을 때 토큰을 놓으면
    // detach를 먼저 부른다. 오류: 빈 owner·update 없음 InvalidArgument, 할당 실패.
    Result<ShellExtensionToken> RegisterFrameExtension(ShellFrameExtension&& extension) noexcept;

    // 붙어 있으면 프레임 확장의 update를 등록 순서로 부른다(셸 프레임 갱신이 부른다).
    void TickFrameExtensions() noexcept;
    // 붙어 있고 프레임이 필요한 확장이 있는지다(셸 백그라운드 갱신이 묻는다).
    bool FrameExtensionsNeedFrames() const noexcept;

    // 화면 요소를 설명할 쪽을 등록한다(설명은 ElementHelpExtension). 오류: 빈 owner·함수 없음
    // InvalidArgument, 할당 실패.
    Result<ShellExtensionToken> RegisterElementHelp(ElementHelpExtension&& extension) noexcept;

    // 화면 요소를 설명할 쪽이 있는지다.
    bool HasElementHelp() const noexcept {
        return !elementHelp_.IsEmpty();
    }

    // 처음 등록한 쪽에 묻는다(셸 — 없으면 아무것도 하지 않는다).
    void ExplainElement(const ElementHelpSubject& subject) noexcept;

    // 저장하지 않은 일을 등록한다(설명은 UnsavedWorkExtension — 에디터가 끝나기 전에 셸이 묻는다).
    // 오류: 빈 owner나 함수 없음 InvalidArgument, 할당 실패.
    Result<ShellExtensionToken> RegisterUnsavedWork(UnsavedWorkExtension&& extension) noexcept;

    // after 번호 뒤에 등록한 것 가운데 물을 말이 있는 첫 등록의 번호다(처음은 0을 넘긴다, 없으면
    // 0이다). 셸의 끝내기 물음이 부른다.
    uint64 NextUnsavedWork(uint64 after) const noexcept;

    // 번호의 등록이다(놓았으면 null). 다음 등록이나 놓기까지 산다.
    const UnsavedWorkExtension* FindUnsavedWork(uint64 handle) const noexcept;

    // 화면에서 고른 문구를 받을 쪽을 등록한다(설명은 TextPickerExtension — 하나). 토큰을 놓으면
    // 함수(그 lease)를 놓는다. 오류: 빈 owner나 함수 없음 InvalidArgument, 이미 있음 AlreadyExists.
    Result<ShellExtensionToken> RegisterTextPicker(TextPickerExtension&& extension) noexcept;

    bool HasTextPicker() const noexcept {
        return textPicker_.pick.IsBound();
    }

    // 등록한 쪽에 고른 문구를 넘긴다. 등록이 없으면 Info 로그만 남긴다. 셸의 창 집합이 부른다.
    void PickText(const TextPick& pick) const noexcept;

    // 지금 레벨 viewport를 알리는 쪽을 등록한다(설명은 ActiveViewportExtension — 하나만). 오류: 빈
    // owner·renderTarget InvalidArgument, 이미 있음 AlreadyExists.
    Result<ShellExtensionToken>
    RegisterActiveViewport(ActiveViewportExtension&& extension) noexcept;
    // 지금 레벨 viewport의 렌더 타깃이다(등록이나 열린 viewport가 없으면 NoUiTexture).
    ui::UiTextureId ActiveViewportTarget() const noexcept;
    // 지금 레벨 viewport가 보이는 그림의 시점이다(등록이나 열린 viewport가 없으면 빈 값).
    // viewport가 다른 탭에 가려져 있어도 안다.
    Optional<SceneViewCamera> ActiveViewportShownCamera() const noexcept;

    // 지금 레벨 viewport의 카메라를 view에 채운다(ActiveViewportExtension::camera). 등록이나 열린
    // viewport가 없으면 거짓이다.
    bool ReadActiveViewportCamera(render::ViewDesc& view) const noexcept;

    // Tryout 세션마다 할 일을 등록한다(설명은 TryoutExtension). 다음 세션부터 들어간다. 토큰을
    // 놓으면 이 확장이 든 도는 세션을 먼저 끝낸다(ending이 온 뒤 Engine이 없다). Tryout 프레임이나
    // 알림 안에서 놓으면 세션은 다음 셸 프레임에 끝나고 ending은 오지 않는다(Error 로그).
    // 오류: 빈 owner나 할 일 없음(subsystem, started, ending 모두 비었음) InvalidArgument, 같은
    // subsystem이 이미 있음 AlreadyExists, 할당 실패.
    Result<ShellExtensionToken> RegisterTryoutExtension(TryoutExtension&& extension) noexcept;

    usize TryoutExtensionCount() const noexcept {
        return tryouts_.Size();
    }

    // index번째 Tryout 확장의 번호다(등록 순서, 범위 안이어야 한다). FindTryoutExtension에 넘긴다.
    uint64 TryoutExtensionHandleAt(usize index) const noexcept {
        return tryouts_[index].handle;
    }

    // 번호의 Tryout 확장이다. 등록을 놓았으면 null이다.
    SharedPtr<const TryoutExtension> FindTryoutExtension(uint64 handle) const noexcept;

private:
    friend class ShellExtensionToken;

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : drawerHosts(allocator) {
        }

        uint64 handle = 0;
        PanelExtension extension;
        // 패널 등록부에 이 확장으로 올라갔는지다(Attach에서 등록이 실패한 확장 — 셸 패널과 같은 id
        // — 은 거짓이라 놓아도 등록부를 건드리지 않는다).
        bool published = false;
        // 이 확장의 서랍을 단 자리들이다(MaterialEditor 5.7절 ME1b3a 세부 1).
        Array<PanelDrawerHost*> drawerHosts;
        // Attach가 아직 올리지 않았는지다(배치 기준 순서 — 22장 22.4절 4).
        bool attachPending = false;
    };

    struct PageEntry {
        uint64 handle = 0;
        GalleryPageExtension page;
    };

    // 에셋 편집기 등록 하나다(이름은 복사해 쥔다).
    struct EditorEntry {
        explicit EditorEntry(Allocator& allocator) noexcept : types(allocator), name(allocator) {
        }

        uint64 handle = 0;
        Array<TypeId> types;
        String name;
        AssetEditorDesc desc;
    };

    // 창 명령 목록 하나다. lease를 앞에 둔다 — 목록(모듈의 동작)이 먼저 부서진다.
    struct WindowCommandsEntry {
        uint64 handle = 0;
        ModuleLease lease;
        SharedPtr<ui::CommandList> commands;
    };

    // 저장 전 hook 등록 하나다(테이블 토큰과 모듈 lease). 멤버는 선언의 역순으로 부서지므로 lease를
    // token 앞에 둔다 — token(테이블의 hook Delegate)이 먼저 부서지고 그 뒤 lease가 모듈을 놓는다.
    struct PreSaveEntry {
        uint64 handle = 0;
        ModuleLease lease;
        AssetPreSaveToken token;
    };

    // 안쪽 객체 초기화 등록 하나다. 테이블에서 뗀 뒤 lease를 놓는다.
    struct InlineInitializerEntry {
        uint64 handle = 0;
        uint64 tableHandle = 0;
        ModuleLease lease;
    };

    // 명령 등록 하나다.
    struct CommandletEntry {
        uint64 handle = 0;
        CommandletExtension extension;
    };

    // 썸네일 등록 하나다.
    struct ThumbnailEntry {
        explicit ThumbnailEntry(Allocator& allocator) noexcept : types(allocator) {
        }

        uint64 handle = 0;
        Array<TypeId> types;
        AssetThumbnailExtension extension;
    };

    // 프레임 확장 등록 하나다.
    struct FrameEntry {
        uint64 handle = 0;
        ShellFrameExtension extension;
    };

    // 저장하지 않은 일의 등록 하나다.
    struct UnsavedEntry {
        uint64 handle = 0;
        UnsavedWorkExtension extension;
    };

    // 화면 요소를 설명할 쪽의 등록 하나다.
    struct ElementHelpEntry {
        uint64 handle = 0;
        ElementHelpExtension extension;
    };

    struct TryoutEntry {
        uint64 handle = 0;
        // 알림을 부르는 동안 등록이 바뀌어도 남도록 나눠 쥔다.
        SharedPtr<const TryoutExtension> extension;
    };

    void Release(uint64 handle) noexcept;
    // 안쪽 객체 초기화 등록 at번째를 뗀다.
    void ReleaseInlineInitializer(usize at) noexcept;
    // handle이 명령 등록이면 놓고 참이다(ShellExtensionsCommandlets.cpp).
    bool ReleaseCommandlet(uint64 handle) noexcept;
    // handle이 창 명령이면 창에서 떼고 놓은 뒤 참이다.
    bool ReleaseWindowCommands(uint64 handle) noexcept;
    // handle이 Tryout 확장이면 세션을 끝낸 뒤 놓고 참이다.
    bool ReleaseTryout(uint64 handle) noexcept;
    Entry* FindHandle(uint64 handle) noexcept;
    PageEntry* FindPage(StringView id) noexcept;
    const EditorEntry* FindEditor(TypeId type) const noexcept;
    // handle이 편집기 등록이면 알림 뒤 놓고 참이다(ShellExtensionsAssetEditors.cpp).
    bool ReleaseEditor(uint64 handle) noexcept;
    // handle이 썸네일 등록이면 놓고 참이다(ShellExtensionsAssetThumbnails.cpp).
    bool ReleaseThumbnail(uint64 handle) noexcept;
    // entry를 panels_에 올리고 기본 배치 자리에 연다.
    Result<void> Publish(Entry& entry) noexcept;
    // entry의 배치 기준(relativeTo)이 Attach가 아직 올리지 않은 다른 확장인지다.
    bool WaitsForPendingTarget(const Entry& entry) const noexcept;
    // 그 기준 확장이다(없으면 null).
    const Entry* PendingTargetOf(const Entry& entry) const noexcept;
    // 기다리는 기준을 따라가면 entry로 돌아오는지다(배치 순환 — Attach가 하나씩 끊는다).
    bool InPendingPlacementCycle(const Entry& entry) const noexcept;
    // entry의 서랍을 host에 단다·뗀다(서랍이 없거나 이미 달았거나 달지 않았으면 아무것도 하지
    // 않는다). AddDrawers·RemoveDrawers는 모든 자리다.
    void AddDrawer(Entry& entry, PanelDrawerHost& host) noexcept;
    void RemoveDrawer(Entry& entry, PanelDrawerHost& host) noexcept;
    void AddDrawers(Entry& entry) noexcept;
    void RemoveDrawers(Entry& entry) noexcept;
    // 닫혀 있는 entry 패널을 등록부로 열어(닫힌 자리나 새 창) selfCheck를 부른 뒤
    // 닫는다(self-test).
    bool CheckClosedExtension(const Entry& entry, const PanelSelfCheckContext& context) noexcept;
    void NotifyGallery() noexcept;

    Allocator& allocator_;
    Array<UniquePtr<Entry>> entries_;
    Array<UniquePtr<PageEntry>> pages_;
    Array<ShellGalleryListener*> galleryListeners_;
    PanelRegistry* panels_ = nullptr;
    // 서랍 자리 목록이다(첫 자리는 Attach의 주 창 자리 — 에셋 편집기 창이 더한다).
    Array<PanelDrawerHost*> drawerHosts_;
    const ui::Element* checkSubject_ = nullptr;
    // 에셋 세부 공장과 그 토큰 handle이다(없으면 0).
    AssetDetailsExtension details_{};
    uint64 detailsHandle_ = 0;
    AssetDetailsListener* detailsListener_ = nullptr;
    // 에셋 편집기 등록과 알림 쪽이다.
    Array<UniquePtr<EditorEntry>> editors_;
    AssetEditorListener* editorListener_ = nullptr;
    // 에셋 선택기 공장과 그 토큰 handle이다(없으면 0).
    AssetPickerExtension picker_{};
    uint64 pickerHandle_ = 0;
    // 경로 선택기 공장과 그 토큰 handle이다(없으면 0).
    PathPickerExtension pathPicker_{};
    uint64 pathPickerHandle_ = 0;
    // Reference Viewer 열기와 그 토큰 handle이다(없으면 0).
    ReferenceViewerExtension referenceViewer_{};
    uint64 referenceViewerHandle_ = 0;
    // 화면에서 고른 문구를 받을 쪽이다(하나).
    TextPickerExtension textPicker_{};
    uint64 textPickerHandle_ = 0;
    ActiveViewportExtension activeViewport_{};
    uint64 activeViewportHandle_ = 0;
    RestartAction restart_{};
    // 창 명령 목록과 그것을 건 주 창이다(AttachWindowCommands — Detach가 비운다).
    Array<WindowCommandsEntry> windowCommands_;
    ui::Application* commandWindow_ = nullptr;
    WeakPtr<ui::Element> commandScope_;
    MulticastDelegate<void()> detaching_;
    // 셸 그래프 편집 기반이다(AttachGraphEditing — Detach가 비운다).
    GraphEditing* graphs_ = nullptr;
    // 셸 에셋 세션이다(AttachAssetSession — Detach가 비운다).
    EditorAssetSession* assetSession_ = nullptr;
    ShellEngineContext engineContext_;
    // 저장 전 hook 테이블과 그 등록이다(등록이 표보다 먼저 부서진다 — 선언 순서).
    AssetPreSaveHooks preSaveHooks_;
    Array<PreSaveEntry> preSaves_;
    InlineObjectInitializers inlineInitializers_;
    Array<InlineInitializerEntry> inlineEntries_;
    // 썸네일 등록과 그 변경 수다.
    Array<UniquePtr<ThumbnailEntry>> thumbnails_;
    AssetThumbnailStageExtension thumbnailStage_{};
    // 무대 등록의 handle이다(0이면 등록이 없다).
    uint64 stageHandle_ = 0;
    uint64 thumbnailRevision_ = 0;
    // 프레임 확장이다(등록 순서).
    Array<FrameEntry> frames_;
    // 저장하지 않은 일이다(등록 순서 — 번호가 커지는 순서와 같다).
    Array<UnsavedEntry> unsaved_;
    Array<ElementHelpEntry> elementHelp_;
    Array<CommandletEntry> commandlets_;
    // Tryout 확장이다(등록 순서).
    Array<TryoutEntry> tryouts_;
    ShellTryoutHost* tryoutHost_ = nullptr;
    ShellSceneRendering* scenes_ = nullptr;
    uint64 nextHandle_ = 1;
};

} // namespace rocks::editor
