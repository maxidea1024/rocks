#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Text/StringBuilder.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuRow.h>

// 메시 편집기 LOD 범주·섹션 행 시험이다(Docs/Design/MeshEditor 8.6절 10 MX2b2b): 범주 이름·머리 글,
// 섹션 수·No Sections·처음 펼침, 슬롯 콤보(글·Modified·Default·되돌리면 -1·천·범위 밖·읽지 못한
// 원본), 체크마다 쓰기·제목·실행 취소와 다른 LOD 값, 충돌 체크 조건, Generate Up To, Recompute
// Tangents 다섯 항목, Enable·Disable, 행·목록 복사 붙여넣기, 행 상한, 검색 글, 창에 붙은 보기.
namespace mesh_details_section_tests_file {

using namespace mesh_details_test;

namespace {

using SectionFlag = MeshDetailsLayout::SectionFlag;

constexpr Vec2 SectionTestView{800, 600};
constexpr float SectionTestDpi = 1.0f;
constexpr uint32 SectionTestUser = 0;

// root 아래(자기 포함)에서 match가 참인 첫 T다.
template <class T, class Match>
T* FindPart(ui::Element* root, const Match& match) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* self = ui::ElementCast<T>(root); self != nullptr && match(*self)) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* found = FindPart<T>(root->ChildAt(index), match)) {
            return found;
        }
    }

    return nullptr;
}

// 문구가 text인 글자다.
ui::TextLabel* FindText(ui::Element* root, StringView text) noexcept {
    return FindPart<ui::TextLabel>(root, [text](const ui::TextLabel& label) noexcept {
        return ShowsAs(label.BoundText(), text);
    });
}

// 글이 text인 체크다.
ui::CheckBox* FindCheck(ui::Element* root, StringView text) noexcept {
    return FindPart<ui::CheckBox>(
        root, [text](ui::CheckBox& check) noexcept { return FindText(&check, text) != nullptr; });
}

// 지금 글이 text인 콤보다.
ui::ComboButton* FindCombo(ui::Element* root, StringView text) noexcept {
    return FindPart<ui::ComboButton>(root, [text](ui::ComboButton& combo) noexcept {
        return FindText(&combo, text) != nullptr;
    });
}

ui::NumericEntryBox* FindNumber(ui::Element* root) noexcept {
    return FindPart<ui::NumericEntryBox>(root,
                                         [](const ui::NumericEntryBox&) noexcept { return true; });
}

// element 툴팁 글이 text인지다.
bool TipShows(ui::Element* element, StringView text) noexcept {
    if (element == nullptr || !element->HasToolTip()) {
        return false;
    }

    auto tip = element->MakeToolTip();
    return tip && FindText(tip.Value().Get(), text) != nullptr;
}

// 확인 키로 누른다(사용자 조작 — 화면 트리 없이).
void Press(ui::Element& element) noexcept {
    input::InputEvent event;
    event.key = input::Key::Space;
    for (const auto type : {input::InputEventType::KeyDown, input::InputEventType::KeyUp}) {
        event.type = type;
        (void)element.OnKeyEvent(
            {.user = SectionTestUser, .input = event, .action = ui::NavigationAction::Accept});
    }
}

// 숫자 칸에 text를 쳐서 초점을 잃으며 확정한다.
bool TypeNumber(ui::NumericEntryBox& box, StringView text) noexcept {
    ui::SpinBox* spin = box.Spin();
    if (spin == nullptr || spin->Editor() == nullptr) {
        return false;
    }

    input::InputEvent event;
    event.type = input::InputEventType::KeyDown;
    event.key = input::Key::Enter;
    (void)spin->OnKeyEvent({.user = SectionTestUser, .input = event});
    spin->Editor()->OnFocusReceived(SectionTestUser);
    const bool typed = spin->Editor()->SetText(text).IsOk();
    spin->Editor()->OnFocusLost(SectionTestUser);
    return typed;
}

// 메시 문서 하나의 섹션 행이다.
struct Sections : Details {
    Sections(Scene& scene, MeshEditorKind kind) noexcept
        : Details(scene, kind, kind == MeshEditorKind::Skeletal ? scene.bodyDoc : scene.boxDoc,
                  kind == MeshEditorKind::Skeletal ? scene.body : scene.box),
          allocator(scene.allocator),
          type(kind == MeshEditorKind::Skeletal ? "SkeletalMesh" : "StaticMesh") {
    }

    // LOD lod 범주의 path 행 key다(없으면 0).
    uint64 KeyOf(uint32 lod, StringView path) noexcept {
        StringBuilder<> persist(allocator);
        CHECK(persist.TryAppendFormat("{}/LOD{}/{}", type, lod, path));
        const auto field = view->FindField(persist.View());
        return field.IsValid() ? field.Key() : 0;
    }

    uint64 GroupKey(uint32 lod) noexcept {
        return KeyOf(lod, "Sections");
    }

    uint64 SectionKey(uint32 lod, uint32 section) noexcept {
        StringBuilder<> path(allocator);
        CHECK(path.TryAppendFormat("Sections/Section{}", section));
        return KeyOf(lod, path.View());
    }

    SharedPtr<ui::Element> Value(uint32 lod, uint32 section) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(SectionKey(lod, section), item)) {
            return {};
        }

        auto made = Source().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    SharedPtr<ui::Element> NameCell(uint32 lod, uint32 section) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(SectionKey(lod, section), item)) {
            return {};
        }

        auto made = Source().MakeNameElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    // 보이는 이름이 name인 범주 key다(없으면 0).
    uint64 CategoryOf(StringView name) noexcept {
        for (uint32 index = 0; index < Source().RootCount(); ++index) {
            ui::PropertyGridItem item;
            if (Source().Describe(Source().RootKey(index), item) &&
                ShowsAs(item.displayName.text, name)) {
                return Source().RootKey(index);
            }
        }

        return 0;
    }

    // 범주 머리 내용이다(없으면 null).
    SharedPtr<ui::Element> Header(StringView category) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(CategoryOf(category), item)) {
            return {};
        }

        auto made = Source().MakeCategoryHeader(item, allocator);
        CHECK(made.IsOk());
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    // 묶음의 처음 펼침이다(격자 기본의 반대를 주어 배치가 정하는지 본다).
    bool StartsExpanded(uint32 lod, bool fallback) noexcept {
        ui::PropertyGridItem item;
        CHECK(Source().Describe(GroupKey(lod), item));
        return Source().InitialExpansion(item, false, fallback);
    }

    Allocator& allocator;
    StringView type;
};

