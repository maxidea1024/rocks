#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Clothing/ClothCreatePanel.h"
#include "../Private/MeshDetailsLayout.h"
#include "../Private/Preview/MeshSectionMenu.h"
#include "MeshClothTestSupport.h"
#include "MeshPreviewSectionTestSupport.h"

#include <Mesh/Common/MeshSectionInfoEntry.h>
#include <Mesh/SkeletalMesh/SkeletalMeshClothBinding.h>
#include <UiFramework/Menus/MenuRow.h>

// 스킨 메시 섹션 메뉴의 시험이다(Docs/Design/MeshEditor 13.9절 MX5c): 오른쪽 클릭이 여는 메뉴의
// 글과 켜짐 조건, 입히기·벗기기·만들기·LOD 만들기·마지막 LOD, 메뉴가 열린 동안 바뀐 문서.
namespace mesh_section_menu_tests_file {

using namespace mesh_cloth_test;
using namespace mesh_preview_section_test;
using editor::ClothCreatePanel;
using editor::MeshSectionMenu;
using editor::MeshSectionRef;

namespace {

constexpr StringView ApplyLabel = "Apply Clothing Data...";
constexpr StringView RemoveLabel = "Remove Clothing Data";
constexpr StringView CreateLabel = "Create Clothing Data from Section";
constexpr StringView CreateLodLabel = "Create Clothing LOD from Section";
constexpr uint32 Belt = 1;

// 메뉴가 닫혀도 남는 만들기 판이다.
struct HeldPanel {
    explicit operator bool() const noexcept {
        return holder && panel != nullptr;
    }

    ClothCreatePanel* operator->() const noexcept {
        return panel;
    }

    SharedPtr<ui::Element> holder;
    ClothCreatePanel* panel = nullptr;
};

// 스킨 메시 창에서 섹션을 오른쪽 클릭하는 시험대다. cloths면 메시에 천 둘(Cloak·Belt)이 있다.
struct SectionMenuBench {
    explicit SectionMenuBench(bool cloths) noexcept
        : notices(scene.allocator, ""), settings(worlds), inspector(scene.allocator),
          renderer(worlds) {
        if (!scene.ready || !worlds.registered || !settings.ready || !inspector.ready ||
            (cloths && !AddCloths(scene, false))) {
            return;
        }

        auto made = UniquePtr<SectionBench>::TryMake(
            scene.allocator, scene, MeshEditorKind::Skeletal, worlds, &inspector, &notices);
        if (!made || !made.Value()->ready || !renderer.Attach()) {
            return;
        }

        bench = Move(made.Value());
        ready = GiveSkinnedLods(*worlds.last, worlds.allocator, 1) && renderer.Frame();
    }

    // 섹션을 오른쪽 클릭해 메뉴를 연다.
    bool Open(uint32 section) noexcept {
        bench->Click(input::MouseButton::Right);
        return bench->Answer(renderer.body, section) && bench->Frame() && Menu() != nullptr;
    }

    ui::Element* Menu() noexcept {
        return bench->Viewport().ContextMenu();
    }

    static ui::MenuRow* RowIn(ui::Element* menu, StringView text) noexcept {
        return FindPart<ui::MenuRow>(
            menu, [text](const ui::MenuRow& row) noexcept { return row.LabelText() == text; });
    }

    bool Enabled(StringView label) noexcept {
        const ui::MenuRow* row = RowIn(Menu(), label);
        CHECK(row != nullptr);
        return row != nullptr && row->IsEnabled();
    }

    bool Invoke(StringView label) noexcept {
        ui::MenuRow* row = RowIn(Menu(), label);
        if (row == nullptr || !row->IsEnabled()) {
            return false;
        }

        row->Invoke();
        return bench->Frame();
    }

    // 하위 메뉴 parent를 열어 그 내용을 준다. 실패면 null이다.
    ui::Element* SubMenu(StringView parent) noexcept {
        return Invoke(parent) && Menu() != nullptr ? RowIn(Menu(), parent)->MenuContent() : nullptr;
    }

    // 하위 메뉴 parent의 만들기 판이다. 실패면 비었다.
    HeldPanel Panel(StringView parent) noexcept {
        HeldPanel held;
        held.panel = FindPart<ClothCreatePanel>(
            SubMenu(parent), [](const ClothCreatePanel&) noexcept { return true; });
        if (held.panel != nullptr && held.panel->Parent() != nullptr) {
            held.holder = held.panel->Parent()->FindChild(held.panel);
        }

        return held;
    }

