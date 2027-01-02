#pragma once

#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Panels/PanelHost.h>
#include <EditorFramework/Panels/PanelMenuPlace.h>
#include <EditorFramework/Panels/PanelSideHost.h>
#include <EditorFramework/Panels/PanelSidePlace.h>
#include <EditorFramework/Panels/PanelWindowHost.h>

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

// 패널 내용을 만든다(탭을 처음 열 때 — 닫았다 다시 열면 다시 만든다). context는 셸 재료다(그
// 호출 동안 — Docs/Design/RocksStrata 22.2절 STD46).
using PanelContentFactory = Delegate<Result<SharedPtr<ui::Element>>(const PanelContext&)>;
// 탭 머리·상태 표시줄·메뉴의 글자 레이블을 만든다(셸의 글꼴 shaper — 16.3절). 만드는 쪽은 레이블을
// TextLabel::BindText로 묶어 그 창의 언어로 풀게 한다(보통 MakeStyledLabel — Docs/Design/
// Localization 9.2c절 LZ2c2). 오류는 레이블 만들기·묶기의 것이다.
using PanelLabelFactory =
    Delegate<Result<SharedPtr<ui::TextLabel>>(const Text&, const ui::FontStyle&)>;

// 새 창으로 여는 패널의 기본 내용 크기다(UE FTabManager FallbackWindowSize — TabManager.cpp 27행).
inline constexpr Vec2 PanelDefaultWindowSize{1000, 600};
// 에셋 편집기 창과 같은 크기(작업 영역의 65%)로 여는 패널의 windowSize 값이다(UE 기본 배치의
// Editor Preferences·Project Settings 창 — MainFrameModule.cpp).
inline constexpr Vec2 PanelEditorWindowSize{0, 0};

// 패널 하나의 등록 정보다(이동 전용 — 표시 이름이 Text다). 문자열은 Register가 복사하고 표시
// 이름은 쥔다.
struct PanelDesc {
    // 배치 저장과 다시 열기에 쓰는 고정 ID다(표시 문자열과 분리 — 독 영역 규칙).
    StringView id{};
    // 탭 머리·Window 메뉴에 보이는 이름이다(보통 Loc — Docs/Design/RocksStrata 16.13절, 필수 —
    // 키는 등록하는 모듈의 영역 이름으로 시작한다). 레이블에 묶여 그 창의 언어로 보인다.
    Text displayName{};
    // Window 메뉴 항목의 툴팁이다(UE FTabSpawnerEntry::SetTooltipText — 비면 없음, RocksStrata
    // 41.3절 3).
    Text toolTip{};
    // 등록한 모듈 이름이다(모듈이 내려가면 CloseOwner로 그 패널을 닫는다).
    StringView owner{};
    PanelContentFactory makeContent{};
    // 배치에 자리가 없어 새 창으로 열 때 내용의 논리 크기다(Docs/Design/RocksStrata 20.12절 STD167
    // — UE RegisterDefaultTabWindowSize, 없으면 FallbackWindowSize 1000×600). 두 축 모두 양수이거나
    // PanelEditorWindowSize다.
    Vec2 windowSize = PanelDefaultWindowSize;
    // 탭 이름 앞, 옆 칸의 머리 줄, 사이드바 단추의 아이콘이다(UE
    // FTabSpawnerEntry::SetIcon, 44.4.4절 7 — 빈 키면 없음, 보통 PanelIcons.h의 키).
    ui::VectorImageKey icon{};
    // 창 오른쪽의 옆 칸에 열 패널이면 그 폭이다(20.13절 — 비우면 탭이나 새 창에 연다).
    PanelSidePlace side{};
    // 이 패널을 여는 항목이 놓이는 메뉴다.
    PanelMenuPlace menu = PanelMenuPlace::LevelEditor;
};