// 값 칸을 창에 붙여 콤보 메뉴를 여는 자리다.
struct MenuBench {
    MenuBench(Allocator& allocator, const SharedPtr<ui::Element>& content) noexcept
        : app(allocator) {
        auto made = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        REQUIRE(made);
        overlay = made.Value();
        REQUIRE(overlay->TryAddChild(content));
        app.SetRoot(overlay);
        Frame();
    }

    ~MenuBench() noexcept {
        app.SetRoot({});
        app.Shutdown();
    }

    void Frame() noexcept {
        app.BeginFrame();
        REQUIRE(app.PrepareLayout(ui::Geometry::Root(SectionTestView, {}), SectionTestDpi));
    }

    // 열린 combo 메뉴에서 글이 text인 줄이다.
    ui::MenuRow* Row(ui::ComboButton& combo, StringView text) noexcept {
        return FindPart<ui::MenuRow>(combo.MenuContent(), [text](const ui::MenuRow& row) noexcept {
            return row.LabelText() == text;
        });
    }

    bool Open(ui::ComboButton& combo) noexcept {
        const bool opened = combo.Open().IsOk();
        Frame();
        return opened && combo.IsOpen();
    }

    ui::Application app;
    SharedPtr<ui::Overlay> overlay;
};

// Warning 이상 로그를 센다.
class WarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        warnings += event.level >= LogLevel::Warning ? 1 : 0;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

// 시험 하나 동안 설치하는 Manual LogSystem이다.
struct WarningCapture {
    WarningCapture() noexcept : logs(allocator, MakeConfig()) {
        REQUIRE(logs.AddSink(sink));
        REQUIRE(logs.Start());
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    // 앞서 부른 뒤로 남은 Warning 수다.
    uint32 Take() noexcept {
        logs.Pump();
        const uint32 taken = sink.warnings;
        sink.warnings = 0;
        return taken;
    }

    SystemAllocator allocator;
    WarningSink sink;
    LogSystem logs;
};

// 섹션 체크 하나의 기대다.
struct FlagCase {
    SectionFlag flag;
    bool MeshSectionInfo::* value;
    StringView label;
    StringView set;
    StringView clear;
};

} // namespace

// 정적 메시: "LOD 0" 범주가 Material Slots 뒤에 있고 머리에 삼각형 수가 있다. 묶음은 처음 접혀
// 있고 섹션 행 둘, 슬롯 콤보는 이름 대응·항목 번호를 보인다. 이름 칸은 기본이다.
TEST(MeshDetailsSections_StaticCategoryAndRows) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    CHECK(details.layout->LodCount() == 1u);
    CHECK(details.layout->SectionCount(0) == 2u);
    CHECK(details.layout->SectionCount(1) == 0u);
    CHECK(details.layout->FindSection(0, 2) == nullptr);
    CHECK(details.RootName(0) == CategoryName);
    CHECK(details.CategoryOf("LOD 0") != 0u);
    CHECK(details.CategoryOf("LOD 1") == 0u);

    SharedPtr<ui::Element> header = details.Header("LOD 0");
    REQUIRE(header);
    CHECK(FindText(header.Get(), "Triangles: 2") != nullptr);
    CHECK(FindText(header.Get(), "[generated]") == nullptr);

    const uint64 group = details.GroupKey(0);
    REQUIRE(group != 0u);
    CHECK(details.Source().ChildCount(group) == 2u);
    CHECK(!details.StartsExpanded(0, true));
    CHECK(details.SectionKey(0, 1) != 0u);
    CHECK(details.KeyOf(0, "Sections/NoSections") == 0u);
    CHECK(details.Source().CanCopy(group));
    CHECK(!details.NameCell(0, 0));

    SharedPtr<ui::Element> first = details.Value(0, 0);
    SharedPtr<ui::Element> second = details.Value(0, 1);
    REQUIRE(FindCombo(first.Get(), "[0] Red") != nullptr);
    CHECK(FindCombo(first.Get(), "[0] Red")->IsEnabled());
    CHECK(FindCombo(second.Get(), "[3] Extra") != nullptr);

    // 생성 LOD면 머리 글이 늘고, 되돌리면 없어진다.
    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBox(lods, [](StaticMesh& mesh) noexcept {
        mesh.sourceLods[0].reduction.percentTriangles = 0.5f;
    }));
    header = details.Header("LOD 0");
    REQUIRE(header);
    CHECK(FindText(header.Get(), "[generated]") != nullptr);
    CHECK(FindText(header.Get(), "Triangles: 2") != nullptr);
}

// 정적 메시 슬롯: 섹션 정보 materialIndex를 쓰고, 다시 짓지 않고 살아 있는 콤보 글을 맞춘다. 같은
// 슬롯은 기록이 없고 없는 슬롯은 쓰지 않는다. 슬롯 수 밖 번호는 번호만 보이며 고칠 수 있다.
TEST(MeshDetailsSections_StaticSlot) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();
    const uint64 rowKey = details.SectionKey(0, 0);
    SharedPtr<ui::Element> value = details.Value(0, 0);
    ui::ComboButton* combo = FindCombo(value.Get(), "[0] Red");
    REQUIRE(combo != nullptr);

    details.layout->SetSectionSlot(0, 0, 1);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() ==
          StringView("Staticmesh editor: Section material slot changed"));
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.sectionInfo.Size() == 2 && mesh.sectionInfo[0].section == 0 &&
               mesh.sectionInfo[0].info.materialIndex == 1 &&
               mesh.sectionInfo[1].info.materialIndex == 3;
    }));
    CHECK(details.SectionKey(0, 0) == rowKey);
    CHECK(FindCombo(value.Get(), "[1] Green") == combo);
    // 사용 표도 따라간다(Material Slots 범주 지우기 단추).
    CHECK(!details.layout->IsSlotUsed(0));
    CHECK(details.layout->IsSlotUsed(1));

    details.layout->SetSectionSlot(0, 0, 1);
    details.layout->SetSectionSlot(0, 0, 4);
    details.layout->SetSectionSlot(0, 2, 0);
    CHECK(history.UndoCount() == before + 1);
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(FindCombo(value.Get(), "[0] Red") == combo);

    // 슬롯 이름 바꾸기도 콤보 글을 맞춘다.
    details.layout->RenameSlot(0, "Body");
    CHECK(FindCombo(value.Get(), "[0] Body") == combo);
    details.layout->RenameSlot(0, "");
    CHECK(FindCombo(value.Get(), "[0] None") == combo);

    const StringView table[] = {"sectionInfo"};
    REQUIRE(scene.EditBox(
        table, [](StaticMesh& mesh) noexcept { mesh.sectionInfo[0].info.materialIndex = 9; }));
    SharedPtr<ui::Element> missing = details.Value(0, 1);
    combo = FindCombo(missing.Get(), "[9]");
    REQUIRE(combo != nullptr);
    CHECK(combo->IsEnabled());
    details.layout->SetSectionSlot(0, 1, 2);
    CHECK(FindCombo(missing.Get(), "[2] None") == combo);
}

