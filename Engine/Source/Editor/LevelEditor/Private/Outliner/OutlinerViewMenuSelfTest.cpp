#include "OutlinerView.h"

#include "../Placement/PlacementMenus.h"
#include "OutlinerMenus.h"
#include "OutlinerViewWarnings.h"

#include <Base/Guid.h>
#include <Core/Optional.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>

// Outliner 문맥 메뉴의 등록부 검사다(Docs/Design/RocksStrata 25장 25.6절 — 셸 self-test 때, 레벨
// 없이도 한다): 묶음 순서가 STD82와 같고 메뉴가 만들어진다. 등록부 위젯 채우기도 본다 — 채우는 중
// 등록은 Busy, 채우는 중 놓은 소유자는 채우기가 끝난 뒤 빠지고, 문맥에 명령 목록이 없는 명령 항목은
// Warning 뒤 빠지며 메뉴는 만들어진다.
namespace rocks::editor {

namespace {

// 시험 소유자·묶음·항목 이름이다.
constexpr StringView MenuProbeOwner = "OutlinerSelfTest";
constexpr StringView MenuProbeOtherOwner = "OutlinerSelfTestOther";
constexpr StringView MenuProbeSection = "SelfTestProbe";
constexpr StringView MenuProbeBusySection = "SelfTestBusy";
constexpr StringView MenuProbeOtherSection = "SelfTestOther";
constexpr StringView MenuProbeReleasedEntry = "SelfTestReleased";
// 시험 항목 레이블이다(번역하지 않는 시험 문구).
constexpr TextLiteral MenuProbeReleasedLabel = Invariant("SelfTestReleased");
constexpr StringView MenuProbeCommandEntry = "SelfTestCommand";
// 어느 명령 목록에도 없는 명령 id다(문맥에 명령 목록이 없는 경우를 본다).
constexpr Guid MenuProbeMissingCommand{0x4F55544C4D454E55ull, 1};

// 채우는 중 시험 동적 묶음이 본 것이다.
struct OutlinerMenuProbe {
    MenuRegistry* registry = nullptr;
    const MenuOwnerToken* owner = nullptr;
    MenuOwnerToken* other = nullptr;
    bool called = false;
    bool busy = false;
};

bool IsNameIn(Span<const StringView> names, StringView name) noexcept {
    for (const StringView candidate : names) {
        if (candidate == name) {
            return true;
        }
    }

    return false;
}

// 메뉴에 expected의 묶음이 모두 이 차례로 있는지다(Outline — 목록을 못 얻으면 거짓). 다른 모듈도
// 묶음을 더하므로(58장 레벨 메시 묶기) expected에 없는 묶음은 건너뛴다.
bool OutlinerMenuHasSections(MenuRegistry& registry, Allocator& allocator,
                             Span<const StringView> expected) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!registry.Outline(OutlinerContextMenuName, outline)) {
        return false;
    }

    usize found = 0;
    for (const MenuOutlineItem& item : outline) {
        if (item.kind != MenuOutlineKind::Section || !IsNameIn(expected, item.name)) {
            continue;
        }

        if (found == expected.Size() || item.name != expected[found]) {
            return false;
        }

        ++found;
    }

    return found == expected.Size();
}

// 시험이 더한 묶음이 하나라도 남았는지다(목록을 못 얻으면 참).
bool OutlinerMenuHasProbeSections(MenuRegistry& registry, Allocator& allocator) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!registry.Outline(OutlinerContextMenuName, outline)) {
        return true;
    }

    for (const MenuOutlineItem& item : outline) {
        if (item.kind == MenuOutlineKind::Section &&
            (item.name == MenuProbeSection || item.name == MenuProbeBusySection ||
             item.name == MenuProbeOtherSection)) {
            return true;
        }
    }

    return false;
}

// 메뉴에 이름 붙은 항목이 있는지다(entry가 있으면 항목 종류도 같아야 한다).
bool OutlinerMenuHasEntry(MenuRegistry& registry, Allocator& allocator, StringView name,
                          Optional<MenuEntryKind> entry = {}) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!registry.Outline(OutlinerContextMenuName, outline)) {
        return false;
    }

    for (const MenuOutlineItem& item : outline) {
        if (item.kind == MenuOutlineKind::Entry && item.name == name) {
            return !entry || item.entry == entry.Value();
        }
    }

    return false;
}

} // namespace