// 패널 내용 함수에 넘기는 셸 재료 중 셸 수명 동안 같은 것이다(PanelContext의 shaper·assets·
// assetEvents·types·kinds·levels·worldView·menus·commands·mainFrameCommands·tryout·notifications·
// assetBrowsing·saving·settings·modules·sourceCode·messageLogs·scenes·renderer — 22.4절 2, 24.5절
// 세부 9, 25–27장, 31장 세부 11, 38장 세부 6, 36장 36.3절 16, 37장 STD191). 모두 등록부보다 오래
// 산다.
struct PanelServices {
    SharedPtr<ui::TextShaper> shaper;
    EditorAssetSession* assets = nullptr;
    ShellAssetEvents* assetEvents = nullptr;
    TypeRegistry* types = nullptr;
    AssetKindRegistry* kinds = nullptr;
    EditorLevelSession* levels = nullptr;
    EditorWorldView* worldView = nullptr;
    MenuRegistry* menus = nullptr;
    EditorCommands* commands = nullptr;
    SharedPtr<const ui::CommandList> mainFrameCommands{};
    const ShellTryoutState* tryout = nullptr;
    ShellLightingState* lighting = nullptr;
    // 구운 조명을 보는 보기 모드의 자료를 만드는 셸이다(Docs/Design/Ignis 14.19.7절, 셸 수명). 없을
    // 수 있다(시험).
    ShellLightingViews* lightingViews = nullptr;
    ShellNavigationState* navigation = nullptr;
    EditorNotifications* notifications = nullptr;
    ShellAssetBrowsing* assetBrowsing = nullptr;
    ShellContentSaving* saving = nullptr;
    config::ConfigContext* settings = nullptr;
    ModuleLoader* modules = nullptr;
    SourceCodeAccess* sourceCode = nullptr;
    SparksProject* sparks = nullptr;
    MessageLogRegistry* messageLogs = nullptr;
    ShellSceneRendering* scenes = nullptr;
    StartupProject* startupProject = nullptr;
    LevelViewportKeys* levelKeys = nullptr;
    TryoutViewports* tryoutViewports = nullptr;
    AssetThumbnailService* thumbnails = nullptr;
    ui::UiRenderer* renderer = nullptr;
};

// 셸의 패널 등록부다(Docs/Design/RocksStrata 16.3절 5 — ST5c MenuRegistry 전의 최소판, UE
// FGlobalTabmanager::RegisterNomadTabSpawner 대응). 등록하면 주 독 영역에 spawner로 올라가고 Window
// 메뉴가 등록 목록으로 패널을 연다. 독 영역 spawner는 등록부 중계다(등록 번호로 항목을 찾아 그
// 내용 함수를 부른다 — 22.2절 STD46): Unregister로 뺀 패널은 남은 spawner로 다시 열어도
// NotFound이고 뺀 쪽 코드를 부르지 않는다. 소유 스레드에서만 쓴다.
//
// 사용 예:
//   (void)panels.Register({.id = "Outliner",
//                          .displayName = Loc("LevelEditor.Panel.Outliner", "Outliner"),
//                          .owner = "WorldEditor",
//                          .makeContent = PanelContentFactory::CreateLambda(...)});
//   (void)panels.Open("Log");
class ROCKS_EDITORFRAMEWORK_API PanelRegistry final : public PanelHost {
public:
    // area는 패널을 여는 주 독 영역이다(이 객체보다 오래 산다 — spawner 표시 이름은 등록한 Text를
    // 그대로 넘긴다). makeLabel은 탭 머리 레이블을 묶는다. services는 패널 내용 함수에 넘길 셸
    // 재료다.
    PanelRegistry(Allocator& allocator, ui::DockManager& area, PanelLabelFactory&& makeLabel,
                  PanelServices services = {}) noexcept;

    PanelRegistry(const PanelRegistry&) = delete;
    PanelRegistry& operator=(const PanelRegistry&) = delete;

    // 패널을 등록한다. 오류: 빈 id·빈 표시 이름(Text::IsEmpty)·내용 함수 없음 InvalidArgument, 같은
    // id AlreadyExists, 할당 실패 OutOfMemory, 독 영역 등록 오류는 그 오류.
    Result<void> Register(PanelDesc&& desc) noexcept;

    // 패널을 뺀다: 열려 있으면 닫고(떠 있는 창은 창 자리가 닫는다 — 창 자리가 없으면 Warning을
    // 남기고 그 창을 닫을 때까지 남는다) 등록·Window 메뉴 목록에서 뺀다. 모르는 id는 NotFound다.
    Result<void> Unregister(StringView id) noexcept;