// 정적 메시 체크: 다섯 모두 누르면 섹션 정보 한 칸만 바뀌고 UE 제목이며, 다시 누르면 되돌리는
// 제목, 실행 취소면 체크가 따라간다. 섹션 1의 슬롯 번호는 그대로다.
TEST(MeshDetailsSections_StaticFlags) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    SharedPtr<ui::Element> value = details.Value(0, 1);
    const FlagCase cases[] = {
        {SectionFlag::CastShadow, &MeshSectionInfo::castShadow, "Cast Shadow",
         "Staticmesh editor: Set Shadow Casting For section",
         "Staticmesh editor: Clear Shadow Casting For section"},
        {SectionFlag::EnableCollision, &MeshSectionInfo::enableCollision, "Enable Collision",
         "Staticmesh editor: Set Collision For section",
         "Staticmesh editor: Clear Collision For section"},
        {SectionFlag::VisibleInRayTracing, &MeshSectionInfo::visibleInRayTracing,
         "Visible In Ray Tracing",
         "Staticmesh editor: Set VisibleInRayTracing For section, the section will be visible in "
         "ray tracing effects",
         "Staticmesh editor: Clear VisibleInRayTracing For section"},
        {SectionFlag::AffectDistanceFieldLighting, &MeshSectionInfo::affectDistanceFieldLighting,
         "Affect Distance Field Lighting",
         "Staticmesh editor: Set AffectDistanceFieldLighting For section, the section will be "
         "affect distance field lighting",
         "Staticmesh editor: Clear AffectDistanceFieldLighting For section"},
        {SectionFlag::ForceOpaque, &MeshSectionInfo::forceOpaque, "Force Opaque",
         "Staticmesh editor: Set Force Opaque For section, the section will be considered opaque "
         "in ray tracing effects",
         "Staticmesh editor: Clear Force Opaque For section"},
    };
    MeshSectionInfo expected;
    REQUIRE(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
        expected = mesh.sectionInfo[0].info;
        return true;
    }));
    const auto stored = [&]() noexcept {
        return scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            const MeshSectionInfo& info = mesh.sectionInfo[0].info;
            for (const FlagCase& one : cases) {
                if (info.*one.value != expected.*one.value) {
                    return false;
                }
            }

            return mesh.sectionInfo.Size() == 1 && info.materialIndex == 3;
        });
    };

    for (const FlagCase& one : cases) {
        ui::CheckBox* check = FindCheck(value.Get(), one.label);
        REQUIRE(check != nullptr);
        CHECK(check->IsEnabled());
        const bool start = expected.*one.value;
        CHECK((check->GetState() == ui::CheckState::Checked) == start);
        const usize before = history.UndoCount();
        for (const bool on : {!start, start}) {
            Press(*check);
            expected.*one.value = on;
            CHECK(stored());
            CHECK((check->GetState() == ui::CheckState::Checked) == on);
            CHECK(history.NextUndoTitle() == (on ? one.set : one.clear));
        }

        CHECK(history.UndoCount() == before + 2);
        REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
        expected.*one.value = !start;
        CHECK((check->GetState() == ui::CheckState::Checked) == !start);
        REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
        expected.*one.value = start;
        CHECK(stored());

        // 같은 값은 기록이 없다.
        details.layout->SetSectionFlag(0, 1, one.flag, start);
        CHECK(history.UndoCount() == before);
    }
}

// Enable Collision은 lodForCollision이 이 LOD일 때만 켜지고 툴팁이 바뀐다(다시 짓지 않음).
TEST(MeshDetailsSections_CollisionLod) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> value = details.Value(0, 0);
    ui::CheckBox* check = FindCheck(value.Get(), "Enable Collision");
    REQUIRE(check != nullptr);
    CHECK(check->IsEnabled());
    CHECK(TipShows(check, "Controls whether this section ever has per-poly collision. Disabling "
                          "this where possible will lower memory usage for this mesh."));
    const StringView fields[] = {"lodForCollision"};
    REQUIRE(scene.EditBox(fields, [](StaticMesh& mesh) noexcept { mesh.lodForCollision = 1; }));
    CHECK(!check->IsEnabled());
    CHECK(TipShows(check, "This LOD is not used for collision, see the LODForCollision setting."));
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(check->IsEnabled());
}

