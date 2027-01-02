#pragma once

#include "ShellDrawers.h"
#include "ShellReadOnlyBadge.h"
#include "ShellMenuBar.h"
#include "ShellResources.h"
#include "ShellStatusBar.h"
#include "ShellAssetReimport.h"

#include <EditorFramework/Layouts/LayoutFile.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/ShellMenuToolBar.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetEditorListener.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/AssetKindToken.h>

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetEditingListener.h>
#include <Object/AssetId.h>
#include <PlatformWindow/Window.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;
class ConsoleSession;
class DockWindowController;
class DrawerBar;
class Element;
class Frame;
class HorizontalStack;
class MenuBuilder;
class MessageDialog;
class Overlay;
class SideDrawerArea;
class TextShaper;
class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks {
struct EditorApprovedDrop;
} // namespace rocks

namespace rocks::editor {

class AssetThumbnailService;
class ShellSideDrawer;
class AssetDocument;
class AssetKindRegistry;
class MenuRegistry;
class PanelRegistry;
class ShellAssetBrowsing;
class ShellAssetEditing;
class ShellAssetEvents;
class ShellAppliedEdits;
class ShellHostProfile;
class ShellMissingReferences;
class ShellExtensions;
class ShellProgress;

// 공개 에셋 편집기 host다(Docs/Design/MaterialEditor 5.7절 ME1b2 — UE FAssetEditorToolkit·
// SStandaloneAssetEditorToolkitHost, 앞 이름 ShellAssetWindows — Strata 33장 STD150). 종류 등록부의
// 대체 여는 쪽이 되어 여는 함수가 없는 종류의 에셋을 연다: 대표 객체 타입에 정확히 등록된
// 편집기(ShellExtensions::RegisterAssetEditor)가 있으면 그 공장, 없으면 기본 공장
// GenericAssetEditor(셸 확장의 에셋 세부 공장 — Inspector)다. 에셋마다 창 하나(주 창이 owner인
// 비모달 창, 최소화·최대화 가능)다.
//
// - 열기: 같은 에셋 창이 있으면 앞으로 가져온다. 없으면 ShellAssetEditing::Open → 대표 객체·타입 →
//   편집기 메뉴 등록 → 공장 → 창 더하기다. 실패는 Error 로그와 오류 대화상자다(여는 쪽 몫 —
//   AssetOpener 계약). 등록 공장이 실패하면 기본 공장으로 넘어가지 않는다(MED12).
// - 창 틀: 제목 막대 왼쪽 메뉴 막대(`AssetEditor.<name>.MainMenu` — 창마다 ShellMenuBar), 툴바 줄
//   (`AssetEditor.<name>.ToolBar` — 부모 `AssetEditor.DefaultToolBar`의 CommonActions가 먼저),
//   내용, 상태 표시줄(서랍 줄·상태 글·상태 표시줄 도구 막대·진행 영역 — 주 창과 같은 구성,
//   ME1b2b·ME1b3a). 창마다 서랍(Output Log·확장 서랍, Ctrl+Space·Alt+~)이 있다.
// - 제목: 에셋 이름, dirty면 "*"(Tick이 바뀔 때만 고친다).
// - 명령: 창마다 Undo·Redo(Strata.Generic — 레벨 세션 편집 명령에 그 문서 header), Save·Browse to
//   Asset(Strata.AssetEditor), 공장의 창 명령 목록.
// - 닫기: 창을 닫으면 내용 release → 문서 닫기(패키지는 dirty 그대로 남는다). 패키지가 닫히거나
//   공장(편집기 등록·세부 공장)이 빠지면 내용 release 뒤 다음 Step에 창을 닫는다.
// - 닫기 물음(Strata 33.15절): OS 닫기 요청이 온 창에 적용하지 않은 값이 있으면 내용이 묻고, 참을
//   답해야 닫는다. 끝내기 사슬은 ConfirmClose로 창마다 묻는다. 물음은 셸에 하나다.
//
// 사용 예(셸 RunWindows — 주 메뉴 등록 뒤, 주 창을 만든 뒤):
//   ShellAssetEditors assetEditors(allocator, assetEditing, extensions, menus, makeLabel,
//                                  shellCommands.Generic(), shellCommands.AssetEditor(),
//                                  commands.Bindings(), shaper, &assetBrowsing, headless);
//   (void)assetEditors.RegisterMenus();
//   (void)assetEditors.Attach(windows, *primary, content.root, kinds,
//                             {.resources = &resources, .progress = &progress, .panels = &panels,
//                              .mainFrame = &shellCommands.MainFrame()});
//   ROCKS_ON_SCOPE_EXIT { assetEditors.Detach(); };   // 창 집합·에셋 편집 세션보다 먼저
//   ... 프레임 갱신: assetEditors.Tick();
//
// 수명: 편집 세션·확장 등록부·메뉴 등록부·레이블 factory·명령 셋·바인딩·창 집합·종류 등록부는
// Detach까지 산다. UI 스레드 전용이다.
class ShellAssetEditors final : public ui::UiWindowSetListener,
                                private AssetEditingListener,
                                private AssetDetailsListener,
                                private AssetEditorListener {
public:
    // OS 창 공장이다(MaterialEditor 5.7절 ME1b2 세부 4 — 시험은 가짜 창을 넣는다).
    using WindowMaker =
        Delegate<Result<UniquePtr<platform::Window>>(Allocator&, const platform::WindowDesc&)>;

    // hidden이면 창을 숨긴 채 만든다(사람 없는 실행 — 캡처는 된다). preview는 등록 편집기 공장에
    // 그대로 넘기는 미리보기 재료다.
    ShellAssetEditors(Allocator& allocator, ShellAssetEditing& editing, ShellExtensions& extensions,
                      MenuRegistry& menus, const PanelLabelFactory& makeLabel,
                      const ui::CommandSet& generic, const ui::CommandSet& assetEditor,
                      ui::BindingManager& bindings, SharedPtr<ui::TextShaper> shaper,
                      ShellAssetBrowsing* browsing, bool hidden,
                      const AssetEditorPreviewArgs& preview = {}) noexcept;
    ~ShellAssetEditors() noexcept override;

    ShellAssetEditors(const ShellAssetEditors&) = delete;
    ShellAssetEditors& operator=(const ShellAssetEditors&) = delete;

    // 창 내용의 에셋 칸이 쓰는 썸네일이다(이 객체보다 오래 산다). 창을 열기 전에 준다.
    void SetThumbnails(AssetThumbnailService* thumbnails) noexcept {
        thumbnails_ = thumbnails;
    }

    // 건 썸네일 서비스다(없으면 null).
    AssetThumbnailService* Thumbnails() const noexcept {
        return thumbnails_;
    }

    // 창 내용이 구독할 에셋 색인 알림이다(이 객체보다 오래 산다). 창을 열기 전에 준다.
    void SetAssetEvents(ShellAssetEvents* events) noexcept {
        assetEvents_ = events;
    }

    // 창 내용이 번역 대상을 고를 때 읽는 호스트 프로필이다(이 객체보다 오래 산다). 창을 열기 전에
    // 준다.
    void SetHostProfile(ShellHostProfile* profile) noexcept {
        hostProfile_ = profile;
    }

    // 끊긴 참조 때문에 저장이 거부된 에셋을 물을 창이다(60장 — 이 객체보다 오래 산다). 없으면 그
    // 거부도 저장 오류로 알린다.
    void SetMissingReferences(ShellMissingReferences* missing) noexcept {
        missing_ = missing;
    }

    // 적용해야 레벨에 보이는 편집기가 쓰는 서비스다(이 객체보다 오래 산다). 창을 열기 전에 준다.
    void SetAppliedEdits(ShellAppliedEdits* edits) noexcept {
        appliedEdits_ = edits;
    }

    // OS 창 공장을 바꾼다(Attach 전 — 비우면 platform::Window::Create).
    void SetWindowMaker(WindowMaker&& maker) noexcept {
        makeWindow_ = Move(maker);
    }

    // 공통 메뉴(`AssetEditor.MainMenu`와 하위 메뉴 여섯 — 세부 5, Window 탭 묶음 — ME1b3 세부 8)를
    // 등록한다. 두 번 부르면 AlreadyExists, 나머지는 등록부 오류다(실패하면 더한 것을 모두 뺀다).
    Result<void> RegisterMenus() noexcept;

    // 편집기 배치 파일(`<directory>/AssetEditor-<name>.json`)을 켠다(MaterialEditor 5.7절 ME1b3
    // 세부 9 — 사람 있는 실행만, 셸 배치 폴더). 켜지 않으면 배치를 저장·복원하지 않는다. 폴더는
    // 복사해 쥔다. 오류: 빈 폴더 InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> EnableLayoutFiles(StringView directory) noexcept;

    // 편집기 배치 파일이 켜졌는지다(시험).
    bool HasLayoutFiles() const noexcept {
        return !layoutDirectory_.IsEmpty();
    }

    // 창 틀 재료다(MaterialEditor 5.7절 ME1b2b 세부 7·ME1b3a 세부 5). resources는 창 상태 표시줄
    // 모양(StrataStyle — 필수), progress는 창 진행 영역을 갱신할 진행 소비자(null이면 영역은 접힌
    // 채), panels·mainFrame은 창 서랍(패널 내용·Dock in Layout·Ctrl+Space·Alt+~ — 둘 다 null이면
    // 서랍 줄 없이 연다, 하나만 null이면 Attach가 InvalidArgument)이다. 모두 Detach까지 산다.
    struct Services {
        const ShellResources* resources = nullptr;
        ShellProgress* progress = nullptr;
        PanelRegistry* panels = nullptr;
        const ui::CommandSet* mainFrame = nullptr;
        // 주 창의 명령 목록이다(Save All·Choose Files to Save·Keyboard Shortcuts를 에셋 창에서도
        // 부른다. mainFrame과 함께 준다 — null이면 에셋 창 메뉴에 그 항목이 없다).
        const ui::CommandList* mainFrameCommands = nullptr;
        // 상태 표시줄 콘솔이다(null이면 창에 콘솔 입력이 없다 — RocksStrata 44.4.3 2).
        ui::ConsoleSession* console = nullptr;
        // 편집기 탭을 창 밖에 띄우는 독 창 제어다(null이면 탭이 창 안에만 있다 —
        // MeshEditor 12.3절).
        ui::DockWindowController* docks = nullptr;
        // 창 오른쪽의 옆 칸이다(null이면 창에 옆 칸이 열리지 않는다 — RocksStrata 20.13절).
        ShellSideDrawer* side = nullptr;
    };

    // 창 집합·owner 주 창·대화상자 기준(주 창 내용)·창 틀 재료를 달고 대체 여는 쪽을 건다. 상태
    // 표시줄 도구 막대 메뉴 `Shell.StatusBar.ToolBar`는 Attach 전부터 Detach 뒤까지 등록돼
    // 있다(없으면 창 열기가 NotFound). 편집 세션이 시작되지 않았으면 NotReady(대체 여는 쪽 없음).
    // 오류: resources null InvalidArgument, 두 번째 호출 AlreadyExists, listener·여는 쪽 걸기의
    // 오류(건 것은 되돌린다).
    Result<void> Attach(ui::UiWindowSet& windows, ui::UiWindow& primary,
                        const SharedPtr<ui::Element>& anchor, AssetKindRegistry& kinds,
                        const Services& services) noexcept;

    // 열린 창의 내용을 놓고 문서를 닫고 집합·여는 쪽에서 떼며 편집기 메뉴를 놓는다(창은 집합이
    // 닫는다 — 그 뒤 프레임 없이 부서진다). 붙지 않았으면 메뉴만 놓는다.
    void Detach() noexcept;

    // id 에셋 창을 연다(있으면 앞으로). 오류: Attach 전 NotReady, 공장 없음 NotFound, 편집 세션
    // Open의 오류, 대표 객체·타입 찾기·메뉴 등록·공장·창 만들기의 오류(만든 것은 되돌린다). 실패
    // 알림은 여기서 한다.
    Result<void> Open(AssetId id) noexcept;

    // 다음 Step에 id 창을 닫는다(없으면 NotFound — self-test).
    Result<void> Close(AssetId id) noexcept;

    // 닫기 물음 뒤에 할 일이다.
    using Continuation = Delegate<void()>;

    // 적용하지 않은 값이 있는 창이 하나라도 있는지다(Strata 33.15절 3 — 끝내기 guard). 물을 수
    // 있는 창마다 초점을 먼저 비워 치던 칸을 확정한다.
    bool HasUnapplied() noexcept;

    // 적용하지 않은 값이 있는 창을 연 순서로 하나씩 앞으로 가져와 묻고, 모두 닫아도 된다고 답하면
    // next를 부른다(물을 창이 없으면 바로). 하나라도 거절하거나 묻지 못하거나 기다리던 창이
    // 없어지면 부르지 않는다. 물음이 이미 열려 있으면 Info 뒤 무시한다. 창을 닫지는 않는다.
    void ConfirmClose(Continuation&& next) noexcept;

    // 닫기 물음의 답을 기다리는지다.
    bool IsPrompting() const noexcept {
        return asking_ != nullptr || chainOpen_;
    }

    // 프레임 갱신: 청한 창의 내용을 다시 만들고(Docs/Design/Font 17.4절), 제목을 맞추고, 지난
    // 프레임에 빠진 창 내용의 lease를 놓고, 등록이 빠졌고 창도 없는 편집기의 메뉴를 놓는다.
    void Tick() noexcept;

    // 열린 창 수다(닫히는 중인 창 포함).
    usize Count() const noexcept {
        return entries_.Size();
    }

    // id 창과 내용이다(없거나 닫히는 중이면 null — self-test).
    ui::UiWindow* FindWindow(AssetId id) const noexcept;
    ui::Element* FindContent(AssetId id) const noexcept;
    AssetDocument* FindDocument(AssetId id) const noexcept;
    // 셸 에셋 편집 기반이다(self-test — 그래프 명령·패키지 닫기, MaterialEditor 5.8절 ME1d 세부 6).
    ShellAssetEditing& Editing() noexcept {
        return editing_;
    }
    // id 창에 마지막으로 건 제목이다(없으면 빈 값 — self-test).
    StringView FindTitle(AssetId id) const noexcept;
    // id 창의 편집기 이름·메뉴 막대 메뉴 이름이다(없으면 빈 값 — 시험·self-test).
    StringView FindEditorName(AssetId id) const noexcept;
    StringView FindMainMenu(AssetId id) const noexcept;
    // id 창의 메뉴 막대다(없으면 null — 시험·self-test).
    ShellMenuBar* FindMenuBar(AssetId id) const noexcept;
    // id 창의 툴바 줄·상태 표시줄 부품·상태 표시줄 도구 막대다(없으면 null — 시험·self-test).
    ShellMenuToolBar* FindToolBar(AssetId id) const noexcept;
    const ShellStatusBar* FindStatusBar(AssetId id) const noexcept;
    ShellMenuToolBar* FindStatusToolBar(AssetId id) const noexcept;
    // id 창의 서랍이다(없거나 서랍 재료가 없으면 null — 시험·self-test).
    ShellDrawers* FindDrawers(AssetId id) const noexcept;
    // id 창 문서가 읽기 전용인지다(쓸 수 없는 콘텐츠·패키지 판정 — MaterialEditor 5.7절 ME1b4).
    bool IsReadOnly(AssetId id) const noexcept;
    // id 창의 Read Only 표시다(읽기 전용이 아니거나 창이 없으면 null — 시험·self-test).
    ui::Element* FindReadOnlyBadge(AssetId id) const noexcept;
    // id 창이 읽기 전용인 이유다(표시 툴팁을 고른다 — 읽기 전용이 아니거나 창이 없으면 빈 값).
    Optional<ReadOnlyBadgeReason> FindReadOnlyReason(AssetId id) const noexcept;
    // 메뉴를 등록해 둔 편집기 수다(시험 — 기본 공장 포함).
    usize EditorMenuCount() const noexcept {
        return editorMenus_.Size();
    }

    bool ShouldCloseWindow(ui::UiWindow& window) noexcept override;
    Result<void> OnWindowClosing(ui::UiWindow& window, bool closeRequested) noexcept override;
    void OnWindowRemoved(ui::UiWindow& window) noexcept override;

private:
    // 저장 한 번의 결과다. Asked는 저장하지 못했지만 끊긴 참조를 물었으므로 오류를 보이지 않고,
    // 답이 오면 이어서 한다. Joined는 앞서 연 물음이 같은 에셋을 묻고 있어 이 저장은 여기서 끝난다.
    enum class SaveResult : uint8 {
        Saved,
        Asked,
        Joined,
        Failed
    };

    // 창 하나다(창 서비스 — 공장 인자·메뉴 문맥이 가리킨다, 그래서 UniquePtr로 쥔다).
    struct Entry final : AssetEditorWindow {
        Entry(Allocator& allocator, ShellAssetEditors& editors) noexcept
            : owner(editors), editorName(allocator), mainMenu(allocator), toolBar(allocator),
              oldSaves(editors.saveTicket_), tabs(allocator), title(allocator) {
        }

        Entry(const Entry&) = delete;
        Entry& operator=(const Entry&) = delete;

        AssetId Asset() const noexcept override {
            return id;
        }

        void RequestClose() noexcept override {
            closing = true;
        }

        void RequestToolBarRebuild() noexcept override {
            if (toolBarRow) {
                toolBarRow->RequestRebuild();
            }
        }

        void RequestContentRebuild() noexcept override {
            rebuildRequested = true;
        }

        void ShowError(const Text& errorTitle, const Text& message) noexcept override;
        void Notify(ui::NotificationInfo&& notice, bool showLog) noexcept override;
        void SetStatusMessage(const Text& message) noexcept override;
        bool SaveAsset(AssetId asset) noexcept override;
        bool CanSaveAsset(AssetId asset) const noexcept override;

        // 창 목록의 주인이다(항목보다 오래 산다).
        ShellAssetEditors& owner;
        AssetId id{};
        // 등록 편집기의 타입이다(기본 공장이면 빈 값).
        TypeId editorType{};
        String editorName;
        // 편집기 표시 이름 복제다(등록 편집기만 — 창 메뉴 문맥이 가리킨다, ME1b3 세부 11).
        Text displayName;
        String mainMenu;
        String toolBar;
        ui::UiWindow* window = nullptr;
        // 이 번호까지의 저장은 앞의 내용이 시작했다. 지금 내용에 끝을 알리지 않는다.
        uint64 oldSaves = 0;
        // 열린 문서다(내용을 놓고 문서를 닫았으면 null).
        AssetDocument* document = nullptr;
        // 등록 편집기 창의 재임포트다(내용이 가리킨다 — 내용보다 먼저 선언돼 나중에 부서진다).
        UniquePtr<ShellAssetReimport> reimport;
        AssetEditorContent content{};
        SharedPtr<ui::CommandList> generic;
        SharedPtr<ui::CommandList> assetEditor;
        // 주 창 명령 가운데 이 창에서도 되는 것이다(재료가 없으면 null).
        SharedPtr<ui::CommandList> shared;
        // Window 메뉴의 탭 순서다(처음 본 순서 — 띄운 탭은 등록이 다른 영역으로 옮겨 간다).
        Array<String> tabs;
        AssetEditorMenuContext menuContext{};
        // 창 메뉴 막대다(창이 빠지는 알림에서 창보다 먼저 부순다 — UiToolkit 33.21절 4).
        UniquePtr<ShellMenuBar> menuBar;
        // 창 틀의 툴바 줄 칸과 거기 놓은 줄이다. 줄은 내용을 다시 만들 때 함께 다시 짓는다.
        SharedPtr<ui::Overlay> toolBarCell;
        SharedPtr<ui::Element> toolBarLine;
        // 창 틀의 툴바 줄 자리·상태 표시줄 부품이다(MaterialEditor 5.7절 ME1b2b 세부 6).
        SharedPtr<ui::Overlay> toolBarHost;
        // 내용의 toolBarEnd를 넣은 툴바 줄 오른쪽 칸이다(내용이 주지 않으면 null).
        SharedPtr<ui::Frame> toolBarEndCell;
        // 읽기 전용 창의 Read Only 표시다(아니면 null — ME1b4 세부 3).
        SharedPtr<ui::Element> readOnlyBadge;
        ShellStatusBar status{};
        // 툴바 줄과 상태 표시줄 도구 막대다(메뉴 막대처럼 창보다 먼저 부순다).
        UniquePtr<ShellMenuToolBar> toolBarRow;
        UniquePtr<ShellMenuToolBar> statusToolBar;
        // 진행 영역을 진행 소비자에 달았다.
        bool progressAdded = false;
        // 창 서랍이다(서랍 줄·서랍 — ME1b3a 세부 3, 재료가 없으면 null). 확장 서랍 자리로 붙었다.
        SharedPtr<ui::DrawerBar> drawerBar;
        UniquePtr<ShellDrawers> drawers;
        bool drawerHostAttached = false;
        // 내용과 그 오른쪽의 옆 칸이다.
        SharedPtr<ui::SideDrawerArea> side;
        // 마지막으로 건 제목 글자다.
        String title;
        bool closing = false;
        // 다음 Tick에 내용을 다시 만든다(RequestContentRebuild).
        bool rebuildRequested = false;
        // 내용을 놓기 전에 배치를 저장했다(한 번만 — ME1b3 세부 9).
        bool layoutSaved = false;
        // 마지막으로 물은 끝내기 사슬 번호다(한 사슬에서 같은 창은 한 번만 묻는다).
        uint64 askedChain = 0;
    };

    // 배치 파일 하나다. LayoutFile은 이름을 복사하지 않으므로 fileName이 먼저 선언돼 나중에
    // 부서진다.
    struct EditorLayout {
        explicit EditorLayout(Allocator& allocator) noexcept
            : variant(allocator), fileName(allocator) {
        }

        // AssetEditorContent::layoutVariant다.
        String variant;
        // `AssetEditor-<name>`이나 `AssetEditor-<name>-<variant>`다.
        String fileName;
        UniquePtr<LayoutFile> file;
    };

    // 편집기 하나의 메뉴 등록과 배치 파일이다(그 편집기 소유자 — 놓으면 막대·하위 메뉴가 빠진다).
    struct EditorMenus {
        explicit EditorMenus(Allocator& allocator) noexcept : name(allocator), layouts(allocator) {
        }

        String name;
        // 등록 편집기 타입이다(기본 공장이면 빈 값 — host가 떨어질 때만 놓는다).
        TypeId type{};
        MenuOwnerToken owner;
        // 배치 파일이 켜진 뒤 docks 창을 처음 열 때 만든다.
        Array<UniquePtr<EditorLayout>> layouts;
    };

    void OnDocumentClosing(AssetDocument& document) noexcept override;
    void OnAssetDetailsReleasing() noexcept override;
    void OnAssetEditorReleasing(Span<const TypeId> types) noexcept override;

    // 창을 만들어 entry를 채운다(Open 몫).
    Result<void> OpenNew(AssetId id) noexcept;
    // entry의 편집기 내용을 만든다(등록 편집기 또는 기본 공장).
    Result<void> MakeContent(Entry& entry, ObjectHandle object) noexcept;
    Result<void> MakeCommands(Entry& entry) noexcept;
    // 창 메뉴 막대를 준비한다(명령 목록·문맥 — 짓기는 창 집합의 메뉴 공장이 한다).
    Result<void> MakeMenuBar(Entry& entry) noexcept;
    // 모든 에셋 편집기가 물려받는 File·Edit·Asset 항목을 더한다(ShellAssetEditorMenus.cpp).
    Result<void> RegisterCommonEntries() noexcept;
    // 편집기 메뉴를 등록한다(처음 열 때 한 번 — ShellAssetEditorMenus.cpp).
    Result<void> EnsureEditorMenus(StringView name, TypeId type) noexcept;
    // entry의 편집기 이름으로 메뉴 막대·툴바 이름을 짓는다(`AssetEditor.<name>.MainMenu`·
    // `.ToolBar`).
    Result<void> NameEditorMenus(Entry& entry) noexcept;
    // 등록이 빠졌고 창도 없는 편집기 메뉴를 놓는다.
    void DropOrphanEditorMenus() noexcept;
    // 주 창 명령 가운데 에셋 창에서도 되는 것을 entry의 목록에 잇는다(ShellAssetEditorFills.cpp).
    Result<void> MakeSharedCommands(Entry& entry) noexcept;
    // Edit 메뉴의 Undo·Redo를 되돌릴 일의 이름과 함께 채운다(ShellAssetEditorFills.cpp).
    Result<void> FillHistory(ui::MenuBuilder& menu, const MenuFillContext& context) const noexcept;
    // Asset 메뉴의 공통 항목을 채운다. 재임포트할 수 있는 에셋만 Reimport가 있다
    // (ShellAssetEditorFills.cpp).
    Result<void> FillAssetActions(ui::MenuBuilder& menu,
                                  const MenuFillContext& context) const noexcept;
    // Window 메뉴 탭 묶음을 채운다(창 docks의 listed 탭 — ME1b3 세부 8, ShellAssetEditorMenus.cpp).
    Result<void> FillTabs(ui::MenuBuilder& menu, const MenuFillContext& context) noexcept;
    // entry의 tab이 지금 등록된 독 영역이다(띄운 탭은 그 창의 영역 — 없으면 null).
    const ui::DockManager* TabArea(const Entry& entry, StringView tab) const noexcept;
    // asset 편집기의 tab이 열려 있는지다(띄운 창에 있어도 참 — Window 탭 항목의 표시).
    bool IsEditorTabOpen(AssetId asset, StringView tab) const noexcept;
    // 창 독 영역에 등록된 탭 가운데 처음 본 것을 entry.tabs 끝에 더한다.
    Result<void> RememberTabs(Entry& entry) noexcept;
    // asset 편집기의 tab을 보인다(띄운 창에 있으면 그 창을 앞으로 — Window 탭 항목 — 창이 닫히는
    // 중이거나 내용을 놓았으면 아무것도 하지 않는다, 실패는 Warning).
    void OpenEditorTab(AssetId asset, StringView tab) noexcept;
    // entry 편집기의 배치 파일이다(배치 파일이 꺼졌거나 docks가 없으면 null — 처음이면 만든다).
    LayoutFile* LayoutOf(Entry& entry) noexcept;
    // 저장 배치를 docks에 적용한다·docks 배치를 저장한다(ME1b3 세부 9 — 원인 로그는 LayoutFile).
    void RestoreLayout(Entry& entry) noexcept;
    void SaveLayout(Entry& entry) noexcept;
    // entry 창(띄운 창 포함)의 초점을 비워 치던 칸을 확정한다.
    void CommitFocus(Entry& entry) noexcept;
    // entry의 초점을 비워 치던 칸을 확정한 뒤 적용하지 않은 값이 있는지 본다(닫히는 중이거나
    // 연결점이 없으면 거짓).
    bool CommitAndCheckUnapplied(Entry& entry) noexcept;
    // entry 내용에 닫기를 묻게 한다. 묻지 못하면 Warning 뒤 거짓이다. 답은 AnswerClose로
    // 온다(부르는 동안 올 수도 있다).
    bool AskClose(Entry& entry) noexcept;
    void AnswerClose(uint64 ticket, bool close) noexcept;
    // 끝내기 사슬의 다음 창을 묻는다(없으면 next).
    void AskNextInChain() noexcept;
    void StopChain() noexcept;
    // 내용 release를 한 번 부르고 공장 명령 목록을 창 Application에서 뗀다.
    void ReleaseContent(Entry& entry) noexcept;
    // entry의 내용을 같은 문서로 다시 만든다(Docs/Design/Font 17.4절). 닫기나 저장을 묻는 중이면
    // 요청을 남겨 두고, 실패하면 오류 창을 보이고 창을 닫는다(ShellAssetEditorRebuild.cpp).
    void RebuildContent(Entry& entry) noexcept;
    // 놓은 내용을 창 틀과 메뉴에서 빼고 다음 Tick까지 붙잡는다. 오류: 할당 실패.
    Result<void> TakeOutContent(Entry& entry) noexcept;
    // 새 내용을 만들어 창 틀·메뉴·단축키·독 창 제어에 넣고 배치를 되살린다. 오류: 대표 객체·공장·
    // 창 틀의 오류(만든 내용은 entry에 남는다 — 부르는 쪽이 놓는다).
    Result<void> PutNewContent(Entry& entry) noexcept;
    // 내용을 놓고(release) 문서를 닫는다(entry.document가 null이 된다 — 패키지는 남는다).
    void ReleaseDocument(Entry& entry) noexcept;
    // 창 틀(툴바 자리·내용·상태 표시줄)을 짓는다(창을 더하기 전 — ME1b2b 세부 6).
    Result<SharedPtr<ui::Element>> MakeWindowFrame(Entry& entry) noexcept;
    // 툴바 자리를 만들어 창 틀의 툴바 줄 칸에 놓는다. 내용의 toolBarEnd나 Read Only 표시가 있으면
    // 그것과 한 줄이고, 없으면 툴바 자리만이다.
    Result<void> PlaceToolBarLine(Entry& entry) noexcept;
    // 툴바 자리 host의 오른쪽에 내용의 toolBarEnd와 Read Only 표시를 차례로 둔 줄이다(없는 것은
    // 뺀다 — ME1b4 세부 3, MeshEditor 20.5절).
    struct ToolBarLine {
        SharedPtr<ui::HorizontalStack> row;
        // toolBarEnd가 없으면 null이다.
        SharedPtr<ui::Frame> endCell;
        // 읽기 전용이 아니면 null이다.
        SharedPtr<ui::Element> badge;
    };
    Result<ToolBarLine> MakeToolBarLine(const Entry& entry, bool isReadOnly,
                                        const SharedPtr<ui::Overlay>& host) noexcept;
    // 놓은 내용의 toolBarEnd를 그 칸에서 뺀다(요소는 내용과 함께 놓는다).
    static void RemoveToolBarEnd(Entry& entry) noexcept;
    // 열린 패키지 id가 읽기 전용인 이유다(쓸 수 없는 콘텐츠 마운트면 Content, 그 밖은 Package).
    ReadOnlyBadgeReason ReadOnlyReasonOf(AssetId id) const noexcept;
    // 그 창 Application으로 툴바 줄을 짓는다(명령 목록과 문맥은 지금 내용의 것).
    Result<void> BuildToolBar(Entry& entry) noexcept;
    // 창을 더한 뒤 그 창 Application으로 툴바 둘을 짓고 진행 영역을 진행 소비자에 단다.
    Result<void> BuildWindowBars(Entry& entry) noexcept;
    // 진행 소비자에서 창 진행 영역을 떼고 확장 서랍 자리를 뗀다(창 빠짐·Detach·되돌림 — entry를
    // 부수기 전).
    void DetachWindowServices(Entry& entry) noexcept;
    // entry 창(과 창 집합에 더한 떠 있는 창)에 창 명령 목록을 단다.
    Result<void> AddWindowCommands(const Entry& entry, ui::UiWindow& window) noexcept;
    // 창의 독 영역을 독 창 제어에 붙인다(제어나 독 영역이 없으면 아무 일도 없다).
    Result<void> AttachDocks(Entry& entry) noexcept;
    // entry 창에서 떠난 창들이다(없으면 0개 — index가 범위 밖이면 null).
    ui::UiWindow* FloatingWindow(const Entry& entry, usize index) const noexcept;
    // 떠 있는 창의 명령을 떼고 탭을 entry 창에 돌려놓는다(빈 창은 다음 Step에 빠진다).
    void CloseFloatingWindows(Entry& entry) noexcept;
    static void RemoveCommands(const Entry& entry, ui::UiWindow& window) noexcept;
    // 창에 단 명령 목록을 뗀다(Detach — 창 명령이 이 객체를 부르지 않게).
    void RemoveWindowCommands(Entry& entry) noexcept;
    Entry* FindEntry(AssetId id) const noexcept;
    Entry* FindWindowEntry(const ui::UiWindow& window) const noexcept;
    Result<void> BuildTitle(const Entry& entry, String& out) const noexcept;
    // 에셋 이름을 out에 넣는다(폴더와 저장 안 됨 표시 없이). 오류: 패키지가 없으면 NotFound, 그
    // 밖은 경로·할당 오류다.
    Result<void> AssetName(AssetId id, String& out) const noexcept;
    void SyncTitle(Entry& entry) noexcept;
    void Step(AssetId id, bool undo) noexcept;
    bool CanStep(AssetId id, bool undo) const noexcept;
    // id 창의 Save다. 내용이 저장을 물으면 참을 답한 뒤 저장한다.
    void Save(AssetId id) noexcept;
    void AnswerSave(uint64 ticket, bool save) noexcept;
    // 묻고 시작한 저장이 끝났다고 id 창의 내용에 알린다(AssetEditorContent::saveEnded). ticket이
    // 0이거나 그 저장을 시작한 내용이 이미 없으면 아무 일도 없다.
    void EndSave(AssetId id, uint64 ticket, bool saved) noexcept;
    // 묻지 않고 저장한다. 끊긴 참조 때문에 거부되면 그것을 묻고, 답이 버려도 된다고 한
    // approvedDrops로 다시 저장한다. 물음과 오류는 from이 붙은 창 위에 보인다. 빈 값이면 물음은 id
    // 창(없으면 주 창), 오류는 주 창 위다. ticket은 묻고 시작한 저장의 번호다(EndSave).
    SaveResult SaveNow(AssetId id, Span<const EditorApprovedDrop> approvedDrops = {},
                       const SharedPtr<ui::Element>& from = {}, uint64 ticket = 0) noexcept;
    // 저장하고 함께 저장된 것을 알린다. id의 창이 열려 있으면 딸린
    // 패키지(AssetEditorContent::companions)를 먼저 저장한다. 끊긴 참조 때문에 거부되면 from이 붙은
    // 창 위에서 묻고 Asked다. Failed면 로그를 남기고 보일 글을 problem에 쓴다.
    SaveResult TrySave(AssetId id, Span<const EditorApprovedDrop> approvedDrops,
                       const SharedPtr<ui::Element>& from, Text& problem,
                       uint64 ticket = 0) noexcept;
    // entry의 딸린 패키지 가운데 저장할 것(열려 있고 dirty이며 쓸 수 있는 것)을 out에 둔다. 겹친
    // 것과 entry의 에셋은 뺀다. 오류: companions의 오류, 할당 실패.
    Result<void> PendingCompanions(const Entry& entry, Array<AssetId>& out) const noexcept;
    // from이 붙은 창 위에서 저장이 거부된 id의 끊긴 참조를 묻는다. 답이 오면 id를 다시 저장하고,
    // 비우지 못한 것이 없으면 이어서 next를 저장한다(id가 next의 딸린 패키지일 때 — 같으면 id만).
    // ticket이 있으면 next의 저장이 끝날 때 EndSave를 부른다. 묻지 못했으면 Failed다.
    SaveResult AskMissing(const SharedPtr<ui::Element>& from, AssetId id, AssetId next,
                          const AssetDiagnostic& failure, uint64 ticket) noexcept;
    bool CanSave(AssetId id) const noexcept;
    void FindInAssetBrowser(AssetId id) noexcept;
    bool CanFindInAssetBrowser(AssetId id) const noexcept;
    void ShowError(const Text& message) noexcept;
    // from이 붙은 창 위에 오류 대화상자를 띄운다(열려 있던 것은 닫는다).
    void ShowErrorOn(const ui::Element& from, const Text& title, const Text& message) noexcept;

    Allocator& allocator_;
    ShellAssetEditing& editing_;
    ShellExtensions& extensions_;
    MenuRegistry& menus_;
    const PanelLabelFactory& makeLabel_;
    const ui::CommandSet& generic_;
    const ui::CommandSet& assetEditor_;
    ui::BindingManager& bindings_;
    SharedPtr<ui::TextShaper> shaper_;
    ShellAssetBrowsing* browsing_ = nullptr;
    AssetThumbnailService* thumbnails_ = nullptr;
    ShellAssetEvents* assetEvents_ = nullptr;
    ShellHostProfile* hostProfile_ = nullptr;
    ShellAppliedEdits* appliedEdits_ = nullptr;
    ShellMissingReferences* missing_ = nullptr;
    AssetEditorPreviewArgs preview_{};
    WindowMaker makeWindow_;
    // 공통 메뉴 소유자다(RegisterMenus).
    MenuOwnerToken menuOwner_;
    // 편집기 배치 폴더다(EnableLayoutFiles — 비면 배치 파일 없음, 편집기 배치 파일이 가리킨다).
    String layoutDirectory_;
    Array<UniquePtr<EditorMenus>> editorMenus_;
    // Attach가 받은 종류 등록부다(에셋 칸 메뉴 Edit — Detach까지).
    AssetKindRegistry* kinds_ = nullptr;
    // Attach가 받은 창 틀 재료다(Detach까지).
    Services services_{};
    ui::UiWindowSet* windows_ = nullptr;
    ui::UiWindow* primary_ = nullptr;
    SharedPtr<ui::Element> anchor_;
    AssetKindToken fallback_;
    Array<UniquePtr<Entry>> entries_;
    // 빠진 창 내용의 lease다(창이 내용을 놓은 다음 Tick에 놓는다 — 내용 코드 보존).
    Array<ModuleLease> retired_;
    // 다시 만들며 뺀 내용이다. 이 프레임에 아직 그것을 가리키는 것이 있을 수 있어 다음 Tick에
    // 놓는다.
    Array<AssetEditorContent> replaced_;
    SharedPtr<ui::MessageDialog> message_;
    uint64 requestId_ = 0;
    // 닫기 물음의 답을 기다리는 창과 물음 번호다(늦게 온 옛 답을 가린다).
    Entry* asking_ = nullptr;
    uint64 askTicket_ = 0;
    // 저장 물음의 답을 기다리는 창과 물음 번호다.
    Entry* askingSave_ = nullptr;
    uint64 saveTicket_ = 0;
    // 끝내기 사슬이다(열림, 다음 할 일, 번호).
    bool chainOpen_ = false;
    Continuation chainNext_;
    uint64 chain_ = 0;
    bool hidden_ = false;
    bool listening_ = false;
};

} // namespace rocks::editor