    // 패널을 연다(Docs/Design/RocksStrata 20.12절 STD167 — UE InvokeTab): 주 독 영역에 열려 있으면
    // 앞으로, 떠 있는 창에 열려 있으면 그 탭과 창을 앞으로, 옆 칸 패널이면(PanelDesc::side —
    // 사용자가 탭으로 바꾸지 않았을 때) 지금 창의 옆 칸에(20.13절), 닫힌 자리가 있으면
    // (DockManager::CanRestoreTab) 그 자리에, 아니면 새 창(windowSize)에 연다. 창 자리가 없으면
    // 마지막 경우는 독 영역 첫 묶음이다. 오류: 모르는 id NotFound, 그 밖은 독 영역·창 자리의 오류.
    Result<void> Open(StringView id) noexcept;

    // Open 뒤 그 탭이 든 창을 앞으로 내고 탭을 깜빡인다(다른 창의 명령이 패널로 데려갈 때 — 에셋
    // 편집기 창 서랍의 Dock in Layout, 44.4.3 3). 오류: Open의 오류.
    Result<void> OpenWithAttention(StringView id) noexcept;

    // 열린 패널을 닫는다(주 독 영역, 아니면 창 자리의 떠 있는 창 — 창이 비면 다음 프레임에 닫힌다).
    // 오류: 모르는 id·열리지 않음 NotFound, 독 영역 CloseTab 오류(닫을 수 없는 탭 Unsupported).
    Result<void> Close(StringView id) noexcept;

    // 패널 내용 함수에 넘기는 셸 재료다(self-test·도구 갤러리 — 등록부 수명 동안 같다).
    const PanelServices& Services() const noexcept {
        return services_;
    }

    // 떠 있는 창 일을 맡을 자리를 단다(null이면 뗀다 — 셸, 20.12절 5). host는 등록부보다 오래 산다.
    void SetWindowHost(PanelWindowHost* host) noexcept {
        windowHost_ = host;
    }

    // 창 오른쪽의 옆 칸을 맡을 자리를 단다(null이면 뗀다 — 셸, 20.13절). 떼기 전에 옆 칸을 비운다.
    void SetSideHost(PanelSideHost* host) noexcept {
        sideHost_ = host;
    }

    // 옆 칸에 열린 패널을 탭으로 옮긴다. 내용은 그대로 옮기고, 다음에 열 때도 탭이다. 오류: 모르는
    // id나 옆 칸에 열리지 않음 NotFound, 탭 열기의 오류(다음에 열 자리는 옆 칸으로 남는다).
    Result<void> MoveToTab(StringView id) noexcept;

    // 탭이나 떠 있는 창에 열린 패널을 옆 칸으로 옮긴다. 내용은 그대로 옮기고, 다음에 열 때도 옆
    // 칸이다. 닫혀 있으면 옆 칸에 연다. 오류: 모르는 id NotFound, 옆 칸이 없거나 옆 칸에 열지 않는
    // 패널 Unsupported, 닫기와 옆 칸 열기의 오류.
    Result<void> MoveToSide(StringView id) noexcept;

    // 처음 등록한 옆 칸 패널의 id다(없으면 빈 값).
    StringView FirstSidePanel() const noexcept;

    // 주 독 영역에 패널을 열거나 앞으로 낼 때 먼저 부르는 함수다: 독 영역이 든 탭을 앞으로 낸다(셸
    // — 43.4.4절 5). 떠 있는 창의 패널에는 부르지 않는다. 비우면 뗀다.
    void SetAreaRevealer(Delegate<void()>&& revealer) noexcept {
        areaRevealer_ = Move(revealer);
    }

    // 패널의 닫힌 자리를 정한다(기본 배치 선언 — UE ClosedTab, 20.12절 STD168): Open이 relativeTo
    // 옆 side(몫 share)에 되살린다. 오류: 모르는 id NotFound, 그 밖은 DockManager::SetClosedPlace의
    // 오류(창 밖으로 띄운 패널은 NotFound).
    Result<void> SetClosedPlace(StringView id, StringView relativeTo, ui::DockSide side,
                                float share = 0.5f) noexcept;

    // 패널의 닫힌 자리를 독 영역 가장자리로 정한다: Open이 지금 배치 전체 옆 side(몫 share)에
    // 되살린다(20.12절 STD168). 오류: 모르는 id NotFound, 그 밖은 DockManager::SetClosedEdge의
    // 오류(창 밖으로 띄운 패널은 NotFound).
    Result<void> SetClosedEdge(StringView id, ui::DockSide side, float share = 0.5f) noexcept;