// 원본을 읽지 못한 LOD: 섹션 수는 헤더 값이고, 이름으로 고르던 슬롯은 "Unknown", 항목 번호는 그대로
// 보인다. 슬롯 콤보는 꺼지고 플래그는 쓸 수 있다. 복사는 모르는 슬롯을 적지 않고, 붙여넣은 슬롯은
// 건너뛴다.
TEST(MeshDetailsSections_UnreadableLod) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBox(lods, [](StaticMesh& mesh) noexcept {
        BulkDataRef& topology = mesh.sourceLods[0].source.topology;
        topology.bulkId = 7700;
        ++topology.rawBytes;
    }));
    CHECK(details.layout->SectionCount(0) == 2u);
    SharedPtr<ui::Element> first = details.Value(0, 0);
    SharedPtr<ui::Element> second = details.Value(0, 1);
    ui::ComboButton* unknown = FindCombo(first.Get(), "Unknown");
    ui::ComboButton* entry = FindCombo(second.Get(), "[3] Extra");
    REQUIRE(unknown != nullptr);
    REQUIRE(entry != nullptr);
    CHECK(!unknown->IsEnabled());
    CHECK(!entry->IsEnabled());
    CHECK(TipShows(unknown, "Cannot change the material slot because the source mesh of this LOD "
                            "could not be read."));

    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();
    details.layout->SetSectionSlot(0, 0, 1);
    CHECK(history.UndoCount() == before);
    details.layout->SetSectionFlag(0, 0, SectionFlag::CastShadow, false);
    CHECK(history.UndoCount() == before + 1);
    // 플래그 쓰기가 슬롯을 명시 번호로 굳히지 않는다.
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.sectionInfo.Size() == 2 && mesh.sectionInfo[0].info.materialIndex == -1 &&
               !mesh.sectionInfo[0].info.castShadow;
    }));

    details.Source().OnCopy(details.SectionKey(0, 0));
    CHECK(!TestClipboard().View().Contains("materialIndex", StringComparison::CaseSensitive));
    CHECK(
        TestClipboard().View().Contains("\"castShadow\": false", StringComparison::CaseSensitive));
    REQUIRE(WriteTestClipboard("{\"materialIndex\": 2, \"castShadow\": true}"));
    details.Source().OnPaste(details.SectionKey(0, 0));
    CHECK(history.UndoCount() == before + 2);
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.sectionInfo[0].info.materialIndex == -1 && mesh.sectionInfo[0].info.castShadow;
    }));
}

// 스킨 메시: LOD마다 범주가 있고 머리 글은 생성 LOD에만 있다. 원본이 없는 LOD는 "No Sections"이고
// 복사가 꺼진다. 묶음은 처음 펼친다. Generate Up To는 LOD 0에만 있다.
TEST(MeshDetailsSections_SkeletalCategories) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    CHECK(details.layout->LodCount() == 3u);
    CHECK(details.layout->SectionCount(0) == 2u);
    CHECK(details.layout->SectionCount(1) == 2u);
    CHECK(details.layout->SectionCount(2) == 0u);
    CHECK(!details.Header("LOD 0"));
    SharedPtr<ui::Element> reduced = details.Header("LOD 1");
    SharedPtr<ui::Element> generated = details.Header("LOD 2");
    CHECK(FindText(reduced.Get(), "[inline reduced]") != nullptr);
    CHECK(FindText(generated.Get(), "[generated]") != nullptr);
    CHECK(FindText(generated.Get(), "[inline reduced]") == nullptr);

    CHECK(details.StartsExpanded(0, false));
    CHECK(details.Source().CanCopy(details.GroupKey(0)));
    CHECK(!details.Source().CanCopy(details.GroupKey(2)));
    const uint64 none = details.KeyOf(2, "Sections/NoSections");
    REQUIRE(none != 0u);
    ui::PropertyGridItem item;
    REQUIRE(details.Source().Describe(none, item));
    auto whole = details.Source().MakeWholeRowElement(item, scene.allocator);
    REQUIRE(whole);
    CHECK(FindText(whole.Value().Get(), "No Sections") != nullptr);

    SharedPtr<ui::Element> name = details.NameCell(0, 0);
    CHECK(FindText(name.Get(), "Section 0") != nullptr);
    CHECK(FindCheck(name.Get(), "Generate Up To") != nullptr);
    CHECK(!details.NameCell(1, 0));

    // 정적 메시 체크는 없다.
    SharedPtr<ui::Element> value = details.Value(0, 0);
    CHECK(FindCheck(value.Get(), "Cast Shadows") != nullptr);
    CHECK(FindCheck(value.Get(), "Visible In RayTracing") != nullptr);
    CHECK(FindCheck(value.Get(), "Force Opaque") == nullptr);
    CHECK(FindCombo(value.Get(), "Disabled") != nullptr);
}

// 스킨 메시 슬롯: 그 LOD lodMaterialMap에 쓰고(짧으면 -1로 늘림) 콤보에 Modified·기본 번호 툴팁이
// 붙는다. 메뉴는 지금 슬롯을 빼고 기본 슬롯을 표시하며, 기본을 고르면 -1로 돌아간다. 다른 LOD는
// 그대로다.
TEST(MeshDetailsSections_SkeletalSlot) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    const usize before = history.UndoCount();
    SharedPtr<ui::Element> value = details.Value(0, 1);
    ui::ComboButton* combo = FindCombo(value.Get(), "[1] Green");
    REQUIRE(combo != nullptr);

    details.layout->SetSectionSlot(0, 1, 2);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Persona editor: Section material slot changed"));
    CHECK(scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        const Array<int32>& map = mesh.sourceLods[0].lodMaterialMap;
        return map.Size() == 2 && map[0] == SkeletalMeshNoMaterialRemap && map[1] == 2 &&
               mesh.sourceLods[1].lodMaterialMap.IsEmpty() && mesh.sectionInfo.IsEmpty();
    }));
    CHECK(FindCombo(value.Get(), "[2] Extra (Modified)") == combo);
    CHECK(TipShows(combo, "This section material slot was change from the default value [1]."));
    // 살아 있는 이름표 툴팁도 함께 바뀐다.
    CHECK(TipShows(FindText(value.Get(), "Material Slot"),
                   "This section material slot was change from the default value [1]."));
    CHECK(details.layout->FindSection(1, 1)->slot == 1u);

    {
        MenuBench bench(scene.allocator, value);
        REQUIRE(bench.Open(*combo));
        CHECK(bench.Row(*combo, "[0] Red") != nullptr);
        CHECK(bench.Row(*combo, "[2] Extra") == nullptr);
        ui::MenuRow* original = bench.Row(*combo, "[1] Green (Default)");
        REQUIRE(original != nullptr);
        original->Invoke();
        CHECK(history.UndoCount() == before + 2);
    }

    CHECK(scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.sourceLods[0].lodMaterialMap[1] == SkeletalMeshNoMaterialRemap;
    }));
    CHECK(FindCombo(value.Get(), "[1] Green") == combo);

    // 천에 묶인 섹션은 콤보가 꺼지고 쓰지 않는다. 다른 섹션은 그대로다.
    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBody(lods, [](SkeletalMesh& mesh) noexcept {
        CHECK(mesh.sourceLods[0].clothBindings.TryPushBack({.section = 1}));
    }));
    CHECK(!combo->IsEnabled());
    CHECK(TipShows(combo, "Cannot change the material slot when the mesh section use the cloth "
                          "system."));
    const usize bound = history.UndoCount();
    details.layout->SetSectionSlot(0, 1, 0);
    CHECK(history.UndoCount() == bound);
    CHECK(details.layout->CanChangeSectionSlot(0, 0));
    CHECK(details.layout->CanChangeSectionSlot(1, 1));
}

