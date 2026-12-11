#pragma once

#include <EditorFramework/Menus/MenuBarItem.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuKind.h>
#include <EditorFramework/Menus/MenuOutlineItem.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/MenuRegistryListener.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks::editor {

namespace detail {
struct MenuRecord;
struct MenuOwnerRecord;
struct MenuGenerated;
} // namespace detail

// 이름 붙은 메뉴 등록부다(Docs/Design/RocksStrata 25장 — UE 5.8 UToolMenus). 셸이 주 메뉴·문맥
// 메뉴·툴바를 이름(점으로 나눈 계층 — "Shell.MainMenu.File")으로 등록하고, 기능 모듈이 소유자
// 토큰으로 묶음·항목·동적 묶음을 더한다. 메뉴는 열 때마다 등록부에서 채운다(Fill·FillToolBar —
// 부모 메뉴부터 합치고 자리 규칙 MenuInsert로 놓는다). 토큰을 놓으면 그 소유자가 더한 것이 모두
// 빠진다. 등록 안 된 이름에도 더할 수 있다(등록되면 보인다 — UE ExtendMenu). 이름·묶음 이름·항목
// 이름은 복사해 쥔다. 소유 스레드 전용이다.
//
// 사용 예(기능 모듈 Startup):
//   auto owner = registry.CreateOwner("AssetBrowser", context.Lease());
//   registry.AddEntry(owner.Value(), "Shell.MainMenu.File", "FileImport",
//                     {.name = "Import", .label = Loc("AssetBrowser.Import", "Import..."),
//                      .action = {.execute = ...},
//                      .insert = {.position = MenuInsertPosition::Before, .target = "Exit"}});
//   owner_ = Move(owner.Value());   // Shutdown: owner_.Reset();
//
// 오류(등록 API 공통): 토큰이 이 등록부의 활성 소유자가 아니면 InvalidArgument, 메뉴 이름이
// 비었거나 공백을 품으면 InvalidArgument, 채우는 중이면 Busy, 할당 실패 OutOfMemory.
class ROCKS_EDITORFRAMEWORK_API MenuRegistry {
public:
    explicit MenuRegistry(Allocator& allocator) noexcept;
    ~MenuRegistry() noexcept;

    MenuRegistry(const MenuRegistry&) = delete;
    MenuRegistry& operator=(const MenuRegistry&) = delete;

    // 소유자를 만든다(STD72). name은 로그용(복사), lease는 소유자가 남은 동안 그 모듈 코드(동작·
    // 채우기 delegate)를 보존한다. 오류: 채우는 중 Busy, 할당 실패.
    Result<MenuOwnerToken> CreateOwner(StringView name, ModuleLease lease = {}) noexcept;

    // 메뉴를 등록한다(STD74). 다른 소유자가 등록한 이름이면 AlreadyExists, 같은 소유자면
    // 형식·부모를 바꾼다. 부모 이름에 공백이 있으면 InvalidArgument다.
    Result<void> RegisterMenu(const MenuOwnerToken& owner, StringView name,
                              const MenuDesc& desc = {}) noexcept;
    // 묶음을 더한다(STD75). 같은 이름 묶음이 있으면 비어 있던 머리글만 채운다(자리는 먼저 것).
    // Before·After인데 target이 비면 InvalidArgument다.
    Result<void> AddSection(const MenuOwnerToken& owner, StringView menu,
                            const MenuSectionDesc& desc) noexcept;
    // 동적 묶음을 더한다(STD77). 같은 이름 묶음에 다른 소유자의 채우기가 있으면 AlreadyExists, 같은
    // 소유자면 바꾼다. 채우기 둘 다 묶여 있지 않으면 InvalidArgument다.
    Result<void> AddDynamicSection(const MenuOwnerToken& owner, StringView menu,
                                   const MenuSectionDesc& desc, MenuSectionFill fill) noexcept;
    // 항목을 section 묶음에 더한다(STD76 — 묶음이 없으면 이 소유자의 기본 자리 묶음으로 만든다).
    // 같은 이름 항목이 다른 소유자 것이면 AlreadyExists, 같은 소유자면 바꾼다. 종류별 필수
    // 값(Action·SubMenu label, Command id, SubMenu 메뉴 이름)이 없거나 자리 target이 비면
    // InvalidArgument다. desc의 글자·동작은 옮겨 쥔다(Text·Delegate는 복사할 수 없다).
    Result<void> AddEntry(const MenuOwnerToken& owner, StringView menu, StringView section,
                          MenuEntryDesc desc) noexcept;