    const MeshDetailsLayout::SectionState& Section(uint32 section) noexcept {
        return *bench->window->window->DetailsLayout()->FindSection(0, section);
    }

    usize UndoCount() noexcept {
        return scene.bodyDoc->History().UndoCount();
    }

    usize ClothCount() noexcept {
        usize count = 0;
        CHECK(scene.ReadBody([&count](const SkeletalMesh& mesh) noexcept {
            count = mesh.clothing.Size();
            return true;
        }));
        return count;
    }

    // 메뉴가 모르는 편집이다.
    bool EditElsewhere() noexcept {
        const StringView fields[] = {"sourceLods"};
        return scene.EditBody(fields, [](SkeletalMesh& mesh) noexcept {
            mesh.sourceLods[0].screenSize.defaultValue += 0.125f;
        });
    }

    Scene scene;
    RecordingWindow notices;
    PreviewWorlds worlds;
    PreviewConfig settings;
    InspectorDetails inspector;
    SectionRenderer renderer;
    UniquePtr<SectionBench> bench;
    bool ready = false;
};

} // namespace

// 오른쪽 클릭은 섹션을 강조하고 그 섹션의 메뉴를 연다. 왼쪽 클릭과 빈 곳은 열지 않는다. 천이 없으면
// 천을 고르는 두 항목이 흐리다.
TEST(MeshSectionMenu_OpensOnRightClick) {
    SectionMenuBench menu(false);
    REQUIRE(menu.ready);
    const usize before = menu.UndoCount();
    menu.bench->Click();
    REQUIRE(menu.bench->Answer(menu.renderer.body, 0));
    CHECK(menu.Menu() == nullptr);
    menu.bench->Click(input::MouseButton::Right);
    REQUIRE(menu.bench->Answer(render::RenderInstanceId{}, render::EditorPickNoSection));
    CHECK(menu.Menu() == nullptr);

    REQUIRE(menu.Open(1));
    CHECK(menu.bench->State().HighlightedSection() == (MeshSectionRef{0, 1}));
    CHECK(FindText(menu.Menu(), "LOD0 - Section 1") != nullptr);
    CHECK(!menu.Enabled(ApplyLabel) && !menu.Enabled(RemoveLabel));
    CHECK(menu.Enabled(CreateLabel) && !menu.Enabled(CreateLodLabel));
    CHECK(menu.Enabled("Generate section 1 up to LOD 0"));
    // 다시 누르면 새 섹션의 메뉴다.
    menu.bench->Viewport().CloseContextMenu();
    REQUIRE(menu.Open(0));
    CHECK(FindText(menu.Menu(), "LOD0 - Section 0") != nullptr);
    CHECK(menu.UndoCount() == before && menu.notices.notices == 0u);

    // 답이 왔을 때 단추를 누르고 있으면 강조만 하고 열지 않는다.
    menu.bench->Viewport().CloseContextMenu();
    menu.bench->Click(input::MouseButton::Right);
    ui::PointerEvent press{ui::PointerEventType::Down, SectionClickAt};
    press.button = input::MouseButton::Right;
    REQUIRE(menu.bench->app.RoutePointer(press));
    REQUIRE(menu.bench->Answer(menu.renderer.body, 1));
    CHECK(menu.Menu() == nullptr);
    CHECK(menu.bench->State().HighlightedSection() == (MeshSectionRef{0, 1}));
    press.type = ui::PointerEventType::Up;
    REQUIRE(menu.bench->app.RoutePointer(press));
    REQUIRE(menu.bench->Answer(menu.renderer.body, 1) && menu.Menu() != nullptr);

    // 창을 놓으면 메뉴도 닫힌다.
    menu.bench->window->window->Release();
    CHECK(menu.Menu() == nullptr);
}

// Apply는 천 LOD마다 항목 하나고, 고르면 섹션을 묶는다. 묶인 섹션은 벗기기만 켜진다. 벗기면
// 처음으로 돌아온다.
TEST(MeshSectionMenu_AppliesAndRemovesCloth) {
    SectionMenuBench menu(true);
    REQUIRE(menu.ready);
    const usize before = menu.UndoCount();
    REQUIRE(menu.Open(1));
    CHECK(menu.Enabled(ApplyLabel) && !menu.Enabled(RemoveLabel));
    CHECK(menu.Enabled(CreateLabel) && menu.Enabled(CreateLodLabel));
    ui::Element* const cloths = menu.SubMenu(ApplyLabel);
    REQUIRE(cloths != nullptr);
    CHECK(SectionMenuBench::RowIn(cloths, "Cloak - LOD0") != nullptr);
    CHECK(SectionMenuBench::RowIn(cloths, "Cloak - LOD1") != nullptr);
    ui::MenuRow* const belt = SectionMenuBench::RowIn(cloths, "Belt - LOD0");
    REQUIRE(belt != nullptr);
    belt->Invoke();
    CHECK(menu.Menu() == nullptr);
    CHECK(menu.UndoCount() == before + 1);
    CHECK(menu.Section(1).cloth == Belt && menu.Section(1).clothLod == 0u);
    CHECK(menu.Section(0).cloth == MeshDetailsLayout::NoCloth);

    REQUIRE(menu.Open(1));
    CHECK(!menu.Enabled(ApplyLabel) && menu.Enabled(RemoveLabel));
    CHECK(!menu.Enabled(CreateLabel) && !menu.Enabled(CreateLodLabel));
    REQUIRE(menu.Invoke(RemoveLabel));
    CHECK(menu.UndoCount() == before + 2);
    CHECK(menu.Section(1).cloth == MeshDetailsLayout::NoCloth);
    CHECK(menu.notices.notices == 0u);
}

// 만들기 판은 메시 이름에서 온 이름으로 시작한다. Create는 메뉴를 닫고 실행 취소 하나로 만들고
// 강조와 격리를 푼다.
TEST(MeshSectionMenu_CreatesCloth) {
    SectionMenuBench menu(false);
    REQUIRE(menu.ready);
    const usize before = menu.UndoCount();
    menu.bench->State().IsolateSection({.lod = 0, .section = 1});
    REQUIRE(menu.Open(1));
    const HeldPanel panel = menu.Panel(CreateLabel);
    REQUIRE(panel && panel->NameBox() != nullptr);
    CHECK(panel->NameBox()->Editor().GetText() == "Body_Clothing");
    REQUIRE(panel->RemoveFromMesh()->SetState(ui::CheckState::Checked));
    panel->Create();
    CHECK(menu.Menu() == nullptr);
    CHECK(menu.UndoCount() == before + 1);
    CHECK(menu.scene.ReadBody([&menu](const SkeletalMesh& mesh) noexcept {
        return mesh.clothing.Size() == 1 &&
               NameIs(menu.scene, mesh.clothing[0].name, "Body_Clothing") &&
               mesh.sourceLods[0].clothBindings.IsEmpty() && mesh.sectionInfo.Size() == 1 &&
               mesh.sectionInfo[0].section == 1 && mesh.sectionInfo[0].info.disabled;
    }));
    CHECK(!menu.bench->State().HighlightedSection().HasValue());
    CHECK(!menu.bench->State().IsolatedSection().HasValue());
    CHECK(menu.notices.notices == 0u);

    // 빈 이름은 만들지 못한다. 알림이 뜨고 강조는 남는다.
    REQUIRE(menu.Open(0));
    const HeldPanel refused = menu.Panel(CreateLabel);
    REQUIRE(refused && refused->NameBox()->Editor().SetText(""));
    refused->Create();
    CHECK(menu.Menu() == nullptr);
    CHECK(menu.notices.notices == 1u);
    CHECK(menu.ClothCount() == 1u && menu.UndoCount() == before + 1);
    CHECK(menu.bench->State().HighlightedSection() == (MeshSectionRef{0, 0}));
}

// LOD 만들기 판은 메시의 천을 대상으로 보이고, 고른 천 끝에 LOD를 더한다.
TEST(MeshSectionMenu_CreatesClothLod) {
    SectionMenuBench menu(true);
    REQUIRE(menu.ready);
    const usize before = menu.UndoCount();
    REQUIRE(menu.Open(0));
    const HeldPanel panel = menu.Panel(CreateLodLabel);
    REQUIRE(panel && panel->TargetCombo() != nullptr);
    CHECK(!panel->CanCreate());
    panel->SelectTarget(Belt);
    panel->SelectTargetLod(1);
    REQUIRE(panel->CanCreate());
    REQUIRE(panel->RemoveFromMesh()->SetState(ui::CheckState::Checked));
    REQUIRE(panel->RemapParameters()->SetState(ui::CheckState::Checked));
    panel->Create();
    CHECK(menu.Menu() == nullptr);
    CHECK(menu.UndoCount() == before + 1);
    // 섹션을 묶지는 않는다. 앞 LOD에 마스크가 없어 새 LOD에도 없다(옮기지 않으면 하나가 생긴다).
    CHECK(menu.scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.clothing.Size() == 2 && mesh.clothing[Belt].lods.Size() == 2 &&
               mesh.clothing[Belt].lods[1].weightMaps.IsEmpty() &&
               mesh.sourceLods[0].clothBindings.IsEmpty() && mesh.sectionInfo.Size() == 1 &&
               mesh.sectionInfo[0].section == 0 && mesh.sectionInfo[0].info.disabled;
    }));
    CHECK(!menu.bench->State().HighlightedSection().HasValue());
}