// 스킨 메시 체크와 다른 LOD: LOD 1에서 바꾸면 그 LOD 항목만 생기고 LOD 0 값은 그대로다.
TEST(MeshDetailsSections_SkeletalFlags) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    SharedPtr<ui::Element> value = details.Value(1, 0);
    const FlagCase cases[] = {
        {SectionFlag::CastShadow, &MeshSectionInfo::castShadow, "Cast Shadows",
         "Persona editor: Set Shadow Casting For Section",
         "Persona editor: Clear Shadow Casting For Section"},
        {SectionFlag::VisibleInRayTracing, &MeshSectionInfo::visibleInRayTracing,
         "Visible In RayTracing", "Persona editor: Set Visible In RayTracing For Section",
         "Persona editor: Clear Visible In RayTracing For Section"},
    };
    for (const FlagCase& one : cases) {
        ui::CheckBox* check = FindCheck(value.Get(), one.label);
        REQUIRE(check != nullptr);
        CHECK(check->GetState() == ui::CheckState::Checked);
        Press(*check);
        CHECK(history.NextUndoTitle() == one.clear);
        CHECK(!(details.layout->FindSection(1, 0)->info.*one.value));
        CHECK(details.layout->FindSection(0, 0)->info.*one.value);
        Press(*check);
        CHECK(history.NextUndoTitle() == one.set);
    }

    CHECK(scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.sectionInfo.Size() == 1 && mesh.sectionInfo[0].lod == 1 &&
               mesh.sectionInfo[0].info.materialIndex == -1;
    }));
    // 스킨 메시에 없는 체크는 쓰지 않는다.
    const usize before = history.UndoCount();
    details.layout->SetSectionFlag(0, 0, SectionFlag::ForceOpaque, true);
    CHECK(history.UndoCount() == before);
}

// 스킨 메시 LOD 0 쓰기는 항목이 없던 다른 LOD로 번지지 않는다(UE는 섹션 값이 LOD마다 따로다). 한
// 번의 실행 취소로 모두 되돌린다. 정적 메시는 LOD 0으로 대신하는 규칙 그대로다.
TEST(MeshDetailsSections_SkeletalLodZeroStaysLocal) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    const usize before = history.UndoCount();
    details.layout->SetSectionFlag(0, 0, SectionFlag::CastShadow, false);
    CHECK(history.UndoCount() == before + 1);
    CHECK(!details.layout->FindSection(0, 0)->info.castShadow);
    CHECK(details.layout->FindSection(1, 0)->info.castShadow);
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(details.layout->FindSection(0, 0)->info.castShadow);
    CHECK(scene.ReadBody(
        [](const SkeletalMesh& mesh) noexcept { return mesh.sectionInfo.IsEmpty(); }));

    REQUIRE(WriteTestClipboard("{\"castShadow\": false, \"visibleInRayTracing\": false}"));
    details.Source().OnPaste(details.SectionKey(0, 1));
    CHECK(history.UndoCount() == before + 1);
    CHECK(!details.layout->FindSection(0, 1)->info.castShadow);
    CHECK(!details.layout->FindSection(0, 1)->info.visibleInRayTracing);
    CHECK(details.layout->FindSection(1, 1)->info.castShadow);
    CHECK(details.layout->FindSection(1, 1)->info.visibleInRayTracing);
    CHECK(details.layout->FindSection(1, 0)->info.castShadow);

    // LOD 1에 이미 항목이 있으면 그 값이 남는다.
    details.layout->SetSectionFlag(1, 0, SectionFlag::CastShadow, false);
    details.layout->SetSectionFlag(0, 0, SectionFlag::VisibleInRayTracing, false);
    CHECK(!details.layout->FindSection(1, 0)->info.castShadow);
    CHECK(details.layout->FindSection(1, 0)->info.visibleInRayTracing);
}

// 글자 모드인 Generate Up To 칸: 편집하지 않은 글은 실행 취소를 따라가 늦은 확정이 값을 되무르지
// 않고, 편집 중인 글은 그대로 남아 확정된다.
TEST(MeshDetailsSections_GenerateUpToTextMode) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    const auto upTo = [&]() noexcept {
        return details.layout->FindSection(0, 0)->info.generateUpToLodIndex;
    };
    details.layout->SetGenerateUpTo(0, 0, 2);
    details.layout->SetGenerateUpTo(0, 0, 5);
    SharedPtr<ui::Element> name = details.NameCell(0, 0);
    ui::NumericEntryBox* box = FindNumber(name.Get());
    REQUIRE(box != nullptr);
    ui::SpinBox* spin = box->Spin();
    REQUIRE(spin != nullptr);
    input::InputEvent enter;
    enter.type = input::InputEventType::KeyDown;
    enter.key = input::Key::Enter;
    (void)spin->OnKeyEvent({.user = SectionTestUser, .input = enter});
    REQUIRE(spin->IsEditing());
    REQUIRE(spin->Editor() != nullptr);
    spin->Editor()->OnFocusReceived(SectionTestUser);
    CHECK(spin->Editor()->GetText() == StringView("5"));
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(upTo() == 2);
    CHECK(spin->Editor()->GetText() == StringView("2"));
    const usize undone = history.UndoCount();
    spin->Editor()->OnFocusLost(SectionTestUser);
    CHECK(upTo() == 2);
    CHECK(history.UndoCount() == undone);

    (void)spin->OnKeyEvent({.user = SectionTestUser, .input = enter});
    REQUIRE(spin->IsEditing());
    spin->Editor()->OnFocusReceived(SectionTestUser);
    REQUIRE(spin->Editor()->SetText("7"));
    const StringView table[] = {"sectionInfo"};
    REQUIRE(scene.EditBody(table, [](SkeletalMesh& mesh) noexcept {
        mesh.sectionInfo[0].info.generateUpToLodIndex = 3;
    }));
    CHECK(upTo() == 3);
    CHECK(spin->Editor()->GetText() == StringView("7"));
    spin->Editor()->OnFocusLost(SectionTestUser);
    CHECK(upTo() == 7);
}