bool OutlinerView::CheckContextMenu() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    if (!expect(menus_ != nullptr, "the Outliner has the shell menu registry")) {
        return false;
    }

    MenuRegistry& registry = *menus_;
    // World 줄 Hierarchy는 맨 앞(41장 41.4절 5), Asset Options는 ActorEdit 앞, Actor Options는
    // ActorEdit 뒤, Preview는 그 뒤, 배치 묶음은 History 앞이다(36장 36.3절 17·19·20, 54.7절).
    const StringView shellSections[] = {OutlinerWorldSection,        OutlinerActorAssetSection,
                                        OutlinerActorEditSection,    OutlinerActorOptionsSection,
                                        OutlinerActorPreviewSection, OutlinerPlaceActorsSection,
                                        OutlinerHistorySection,      OutlinerCurrentFolderSection};
    expect(OutlinerMenuHasSections(registry, allocator_, shellSections),
           "the Outliner context menu has the World, ActorAsset, ActorEdit, ActorOptions, "
           "ActorPreview, PlaceActors and History sections");
    // Duplicate·Delete·Rename은 Generic 명령 항목이고 범위 목록이 있다(26장 STD88·STD89).
    expect(
        OutlinerMenuHasEntry(registry, allocator_, OutlinerDuplicateEntry, MenuEntryKind::Command),
        "the Outliner context menu has the Duplicate command entry");
    expect(OutlinerMenuHasEntry(registry, allocator_, OutlinerRenameEntry, MenuEntryKind::Command),
           "the Outliner context menu has the Rename command entry");
    expect(OutlinerMenuHasEntry(registry, allocator_, OutlinerDeleteEntry, MenuEntryKind::Command),
           "the Outliner context menu has the Delete command entry");
    expect(static_cast<bool>(commands_), "the Outliner has its scoped command list");
    expect(static_cast<bool>(MakeContextMenu()),
           "the Outliner context menu is built from the registry");

    auto owner = registry.CreateOwner(MenuProbeOwner);
    auto other = registry.CreateOwner(MenuProbeOtherOwner);
    if (!expect(owner && other, "self-test menu owners can be made")) {
        return false;
    }

    OutlinerMenuProbe probe{
        .registry = &registry, .owner = &owner.Value(), .other = &other.Value()};
    auto added = registry.AddEntry(
        other.Value(), OutlinerContextMenuName, MenuProbeOtherSection,
        {.kind = MenuEntryKind::Action,
         .name = MenuProbeReleasedEntry,
         .label = MenuProbeReleasedLabel,
         .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}});
    if (added) {
        OutlinerMenuProbe* seen = &probe;
        added = registry.AddDynamicSection(
            owner.Value(), OutlinerContextMenuName, {.name = MenuProbeSection},
            {.menu = MenuDynamicFill::CreateLambda(
                 [seen](ui::MenuBuilder&, const MenuFillContext&) noexcept -> Result<void> {
                     seen->called = true;
                     auto busy = seen->registry->AddSection(*seen->owner, OutlinerContextMenuName,
                                                            {.name = MenuProbeBusySection});
                     seen->busy = !busy && busy.Error() == ErrorCode::Busy;
                     seen->other->Reset();
                     return Result<void>::Success();
                 })});
    }

    if (added) {
        added = registry.AddEntry(owner.Value(), OutlinerContextMenuName, MenuProbeSection,
                                  {.kind = MenuEntryKind::Command,
                                   .name = MenuProbeCommandEntry,
                                   .command = MenuProbeMissingCommand});
    }

    if (!expect(static_cast<bool>(added), "self-test menu entries can be added")) {
        return false;
    }

    expect(OutlinerMenuHasEntry(registry, allocator_, MenuProbeReleasedEntry),
           "the other self-test owner's entry is in the Outliner context menu");
    expect(static_cast<bool>(MakeContextMenu()),
           "the Outliner context menu is built past a command it cannot find");
    expect(probe.called, "the self-test dynamic section is filled");
    expect(probe.busy, "the registry refuses changes while it fills (Busy)");
    expect(!OutlinerMenuHasEntry(registry, allocator_, MenuProbeReleasedEntry),
           "an owner released while filling is removed after the fill");
    owner.Value().Reset();
    expect(OutlinerMenuHasSections(registry, allocator_, shellSections),
           "releasing the self-test owner leaves the Outliner sections");
    expect(!OutlinerMenuHasProbeSections(registry, allocator_),
           "releasing the self-test owners removes their sections");
    return passed;
}

} // namespace rocks::editor