// LOD 항목은 그 LOD까지만 섹션을 쓰게 한다(Details의 Generate Up To와 같은 값).
TEST(MeshSectionMenu_SetsGenerateUpTo) {
    SectionMenuBench menu(false);
    REQUIRE(menu.ready);
    const usize before = menu.UndoCount();
    CHECK(menu.Section(1).info.generateUpToLodIndex == -1);
    REQUIRE(menu.Open(1));
    REQUIRE(menu.Invoke("Generate section 1 up to LOD 0"));
    CHECK(menu.UndoCount() == before + 1);
    CHECK(menu.scene.bodyDoc->History().NextUndoTitle() == "Set Generate Up To");
    CHECK(menu.Section(1).info.generateUpToLodIndex == 0);
    CHECK(menu.Section(0).info.generateUpToLodIndex == -1);
}

// 메뉴가 열린 동안 문서가 바뀌면 어느 항목도 고치지 않는다.
TEST(MeshSectionMenu_IgnoresChangedDocument) {
    SectionMenuBench menu(true);
    REQUIRE(menu.ready);
    REQUIRE(menu.Open(1));
    REQUIRE(menu.EditElsewhere());
    usize recorded = menu.UndoCount();
    WarningCapture warnings;
    ui::Element* const cloths = menu.SubMenu(ApplyLabel);
    REQUIRE(cloths != nullptr);
    SectionMenuBench::RowIn(cloths, "Belt - LOD0")->Invoke();
    CHECK(menu.UndoCount() == recorded && warnings.Take() == 1u);
    CHECK(menu.Section(1).cloth == MeshDetailsLayout::NoCloth);

    REQUIRE(menu.Open(1));
    const HeldPanel panel = menu.Panel(CreateLabel);
    REQUIRE(panel && menu.EditElsewhere());
    recorded = menu.UndoCount();
    panel->Create();
    CHECK(menu.Menu() == nullptr);
    CHECK(menu.UndoCount() == recorded && menu.ClothCount() == 2u && warnings.Take() == 1u);

    REQUIRE(menu.Open(1));
    const HeldPanel lods = menu.Panel(CreateLodLabel);
    REQUIRE(lods && menu.EditElsewhere());
    recorded = menu.UndoCount();
    lods->SelectTarget(Belt);
    lods->SelectTargetLod(1);
    lods->Create();
    CHECK(menu.UndoCount() == recorded && warnings.Take() == 1u);

    REQUIRE(menu.Open(1));
    REQUIRE(menu.EditElsewhere());
    recorded = menu.UndoCount();
    REQUIRE(menu.Invoke("Generate section 1 up to LOD 0"));
    CHECK(menu.UndoCount() == recorded && warnings.Take() == 1u);

    // 입힌 섹션의 벗기기도 같다.
    menu.bench->window->window->DetailsLayout()->SetSectionCloth(0, 1, Belt, 0);
    REQUIRE(menu.Open(1));
    REQUIRE(menu.EditElsewhere());
    recorded = menu.UndoCount();
    REQUIRE(menu.Invoke(RemoveLabel));
    CHECK(menu.UndoCount() == recorded && warnings.Take() == 1u);
    CHECK(menu.Section(1).cloth == Belt);
    CHECK(menu.notices.notices == 0u);
}

} // namespace mesh_section_menu_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