// 다시 지은 뒤 옛 칸이 늦게 확정해도 쓰지 않는다(값이 켜져 있어도).
TEST(MeshDetailsSections_OldGenerateUpToBox) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    details.layout->SetGenerateUpTo(0, 0, 2);
    SharedPtr<ui::Element> old = details.NameCell(0, 0);
    ui::NumericEntryBox* oldBox = FindNumber(old.Get());
    REQUIRE(oldBox != nullptr);
    details.layout->SetSectionEnabled(0, 1, false);
    SharedPtr<ui::Element> now = details.NameCell(0, 0);
    ui::NumericEntryBox* box = FindNumber(now.Get());
    REQUIRE(box != nullptr);
    REQUIRE(box != oldBox);
    const usize before = scene.bodyDoc->History().UndoCount();
    REQUIRE(TypeNumber(*oldBox, "6"));
    CHECK(scene.bodyDoc->History().UndoCount() == before);
    CHECK(details.layout->FindSection(0, 0)->info.generateUpToLodIndex == 2);
    REQUIRE(TypeNumber(*box, "4"));
    CHECK(details.layout->FindSection(0, 0)->info.generateUpToLodIndex == 4);
}

// 행 상한(1024)을 넘는 LOD만 알림 행 하나가 되고 Material Slots와 다른 LOD는 그대로 보인다.
TEST(MeshDetailsSections_TooManySections) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    const uint32 slotRows = details.CategoryRows();
    WarningCapture logs;
    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBody(lods, [](SkeletalMesh& mesh) noexcept {
        for (usize lod = 0; lod < 2; ++lod) {
            mesh.sourceLods[lod].source.topology.bulkId = 7700 + lod;
            mesh.sourceLods[lod].source.polygonGroupCount = 600;
        }
    }));
    CHECK(logs.Take() > 0u);
    CHECK(details.layout->SectionCount(0) == 600u);
    CHECK(details.layout->SectionCount(1) == 600u);
    CHECK(details.RootName(0) == CategoryName);
    CHECK(details.CategoryRows() == slotRows);
    CHECK(details.Source().ChildCount(details.GroupKey(0)) == 600u);
    CHECK(details.Source().ChildCount(details.GroupKey(1)) == 1u);
    CHECK(details.KeyOf(2, "Sections/NoSections") != 0u);
    const uint64 note = details.KeyOf(1, "Sections/TooManySections");
    REQUIRE(note != 0u);
    ui::PropertyGridItem item;
    REQUIRE(details.Source().Describe(note, item));
    auto whole = details.Source().MakeWholeRowElement(item, scene.allocator);
    REQUIRE(whole);
    CHECK(FindText(whole.Value().Get(), "Too many sections to show (600)") != nullptr);

    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(details.SectionKey(1, 1) != 0u);
    CHECK(details.KeyOf(1, "Sections/TooManySections") == 0u);
}

// 행 검색 글은 섹션 머티리얼 이름이고(없으면 행 이름), 머티리얼이 바뀌면 따라간다.
TEST(MeshDetailsSections_FilterText) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    const auto filterShows = [&](uint32 section, StringView text) noexcept {
        ui::PropertyGridItem item;
        return details.Source().Describe(details.SectionKey(0, section), item) &&
               StringView(item.filterText).Contains(text, StringComparison::CaseSensitive);
    };
    CHECK(filterShows(0, "Section"));
    details.layout->SetSlotMaterial(0, scene.red);
    CHECK(filterShows(0, "M_Red"));
    CHECK(filterShows(1, "Section"));
    details.layout->SetSectionSlot(0, 1, 0);
    CHECK(filterShows(1, "M_Red"));
    details.layout->SetSlotMaterial(0, scene.blue);
    CHECK(filterShows(0, "M_Blue"));
}

// 창에 붙은 보기는 다시 짓기를 다음 프레임으로 미룬다. 그 사이에도 옛 행 편집이 안전하고, 프레임
// 뒤에는 새 행이다.
TEST(MeshDetailsSections_AttachedViewRebuild) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    MenuBench bench(scene.allocator, details.view);
    CHECK(!details.NameCell(1, 0));
    details.layout->SetSectionEnabled(1, 0, false);
    // 아직 옛 표다.
    CHECK(!details.NameCell(1, 0));
    details.layout->SetSectionFlag(1, 0, SectionFlag::CastShadow, false);
    CHECK(!details.layout->FindSection(1, 0)->info.castShadow);
    bench.Frame();
    bench.Frame();
    CHECK(FindText(details.NameCell(1, 0).Get(), "Disabled") != nullptr);

    // 붙여넣기 delegate 안에서 행 구성이 바뀌는 경우다.
    REQUIRE(WriteTestClipboard("{\"Section_0\": {\"disabled\": false}, "
                               "\"Section_1\": {\"disabled\": true}}"));
    details.Source().OnPaste(details.GroupKey(1));
    bench.Frame();
    bench.Frame();
    CHECK(!details.NameCell(1, 0));
    CHECK(FindText(details.NameCell(1, 1).Get(), "Disabled") != nullptr);
}