    // 패널 탭의 이름을 바꾼다(51장 51.7절 — 내용이 바뀌는 패널). 열린 탭은 바로 바뀌고, 다시 열어도
    // 남는다. Window 메뉴와 떠 있는 창 제목은 등록한 이름 그대로다. 빈 title이면 등록한 이름으로
    // 돌아간다. 오류: 모르는 id NotFound, 레이블 묶기의 오류(이름은 바뀌지 않는다).
    Result<void> SetTitle(StringView id, Text&& title) noexcept;

    // PanelHost다: 탭 패널을 열고 앞으로 낸다(Open과 같다 — Docs/Design/RocksStrata 20.10절
    // STD162).
    Result<void> Reveal(StringView panel) noexcept override;

    // id 패널 내용만 만든다(탭 없이 — 상태 표시줄 서랍, 20.10절 STD161). host·panel은 그 내용이 든
    // 자리다(PanelContext::host·panel — panel 문자열은 셸 수명 동안 산다). 만든 내용은 Content가
    // 기억하지 않는다(독 탭 것만 — self-test가 탭을 본다). barEnd는 내용의 도구 줄 끝에 둘
    // 요소다(PanelContext::barEnd). 오류: 모르는 id NotFound, 내용 함수의 오류(Error 로그).
    Result<SharedPtr<ui::Element>> MakeContent(StringView id, Allocator& allocator, PanelHost* host,
                                               StringView panel,
                                               const SharedPtr<ui::Element>& barEnd = {}) noexcept;

    // 패널을 relativeTo 패널 옆(side)에 열어 붙인다(기본 배치 만들기 — share는 새 패널의 비율,
    // Center는 같은 탭 묶음). 모르는 id는 NotFound, 그 밖은 독 영역 Dock의 오류다(relativeTo가 열려
    // 있지 않으면 그 오류).
    Result<void> Dock(StringView id, StringView relativeTo, ui::DockSide side,
                      float share = 0.5f) noexcept;

    // 패널을 독 영역 가장자리(side)에 열어 붙인다(지금 배치 전체 옆 — 오른쪽 기둥, Docs/Design/
    // RocksStrata 20.9절). 모르는 id는 NotFound, 그 밖은 독 영역 DockAtEdge의 오류다(Center
    // InvalidArgument).
    Result<void> DockAtEdge(StringView id, ui::DockSide side, float share = 0.5f) noexcept;

    // 등록한 패널이 주 독 영역이나 떠 있는 창(창 자리가 있으면)에 열려 있는지다(Window 메뉴 체크
    // 표시 — Docs/Design/RocksStrata 20.4절·20.12절). 모르는 id는 거짓이다.
    bool IsOpen(StringView id) const noexcept;

    // id의 내용이 어느 창에 보이는지다. 다른 탭 뒤에 있으면 거짓이다.
    bool IsShown(StringView id) const noexcept;
    // id 패널이 사용자가 지금 쓰는 창에 보이는지다(주 창의 앞 탭이거나 그 창의 옆 칸 — 누를 때마다
    // 여닫는 단추가 묻는다). 떠 있는 창의 패널은 거짓이다.
    bool IsShownInUsedWindow(StringView id) const noexcept;

    // id 패널이 등록되어 있는지다(열림과 무관 — 셸 self-test가 열지 않는 확장을 본다).
    bool IsRegistered(StringView id) const noexcept;

    // owner 모듈이 등록한 열린 패널을 모두 닫는다.
    void CloseOwner(StringView owner) noexcept;

    // id 패널이 마지막으로 만든 내용이다(탭을 닫아 부서졌거나 아직 만들지 않았으면 null —
    // self-test가 읽는다).
    SharedPtr<ui::Element> Content(StringView id) const noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