    // 소유자가 등록한 메뉴인지다(자리 메뉴는 거짓).
    bool IsRegistered(StringView menu) const noexcept;
    // 등록된 메뉴의 형식이다(없으면 NotFound).
    Result<MenuKind> KindOf(StringView menu) const noexcept;

    // 메뉴를 펼침 메뉴로 채운다(STD78 — 묶음마다 BeginSection(머리글)과 항목). 하위 메뉴 항목은 열
    // 때 그 메뉴를 같은 문맥으로 채운다(문맥은 값으로 복사 — 가리키는 것은 메뉴가 닫힐 때까지
    // 살아야 한다). 등록 안 된 이름이면 NotFound, 채우기 안에서 다시 부르는 것은 된다. 항목 단위
    // 문제(없는 명령, 동적 묶음 실패, 못 찾은 자리 대상)는 Warning 뒤 그 항목만 빠지거나 끝에
    // 놓인다.
    Result<void> Fill(StringView menu, ui::MenuBuilder& builder,
                      const MenuFillContext& context) noexcept;
    // 메뉴를 툴바로 채운다(25.5절 5 — 동작 → 버튼, 명령 → 명령 버튼, 하위 메뉴 → 콤보 버튼, 구분선,
    // 묶음 → BeginSection(이름)). 오류는 Fill과 같다.
    Result<void> FillToolBar(StringView menu, ui::ToolBarBuilder& builder,
                             const MenuFillContext& context) noexcept;
    // 메뉴 막대의 막대 메뉴를 순서대로 out에 더한다(하위 메뉴 항목 — 다른 종류는 Warning 뒤 뺀다).
    // 등록 안 된 이름이면 NotFound다. out의 menu는 등록부가 바뀌기 전까지만 쓴다.
    Result<void> CollectBarMenus(StringView bar, Array<MenuBarItem>& out) noexcept;
    // 채울 메뉴를 위젯 없이 순서대로 out에 더한다(STD78 — 묶음 시작·동적 채우기 자리·항목, 빈
    // 묶음은 빼지 않는다). 시험·self-test가 자리 풀이를 본다. 등록 안 된 이름이면 NotFound다. out의
    // 문자열은 등록부가 바뀌기 전까지만 쓴다.
    Result<void> Outline(StringView menu, Array<MenuOutlineItem>& out) noexcept;

    // 바뀔 때마다 오르는 번호다(STD80).
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 관찰자를 붙인다(같은 관찰자 두 번은 AlreadyExists). 관찰자는 RemoveListener나 등록부 소멸까지
    // 산다.
    Result<void> AddListener(MenuRegistryListener& listener) noexcept;
    void RemoveListener(MenuRegistryListener& listener) noexcept;

private:
    friend class MenuOwnerToken;

    void Release(uint64 handle) noexcept;
    void ReleaseNow(uint64 handle) noexcept;
    Result<void> CheckOwner(const MenuOwnerToken& owner) const noexcept;
    Result<void> CheckWritable(const MenuOwnerToken& owner, StringView menu) const noexcept;
    detail::MenuRecord* FindMenu(StringView name) const noexcept;
    Result<detail::MenuRecord*> FindOrAddMenu(StringView name) noexcept;
    Result<void> Generate(StringView menu, detail::MenuGenerated& out) noexcept;
    void EndFill() noexcept;
    void Changed() noexcept;

    Allocator& allocator_;
    Array<UniquePtr<detail::MenuRecord>> menus_;
    Array<UniquePtr<detail::MenuOwnerRecord>> owners_;
    Array<MenuRegistryListener*> listeners_;
    // 채우는 중 놓인 소유자다(채우기가 끝나면 뺀다). CreateOwner가 소유자마다 한 칸을 미리 잡아
    // 미루기가 할당으로 실패하지 않는다.
    Array<uint64> pendingReleases_;
    uint64 nextOwner_ = 1;
    uint64 nextOrder_ = 1;
    uint64 revision_ = 0;
    uint32 filling_ = 0;
    // 진행 중인 관찰자 알림 깊이다(0이 아니면 RemoveListener가 칸을 비우기만 한다).
    uint32 notifyDepth_ = 0;
};

} // namespace rocks::editor