// Generate Up To: 체크를 켜면 그 LOD 번호, 숫자 확정은 한 번 쓰기, 끄면 -1이다. 꺼져 있으면 숫자
// 칸이 없는 자리다. LOD 번호보다 작은 값은 쓰지 않는다. 다른 LOD로 물려받지 않는다.
TEST(MeshDetailsSections_GenerateUpTo) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    const usize before = history.UndoCount();
    const auto upTo = [&](uint32 lod) noexcept {
        return details.layout->FindSection(lod, 0)->info.generateUpToLodIndex;
    };
    SharedPtr<ui::Element> name = details.NameCell(0, 0);
    ui::CheckBox* check = FindCheck(name.Get(), "Generate Up To");
    ui::NumericEntryBox* box = FindNumber(name.Get());
    REQUIRE(check != nullptr);
    REQUIRE(box != nullptr);
    CHECK(check->GetState() == ui::CheckState::Unchecked);
    CHECK(box->GetVisibility() == ui::Visibility::Collapsed);
    CHECK(TipShows(check, "Generated LODs will use section 0 up to the specified value, and "
                          "ignore it for lower quality LODs"));

    Press(*check);
    CHECK(upTo(0) == 0);
    CHECK(upTo(1) == -1);
    CHECK(history.NextUndoTitle() == StringView("Set Generate Up To"));
    CHECK(box->GetVisibility() == ui::Visibility::Visible);
    CHECK(history.UndoCount() == before + 1);

    REQUIRE(TypeNumber(*box, "5"));
    CHECK(upTo(0) == 5);
    CHECK(history.UndoCount() == before + 2);
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(upTo(0) == 0);
    REQUIRE(box->Value().HasValue());
    CHECK(*box->Value() == 0.0);

    Press(*check);
    CHECK(upTo(0) == -1);
    CHECK(box->GetVisibility() == ui::Visibility::Collapsed);
    // 숨은 칸이 늦게 확정해도 쓰지 않는다.
    const usize off = history.UndoCount();
    REQUIRE(TypeNumber(*box, "3"));
    CHECK(upTo(0) == -1);
    details.layout->SetGenerateUpTo(1, 0, 0);
    details.layout->SetGenerateUpTo(0, 0, 128);
    CHECK(history.UndoCount() == off);
}

// Recompute Tangents: 메뉴는 다섯 항목이고 고른 항목이 켬·채널 둘을 쓴다. 콤보 글이 따라간다.
TEST(MeshDetailsSections_RecomputeTangents) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    struct Choice {
        StringView label;
        bool on;
        SkinVertexColorChannel channel;
    };

    const Choice choices[] = {
        {"Enabled with no mask", true, SkinVertexColorChannel::None},
        {"Enabled using red mask", true, SkinVertexColorChannel::Red},
        {"Enabled using green mask", true, SkinVertexColorChannel::Green},
        {"Enabled using blue mask", true, SkinVertexColorChannel::Blue},
        {"Disabled", false, SkinVertexColorChannel::None},
    };
    SharedPtr<ui::Element> value = details.Value(0, 0);
    ui::ComboButton* combo = FindCombo(value.Get(), "Disabled");
    REQUIRE(combo != nullptr);
    CHECK(TipShows(combo, "Specifies how tangents are recomputed after skinning, at runtime. "
                          "Requires skin cache to be enabled for this mesh."));
    MenuBench bench(scene.allocator, value);
    for (const Choice& one : choices) {
        const usize before = history.UndoCount();
        REQUIRE(bench.Open(*combo));
        ui::MenuRow* row = bench.Row(*combo, one.label);
        REQUIRE(row != nullptr);
        row->Invoke();
        CHECK(history.UndoCount() == before + 1);
        CHECK(history.NextUndoTitle() ==
              StringView("Persona editor: Set Recompute Tangent Vertex Color Mask For Section"));
        const MeshSectionInfo& info = details.layout->FindSection(0, 0)->info;
        CHECK(info.recomputeTangent == one.on);
        CHECK(info.recomputeTangentsVertexMaskChannel == one.channel);
        CHECK(FindCombo(value.Get(), one.label) == combo);
    }

    const usize last = history.UndoCount();
    details.layout->SetRecomputeTangents(0, 0, 0);
    details.layout->SetRecomputeTangents(0, 0, 5);
    CHECK(history.UndoCount() == last);
}

// Enable·Disable: disabled를 쓰고 다시 지어 이름 칸이 "Disabled" 글이 된다. 다른 LOD는 꺼지지
// 않는다. 정적 메시에는 없다.
TEST(MeshDetailsSections_EnableDisable) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    const usize before = history.UndoCount();
    details.layout->SetSectionEnabled(0, 0, true);
    CHECK(history.UndoCount() == before);
    details.layout->SetSectionEnabled(0, 0, false);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Set section disabled flag."));
    CHECK(details.layout->FindSection(0, 0)->info.disabled);
    CHECK(!details.layout->FindSection(1, 0)->info.disabled);
    SharedPtr<ui::Element> name = details.NameCell(0, 0);
    ui::TextLabel* disabled = FindText(name.Get(), "Disabled");
    REQUIRE(disabled != nullptr);
    CHECK(TipShows(disabled, "The section will not be rendered."));
    CHECK(FindCheck(name.Get(), "Generate Up To") == nullptr);

    // LOD 1 행은 이름 칸이 없다가 꺼지면 생긴다.
    details.layout->SetSectionEnabled(1, 1, false);
    CHECK(FindText(details.NameCell(1, 1).Get(), "Disabled") != nullptr);
    details.layout->SetSectionEnabled(1, 1, true);
    CHECK(!details.NameCell(1, 1));
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(details.layout->FindSection(1, 1)->info.disabled);

    Sections box(scene, MeshEditorKind::Static);
    REQUIRE(box.ready);
    const usize boxBefore = scene.boxDoc->History().UndoCount();
    box.layout->SetSectionEnabled(0, 0, false);
    CHECK(scene.boxDoc->History().UndoCount() == boxBefore);
}