    // index번째 등록의 ID와 표시 이름이다(Window 메뉴 — 등록 순서, 넘으면 빈 값). 이름은 다음
    // 등록·빼기까지 유효하다(메뉴 항목은 복제해 묶는다).
    StringView IdAt(usize index) const noexcept;
    const Text& DisplayNameAt(usize index) const noexcept;
    // index번째 등록의 Window 메뉴 툴팁이다(없거나 넘으면 빈 Text — 유효 기간은 표시 이름과 같다).
    const Text& ToolTipAt(usize index) const noexcept;
    // index번째 패널의 탭 아이콘이다(넘는 번호는 빈 키).
    ui::VectorImageKey IconAt(usize index) const noexcept;
    // index번째 패널의 메뉴 자리다(넘는 번호는 Hidden).
    PanelMenuPlace MenuPlaceAt(usize index) const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : id(allocator), owner(allocator) {
        }

        String id;
        Text displayName;
        // 탭에 대신 보일 이름이다(SetTitle — 비면 displayName).
        Text title;
        Text toolTip;
        String owner;
        PanelContentFactory makeContent;
        Vec2 windowSize = PanelDefaultWindowSize;
        ui::VectorImageKey icon;
        PanelMenuPlace menu = PanelMenuPlace::LevelEditor;
        PanelSidePlace side;
        // 마지막으로 만든 내용의 약한 참조다.
        WeakPtr<ui::Element> content;
        // 자리에 넣은 요소다(내용이거나, 단추 줄과 내용을 묶은 것 — 옆 칸 패널만).
        WeakPtr<ui::Element> hosted;
        // 마지막으로 만든 탭 머리나 옆 칸 머리의 이름이다.
        WeakPtr<ui::TextLabel> header;

        const Text& TabName() const noexcept {
            return title.IsEmpty() ? displayName : title;
        }
    };

    Entry* Find(StringView id) noexcept;
    // 열린 패널을 닫는다(주 독 영역, 아니면 창 자리 — 실패는 Warning).
    void ClosePanel(StringView id) noexcept;
    const Entry* Find(StringView id) const noexcept;
    // spawner 중계: id 항목의 머리와 내용을 만든다(빠졌으면 NotFound).
    Result<ui::DockTabViews> Spawn(StringView id, Allocator& allocator) noexcept;
    // 등록부 수명 동안 사는 id 문자열이다(없으면 빈 값).
    StringView StableId(StringView id) const noexcept;
    // 탭이나 옆 칸에 넣을 요소를 만든다(옆 칸 패널은 자리를 옮기는 단추를 함께 만든다).
    Result<SharedPtr<ui::Element>> MakeHosted(Entry& entry, Allocator& allocator,
                                              StringView id) noexcept;
    // 단추를 내용 위의 줄에 둔다(내용이 단추를 받지 않을 때). id 패널이 옆 칸에 있으면 줄은 접힌다.
    // id는 등록부 수명 동안 사는 문자열이다.
    Result<SharedPtr<ui::Element>> AddButtonRow(Allocator& allocator, StringView id,
                                                const SharedPtr<ui::Element>& button,
                                                const SharedPtr<ui::Element>& content) noexcept;
    // 패널을 옆 칸에 연다. hosted가 비었으면 내용을 새로 만든다.
    Result<void> OpenInSide(Entry& entry, SharedPtr<ui::Element> hosted) noexcept;
    // 옆 칸을 뺀 자리에 패널을 연다(20.12절 STD167).
    Result<void> OpenInLayout(const Entry& entry) noexcept;
    // 항목 내용을 셸 재료로 만든다(host·panel은 그 자리 — 실패는 Error 로그).
    Result<SharedPtr<ui::Element>> Build(Entry& entry, Allocator& allocator, PanelHost* host,
                                         StringView panel,
                                         const SharedPtr<ui::Element>& barEnd) noexcept;

    Allocator& allocator_;
    ui::DockManager& area_;
    PanelLabelFactory makeLabel_;
    PanelServices services_;
    PanelWindowHost* windowHost_ = nullptr;
    PanelSideHost* sideHost_ = nullptr;
    Delegate<void()> areaRevealer_;
    Array<UniquePtr<Entry>> entries_;
    // 독 영역에 spawner를 올린 id다(독 영역에는 등록 해제가 없어 빼지 않는다 — 같은 id를 다시
    // 등록하면 있는 spawner를 그대로 쓴다). spawner 중계가 이 문자열을 가리킨다.
    Array<UniquePtr<String>> spawned_;
};

} // namespace rocks::editor