// 정적 메시 복사·붙여넣기: 행은 객체, 목록은 Section_n마다 객체다. 있는 키만 쓰고(한 번 기록), 없는
// 슬롯은 그 키만 건너뛰며, 지금 LOD에 없는 섹션은 무시한다. 형식이 다르면 아무것도 쓰지 않는다.
TEST(MeshDetailsSections_StaticCopyPaste) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    details.layout->SetSectionFlag(0, 1, SectionFlag::ForceOpaque, true);
    const usize before = history.UndoCount();
    details.Source().OnCopy(details.SectionKey(0, 1));
    const StringView copied = TestClipboard().View();
    CHECK(copied.Contains("\"materialIndex\": 3", StringComparison::CaseSensitive));
    CHECK(copied.Contains("\"forceOpaque\": true", StringComparison::CaseSensitive));
    for (const StringView key :
         {StringView("\"enableCollision\""), StringView("\"castShadow\""),
          StringView("\"visibleInRayTracing\""), StringView("\"affectDistanceFieldLighting\"")}) {
        CHECK(copied.Contains(key, StringComparison::CaseSensitive));
    }

    CHECK(!copied.Contains("recomputeTangent", StringComparison::CaseSensitive));
    CHECK(!copied.Contains("disabled", StringComparison::CaseSensitive));

    details.Source().OnPaste(details.SectionKey(0, 0));
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Pasted section item"));
    CHECK(details.layout->FindSection(0, 0)->slot == 3u);
    CHECK(details.layout->FindSection(0, 0)->info.forceOpaque);
    details.Source().OnPaste(details.SectionKey(0, 0));
    CHECK(history.UndoCount() == before + 1);

    details.Source().OnCopy(details.GroupKey(0));
    CHECK(TestClipboard().View().Contains("\"Section_0\"", StringComparison::CaseSensitive));
    CHECK(TestClipboard().View().Contains("\"Section_1\"", StringComparison::CaseSensitive));
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    details.Source().OnPaste(details.GroupKey(0));
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Pasted section list"));
    CHECK(details.layout->FindSection(0, 0)->slot == 3u);

    // 빠진 키는 그대로이고 없는 슬롯은 건너뛴다. Section_7은 없는 섹션이다.
    REQUIRE(WriteTestClipboard("{\"Section_0\": {\"materialIndex\": 40, \"castShadow\": false}, "
                               "\"Section_7\": {\"castShadow\": false}}"));
    details.Source().OnPaste(details.GroupKey(0));
    CHECK(history.UndoCount() == before + 2);
    CHECK(details.layout->FindSection(0, 0)->slot == 3u);
    CHECK(!details.layout->FindSection(0, 0)->info.castShadow);
    CHECK(details.layout->FindSection(0, 0)->info.forceOpaque);
    CHECK(details.layout->FindSection(0, 1)->info.castShadow);

    // 형식이 다르거나 맞는 섹션이 없으면 쓰지 않는다.
    for (const StringView wrong :
         {StringView("not json"), StringView("[]"), StringView("{\"Section_7\": {}}"),
          StringView("{\"Section_0\": {\"castShadow\": 3}}"), StringView("{\"Section_0\": 1}")}) {
        REQUIRE(WriteTestClipboard(wrong));
        details.Source().OnPaste(details.GroupKey(0));
    }

    REQUIRE(WriteTestClipboard("{\"materialIndex\": \"three\"}"));
    details.Source().OnPaste(details.SectionKey(0, 1));
    CHECK(history.UndoCount() == before + 2);

    // 아는 키가 없는 객체는 조용히 끝나지 않는다(행·목록 모두 Warning).
    WarningCapture logs;
    REQUIRE(WriteTestClipboard("{\"slotName\": \"Red\"}"));
    details.Source().OnPaste(details.SectionKey(0, 1));
    CHECK(logs.Take() == 1u);
    REQUIRE(WriteTestClipboard("{\"Section_0\": {\"slotName\": \"Red\"}}"));
    details.Source().OnPaste(details.GroupKey(0));
    CHECK(logs.Take() == 1u);
    CHECK(history.UndoCount() == before + 2);
}

// 스킨 메시 복사·붙여넣기: 채널은 enum 이름이고, 슬롯은 lodMaterialMap에 쓴다. 붙인 값이 섹션을
// 끄면 붙여넣기 중에 행을 다시 짓는다. LOD보다 작은 Generate Up To와 천에 묶인 섹션의 슬롯은
// 건너뛴다. 지금 슬롯이면 명시 번호로 굳히지 않는다.
TEST(MeshDetailsSections_SkeletalCopyPaste) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    details.layout->SetRecomputeTangents(0, 0, 3);
    details.layout->SetGenerateUpTo(0, 0, 0);
    details.layout->SetSectionEnabled(0, 0, false);
    const usize before = history.UndoCount();
    details.Source().OnCopy(details.GroupKey(0));
    const StringView copied = TestClipboard().View();
    CHECK(copied.Contains("\"recomputeTangentsVertexMaskChannel\": \"Green\"",
                          StringComparison::CaseSensitive));
    CHECK(copied.Contains("\"generateUpToLodIndex\": 0", StringComparison::CaseSensitive));
    CHECK(copied.Contains("\"disabled\": true", StringComparison::CaseSensitive));
    CHECK(!copied.Contains("forceOpaque", StringComparison::CaseSensitive));

    details.Source().OnPaste(details.GroupKey(1));
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Persona editor: Pasted section list"));
    const MeshDetailsLayout::SectionState* pasted = details.layout->FindSection(1, 0);
    REQUIRE(pasted != nullptr);
    CHECK(pasted->info.disabled);
    CHECK(pasted->info.recomputeTangent);
    CHECK(pasted->info.recomputeTangentsVertexMaskChannel == SkinVertexColorChannel::Green);
    CHECK(pasted->info.generateUpToLodIndex == -1);
    CHECK(FindText(details.NameCell(1, 0).Get(), "Disabled") != nullptr);
    CHECK(scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.sourceLods[1].lodMaterialMap.IsEmpty();
    }));

    REQUIRE(WriteTestClipboard("{\"materialIndex\": 2}"));
    details.Source().OnPaste(details.SectionKey(1, 1));
    CHECK(history.NextUndoTitle() == StringView("Persona editor: Pasted section item"));
    CHECK(details.layout->FindSection(1, 1)->slot == 2u);
    CHECK(details.layout->FindSection(1, 1)->defaultSlot == 1u);

    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBody(lods, [](SkeletalMesh& mesh) noexcept {
        CHECK(mesh.sourceLods[1].clothBindings.TryPushBack({.section = 1}));
    }));
    REQUIRE(WriteTestClipboard("{\"materialIndex\": 0, \"castShadow\": false}"));
    details.Source().OnPaste(details.SectionKey(1, 1));
    CHECK(details.layout->FindSection(1, 1)->slot == 2u);
    CHECK(!details.layout->FindSection(1, 1)->info.castShadow);

    const usize last = history.UndoCount();
    REQUIRE(WriteTestClipboard("{\"recomputeTangentsVertexMaskChannel\": \"Alpha\"}"));
    details.Source().OnPaste(details.SectionKey(1, 1));
    CHECK(history.UndoCount() == last);
}

} // namespace mesh_details_section_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
