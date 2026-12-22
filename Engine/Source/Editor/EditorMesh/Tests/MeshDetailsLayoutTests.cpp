#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsTestSupport.h"

// 메시 편집기 Details 시험이다(Docs/Design/MeshEditor 8.10절 MX2b1 — 창 없이): 디스크 임시 프로젝트
// 세션에 정적 메시 Box(슬롯 넷, 원본 LOD 하나 — 묶음 "Red"·"Green", 섹션 1 항목 materialIndex 3),
// 머티리얼 둘(M_Red·M_Blue), 원본 없는 스킨 메시 Rig를 두고 메시 문서마다 인스턴스 배치를 건
// InspectorView로 본다: 범주 순서, 머리 글(복수형)·No Materials 행·목록 복사 조건, 슬롯 더하기·
// 지우기(쓰는 슬롯 거부, 경고 한 번, 명시 번호 고침)·이름 바꾸기·머티리얼 바꾸기(이름 채우기·
// 고유 가져온 이름)·되돌리기, 덧씌움 줄(값·CVar), 행·목록 복사 붙여넣기, 다시 짓기 없는 이름 칸
// 맞추기, 이름 바꾸기가 원본을 다시 열지 않음. 이름만 바뀐 원본·읽지 못하는 원본, 묶음 번호 대체
// 섹션의 지우기, 편집하지 않은 초점 칸, Release 뒤·다시 짓기 뒤 옛 칸의 확정, 묻는 동안 바뀐 문서,
// 지우기 경고 창.
namespace mesh_details_layout_tests_file {

using namespace mesh_details_test;

namespace {

// 슬롯 행 값 칸의 슬롯 줄 자식이다(이름 칸·지우기 단추).
ui::Element* SlotLinePart(const SharedPtr<ui::Element>& value, usize child) noexcept {
    ui::Element* content = value ? value->ChildAt(EntryContentChild) : nullptr;
    ui::Element* line = content != nullptr ? content->ChildAt(SlotLineChild) : nullptr;
    return line != nullptr ? line->ChildAt(child) : nullptr;
}

ui::EditableTextBox* NameBoxOf(const SharedPtr<ui::Element>& value) noexcept {
    return ui::ElementCast<ui::EditableTextBox>(SlotLinePart(value, NameBoxChild));
}

ui::Button* RemoveOf(const SharedPtr<ui::Element>& value) noexcept {
    return ui::ElementCast<ui::Button>(SlotLinePart(value, RemoveChild));
}

constexpr uint32 FocusUser = 0;

// 모달 창을 여는 가짜 서비스다(내용만 쥐고 열림·닫힘을 센다).
class CountingModals final : public ui::ModalWindowService {
public:
    // dialogApp은 대화상자 창의 Application이다(실제 호스트처럼 내용을 바로 붙인다 — 대화상자가
    // 거기서 서비스를 찾아 닫는다).
    explicit CountingModals(ui::Application& dialogApp) noexcept : dialogApp_(dialogApp) {
    }

    Result<ui::ModalWindowId> OpenModal(ui::ModalWindowRequest&& request,
                                        const SharedPtr<ui::Element>& content) noexcept override {
        onCloseRequested = Move(request.onCloseRequested);
        dialogApp_.SetRoot(content);
        open = ++opens;
        return Result<ui::ModalWindowId>::Success(open);
    }

    Result<void> CloseModal(ui::ModalWindowId id) noexcept override {
        if (id == 0 || id != open) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 내용은 나중에 뗀다(실제 호스트는 다음 프레임 — 닫는 콜백 중에 루트를 바꾸지 않는다).
        ++closes;
        open = 0;
        return Result<void>::Success();
    }

    // 창 X를 누른 것과 같다.
    void PressClose() noexcept {
        Delegate<void()> callback = Move(onCloseRequested);
        callback.ExecuteIfBound();
    }

    Delegate<void()> onCloseRequested{};
    uint32 opens = 0;
    uint32 closes = 0;
    ui::ModalWindowId open = 0;

private:
    ui::Application& dialogApp_;
};

// 초기화한 설정 문맥 하나다(덧씌움 CVar). 소멸 순서: 문맥 → Registry → pool → 형식.
struct SettingScene {
    SettingScene() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, MeshDetailsSettingContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
    }

    ~SettingScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

} // namespace

// 정적 메시: Material Slots 범주가 맨 앞이고 머리 행 + 슬롯 행 넷뿐이다(materialSlots 필드 행은
// 숨김). 머리 글은 "4 Material Slots", 목록 복사가 켜져 있다. 사용 표: 슬롯 0(이름)·3(항목)은 쓰고
// 지우기 단추가 꺼진다. 원본은 한 번 열었다.
TEST(MeshDetails_StaticCategoryAndRows) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    CHECK(details.RootName(0) == CategoryName);
    // 8.4절 2: Default 범주는 Material Slots 뒤, Navigation(Uncommon)은 그것들보다 뒤다.
    const StringView defaults[] = {"LOD Settings", "General Settings", "Collision",
                                   "Import Settings"};
    const usize navigation = details.RootIndex("Navigation");
    uint32 present = 0;
    for (const StringView name : defaults) {
        const usize at = details.RootIndex(name);
        if (at != IndexNone) {
            ++present;
            CHECK(at > 0);
            CHECK(navigation == IndexNone || at < navigation);
        }
    }

    CHECK(present >= 2u);
    // LOD Settings는 필드 행이 없어도 다른 기본 범주보다 앞이다(MeshEditor 9.4절).
    const usize settings = details.RootIndex("LOD Settings");
    REQUIRE(settings != IndexNone);
    for (const StringView name :
         {StringView("Level Of Detail"), StringView("Polyte Settings"), StringView("Collision"),
          StringView("Build Settings"), StringView("General Settings")}) {
        const usize at = details.RootIndex(name);
        CHECK(at == IndexNone || settings < at);
    }

    CHECK(details.CategoryRows() == 5u);
    CHECK(details.RowKey("NoMaterials") == 0u);
    CHECK(details.HeaderShows(scene.allocator, "4 Material Slots"));
    CHECK(details.Source().CanCopy(details.RowKey("MaterialSlots")));
    CHECK(details.layout->SlotCount() == 4u);
    CHECK(details.layout->IsSlotUsed(0));
    CHECK(!details.layout->IsSlotUsed(1));
    CHECK(!details.layout->IsSlotUsed(2));
    CHECK(details.layout->IsSlotUsed(3));
    CHECK(!details.layout->IsOverlayShown(0));
    CHECK(details.layout->SourceLoads() == 1u);

    SharedPtr<ui::Element> used = details.MakeValue(scene.allocator, "Element0");
    SharedPtr<ui::Element> free = details.MakeValue(scene.allocator, "Element1");
    REQUIRE(RemoveOf(used) != nullptr);
    REQUIRE(RemoveOf(free) != nullptr);
    CHECK(!RemoveOf(used)->IsEnabled());
    CHECK(RemoveOf(free)->IsEnabled());
    REQUIRE(NameBoxOf(used) != nullptr);
    CHECK(NameBoxOf(used)->Editor().GetText() == StringView("Red"));
    // None 이름은 빈 칸이다.
    SharedPtr<ui::Element> unnamed = details.MakeValue(scene.allocator, "Element2");
    REQUIRE(NameBoxOf(unnamed) != nullptr);
    CHECK(NameBoxOf(unnamed)->Editor().GetText().IsEmpty());
}

// 스킨 메시(슬롯 없음): Material Slots 맨 앞, "0 Material Slots"·No Materials 행·목록 복사 꺼짐.
// 더하기는 Persona 제목으로 기록하고 다시 지은 머리 글은 단수·복수형이다. 실행 취소·다시 실행이
// 슬롯 수를 되돌린다. 지우기는 경고를 한 번 묻고 Persona 제목이다.
TEST(MeshDetails_SkeletalHeaderAddDelete) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Skeletal, scene.rigDoc, scene.rig);
    REQUIRE(details.ready);
    CHECK(details.RootName(0) == CategoryName);
    // 8.4절 1: 있는 범주는 UE SortCategories 순서로 맨 앞에 이어진다.
    const StringView order[] = {
        "Material Slots", "LOD Picker",      "LOD0",           "LOD Settings",
        "Clothing",       "Animation",       "Mesh",           "Mirroring",
        "Skin Weights",   "Nanite Settings", "Import Settings"};
    usize next = 0;
    for (const StringView name : order) {
        const usize at = details.RootIndex(name);
        if (at != IndexNone) {
            CHECK(at == next);
            ++next;
        }
    }

    CHECK(next >= 3u);
    CHECK(details.HeaderShows(scene.allocator, "0 Material Slots"));
    CHECK(details.RowKey("NoMaterials") != 0u);
    CHECK(!details.Source().CanCopy(details.RowKey("MaterialSlots")));

    editor::TransactionHistory& history = scene.rigDoc->History();
    const usize before = history.UndoCount();
    details.layout->AddSlot();
    CHECK(scene.RigSlots() == 1u);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Persona editor: Add material slot"));
    CHECK(details.layout->SlotCount() == 1u);
    CHECK(details.RowKey("NoMaterials") == 0u);
    CHECK(details.RowKey("Element0") != 0u);
    CHECK(details.HeaderShows(scene.allocator, "1 Material Slot"));
    details.layout->AddSlot();
    CHECK(details.HeaderShows(scene.allocator, "2 Material Slots"));
    CHECK(details.Source().CanCopy(details.RowKey("MaterialSlots")));

    REQUIRE(scene.commands.Undo(scene.Header(scene.rigDoc)).IsSuccess());
    CHECK(scene.RigSlots() == 1u);
    CHECK(details.layout->SlotCount() == 1u);
    CHECK(details.RowKey("Element1") == 0u);
    REQUIRE(scene.commands.Redo(scene.Header(scene.rigDoc)).IsSuccess());
    CHECK(scene.RigSlots() == 2u);
    CHECK(details.RowKey("Element1") != 0u);

    details.layout->DeleteSlot(1);
    CHECK(details.asks == 1u);
    CHECK(scene.RigSlots() == 1u);
    CHECK(history.NextUndoTitle() == StringView("Persona editor: Delete material slot"));
}

// 이름 바꾸기: 기록하고, 다시 짓지 않고 살아 있는 이름 칸을 맞춘다. 같은 이름은 기록이 없다. 빈
// 글은 None이다. 이름 바꾸기는 원본을 다시 열지 않는다.
TEST(MeshDetails_RenameSyncsNameBox) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element0");
    ui::EditableTextBox* nameBox = NameBoxOf(value);
    REQUIRE(nameBox != nullptr);
    const uint64 rowKey = details.RowKey("Element0");

    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();
    details.layout->RenameSlot(0, "Body");
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Material slot name change"));
    const Name body = scene.Intern("Body");
    CHECK(scene.ReadBox(
        [&](const StaticMesh& mesh) noexcept { return mesh.materialSlots[0].slotName == body; }));
    // 모양이 그대로라 다시 짓지 않았다(같은 행 key) — 살아 있는 칸이 새 이름이다.
    CHECK(details.RowKey("Element0") == rowKey);
    CHECK(nameBox->Editor().GetText() == StringView("Body"));

    details.layout->RenameSlot(0, "Body");
    CHECK(history.UndoCount() == before + 1);
    details.layout->RenameSlot(0, "");
    CHECK(history.UndoCount() == before + 2);
    CHECK(scene.ReadBox(
        [](const StaticMesh& mesh) noexcept { return mesh.materialSlots[0].slotName.IsNone(); }));
    CHECK(nameBox->Editor().GetText().IsEmpty());
    CHECK(details.layout->SourceLoads() == 1u);
}

// 머티리얼 바꾸기: None 이름은 에셋 이름으로 채우고, 빈 가져온 이름은 다른 슬롯과 겹치지 않는
// 이름(M_Red가 있으면 M_Red_1)이다. 이름이 있으면 그대로다. 같은 머티리얼은 기록이 없다. 되돌리기
// 화살표는 null을 쓰고 이미 null이면 기록이 없다.
TEST(MeshDetails_MaterialFillsNames) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();

    details.layout->SetSlotMaterial(2, scene.red);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("StaticMesh: Material changed"));
    const Name red = scene.Intern("M_Red");
    const Name redOne = scene.Intern("M_Red_1");
    CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
        const MeshMaterialSlot& slot = mesh.materialSlots[2];
        return slot.material.Handle() == scene.red && slot.slotName == red &&
               slot.importedSlotName == redOne;
    }));

    details.layout->SetSlotMaterial(1, scene.blue);
    const Name green = scene.Intern("Green");
    CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
        const MeshMaterialSlot& slot = mesh.materialSlots[1];
        return slot.material.Handle() == scene.blue && slot.slotName == green &&
               slot.importedSlotName == green;
    }));
    CHECK(history.UndoCount() == before + 2);
    details.layout->SetSlotMaterial(1, scene.blue);
    CHECK(history.UndoCount() == before + 2);

    details.layout->ResetSlot(1);
    CHECK(history.UndoCount() == before + 3);
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.materialSlots[1].material.Handle().IsNull();
    }));
    details.layout->ResetSlot(1);
    CHECK(history.UndoCount() == before + 3);
    // 격자 되돌리기 화살표도 같은 동작이다.
    details.Source().OnResetToDefault(details.RowKey("Element2"));
    CHECK(history.UndoCount() == before + 4);
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.materialSlots[2].material.Handle().IsNull();
    }));
}

// 지우기: 쓰는 슬롯은 거부한다. 경고는 창에서 처음 한 번 묻고(거절이면 쓰지 않고 다시 묻는다),
// 지운 뒤 뒤 슬롯을 가리키는 명시 번호를 하나 줄인다. 실행 취소가 슬롯과 번호를 되돌린다.
TEST(MeshDetails_DeleteShiftsIndices) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();
    const auto slotsAndIndex = [&scene](usize slots, int32 index) noexcept {
        return scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            return mesh.materialSlots.Size() == slots && mesh.sectionInfo.Size() == 1 &&
                   mesh.sectionInfo[0].info.materialIndex == index;
        });
    };

    details.layout->DeleteSlot(0);
    CHECK(details.asks == 0u);
    CHECK(slotsAndIndex(4, 3));

    details.accept = false;
    details.layout->DeleteSlot(1);
    CHECK(details.asks == 1u);
    CHECK(slotsAndIndex(4, 3));
    CHECK(history.UndoCount() == before);

    details.accept = true;
    details.layout->DeleteSlot(1);
    CHECK(details.asks == 2u);
    CHECK(slotsAndIndex(3, 2));
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Deleted material slot"));
    CHECK(details.layout->SlotCount() == 3u);
    CHECK(details.layout->IsSlotUsed(0));
    CHECK(!details.layout->IsSlotUsed(1));
    CHECK(details.layout->IsSlotUsed(2));
    CHECK(details.CategoryRows() == 4u);

    // 경고는 다시 묻지 않는다.
    details.layout->DeleteSlot(1);
    CHECK(details.asks == 2u);
    CHECK(slotsAndIndex(2, 1));
    CHECK(details.layout->IsSlotUsed(1));

    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(slotsAndIndex(4, 3));
    CHECK(details.layout->SlotCount() == 4u);
    CHECK(details.CategoryRows() == 5u);
    CHECK(details.layout->SourceLoads() == 1u);
}

// 복사·붙여넣기: 행 복사는 슬롯 하나, 목록 복사는 배열(JSON — 이름·머티리얼 참조 글)이다.
// 붙여넣기는 머티리얼·덧씌움만 쓰고 슬롯 수는 그대로다. 같은 값이면 기록이 없고, JSON이 아니면 쓰지
// 않는다.
TEST(MeshDetails_CopyPasteSlots) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    details.layout->SetSlotMaterial(0, scene.red);
    const usize before = history.UndoCount();

    details.Source().OnCopy(details.RowKey("Element0"));
    const StringView copied = TestClipboard().View();
    CHECK(copied.Contains("\"slotName\"", StringComparison::CaseSensitive));
    CHECK(copied.Contains("\"importedSlotName\"", StringComparison::CaseSensitive));
    CHECK(copied.Contains("M_Red", StringComparison::CaseSensitive));
    CHECK(copied.Contains("\"overlayMaterial\": null", StringComparison::CaseSensitive));
    CHECK(!copied.Contains("uvDensity", StringComparison::CaseSensitive));

    details.Source().OnPaste(details.RowKey("Element1"));
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Pasted material item"));
    CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
        return mesh.materialSlots.Size() == 4 &&
               mesh.materialSlots[1].material.Handle() == scene.red;
    }));

    details.Source().OnCopy(details.RowKey("MaterialSlots"));
    details.layout->SetSlotMaterial(0, scene.blue);
    CHECK(history.UndoCount() == before + 2);
    details.Source().OnPaste(details.RowKey("MaterialSlots"));
    CHECK(history.UndoCount() == before + 3);
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Pasted material list"));
    CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
        return mesh.materialSlots.Size() == 4 &&
               mesh.materialSlots[0].material.Handle() == scene.red;
    }));
    details.layout->PasteList();
    CHECK(history.UndoCount() == before + 3);

    REQUIRE(WriteTestClipboard("not json"));
    details.layout->PasteSlot(2);
    details.layout->PasteList();
    CHECK(history.UndoCount() == before + 3);
}

// 덧씌움 줄: 값이 있으면 보이고(모양이 바뀌어 다시 짓는다), 실행 취소면 숨는다. CVar가 켜져 있으면
// 모든 슬롯에 보이고, 끄면 다음 revision에서 다시 숨는다.
TEST(MeshDetails_OverlayLine) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    CHECK(!details.layout->IsOverlayShown(1));

    details.layout->SetSlotOverlay(1, scene.blue);
    CHECK(history.NextUndoTitle() ==
          StringView("Staticmesh editor: Set Overlay Material For Material Slot"));
    CHECK(details.layout->IsOverlayShown(1));
    CHECK(!details.layout->IsOverlayShown(0));
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(!details.layout->IsOverlayShown(1));

    SettingScene settings;
    REQUIRE(editor::RegisterMeshEditorCVars(*settings.config));
    // Sync가 이 스레드를 문맥의 최신 값에 묶는다(ConfigContext 소유 스레드).
    REQUIRE(settings.config->AddAssignment(config::ConfigLayer::Console, "test", StaticOverlayVar,
                                           "true"));
    REQUIRE(settings.config->Sync());
    REQUIRE(details.view->SetTargets(details.args));
    CHECK(details.layout->IsOverlayShown(0));
    CHECK(details.layout->IsOverlayShown(3));

    REQUIRE(settings.config->AddAssignment(config::ConfigLayer::Console, "test", StaticOverlayVar,
                                           "false"));
    REQUIRE(settings.config->Sync());
    CHECK(details.layout->IsOverlayShown(0));
    details.layout->RenameSlot(0, "Body");
    CHECK(!details.layout->IsOverlayShown(0));
    CHECK(!details.layout->IsOverlayShown(3));
}

// 스킨 메시 되돌리기: 머티리얼을 null로 쓰고(Persona 제목), 이미 null이면 기록이 없다.
TEST(MeshDetails_SkeletalResetMaterial) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Skeletal, scene.rigDoc, scene.rig);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.rigDoc->History();
    const auto materialIs = [&](ObjectHandle expected) noexcept {
        auto borrowed = scene.Registry().Resolve<SkeletalMesh>(scene.Access(), scene.rig);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && value.Value()->materialSlots.Size() == 1 &&
               value.Value()->materialSlots[0].material.Handle() == expected;
    };
    details.layout->AddSlot();
    details.layout->SetSlotMaterial(0, scene.red);
    CHECK(materialIs(scene.red));
    CHECK(history.NextUndoTitle() == StringView("Persona editor: material changed"));
    const usize before = history.UndoCount();
    details.Source().OnResetToDefault(details.RowKey("Element0"));
    CHECK(materialIs(ObjectHandle{}));
    CHECK(history.UndoCount() == before + 1);
    details.Source().OnResetToDefault(details.RowKey("Element0"));
    CHECK(history.UndoCount() == before + 1);
}

// 묶음 이름만 바뀐 원본(위상은 같은 내용)도 다시 연다: 이름 대응 섹션이 쓰는 슬롯이 1(Green)에서
// 3(M_Red)으로 옮겨 가고, 실행 취소가 돌려놓는다.
TEST(MeshDetails_NamesOnlySourceChange) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    const StringView table[] = {"sectionInfo"};
    REQUIRE(scene.EditBox(
        table, [](StaticMesh& mesh) noexcept { mesh.sectionInfo[0].info.materialIndex = -1; }));
    CHECK(details.layout->IsSlotUsed(1));
    CHECK(!details.layout->IsSlotUsed(3));
    CHECK(details.layout->SourceLoads() == 1u);
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        const StaticMeshSourceLod& lod = mesh.sourceLods[0];
        return lod.source.topology.SameContent(lod.bakedSource.topology);
    }));

    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBox(lods, [](StaticMesh& mesh) noexcept {
        StaticMeshSourceLod& lod = mesh.sourceLods[0];
        MeshSourceData held = Move(lod.source);
        lod.source = Move(lod.bakedSource);
        lod.bakedSource = Move(held);
    }));
    CHECK(details.layout->SourceLoads() == 2u);
    CHECK(!details.layout->IsSlotUsed(1));
    CHECK(details.layout->IsSlotUsed(3));
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(details.layout->IsSlotUsed(1));
    CHECK(!details.layout->IsSlotUsed(3));
}

// 원본을 읽지 못하는 LOD가 있어도 슬롯 행은 그대로다. 쓰는 슬롯을 모르므로 지우기만 꺼지고, 원본이
// 돌아오면 다시 켜진다.
TEST(MeshDetails_UnreadableSourceKeepsRows) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    CHECK(details.layout->CanDeleteSlot(1));
    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBox(lods, [](StaticMesh& mesh) noexcept {
        BulkDataRef& topology = mesh.sourceLods[0].source.topology;
        topology.bulkId = 7700;
        ++topology.rawBytes;
    }));
    CHECK(details.layout->SlotCount() == 4u);
    CHECK(details.CategoryRows() == 5u);
    CHECK(!details.layout->CanDeleteSlot(1));
    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element1");
    REQUIRE(RemoveOf(value) != nullptr);
    CHECK(!RemoveOf(value)->IsEnabled());
    details.layout->DeleteSlot(1);
    CHECK(details.asks == 0u);
    CHECK(scene.ReadBox(
        [](const StaticMesh& mesh) noexcept { return mesh.materialSlots.Size() == 4; }));

    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(details.layout->CanDeleteSlot(1));
    CHECK(!details.layout->CanDeleteSlot(0));
}

// 이름이 맞지 않아 묶음 번호로 고른 섹션(1)과 이름으로 맞은 섹션(0)이 있는 메시에서 앞 슬롯을
// 지운다: 번호 대체 섹션에는 줄인 번호를 써 넣고, 이름 섹션은 이름으로 다시 맞는다.
TEST(MeshDetails_DeleteKeepsNameAndGroupSections) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    const Name red = scene.Intern("Red");
    const Name other = scene.Intern("Other");
    const Name second = scene.Intern("Second");
    const StringView fields[] = {"materialSlots", "sectionInfo"};
    REQUIRE(scene.EditBox(fields, [&](StaticMesh& mesh) noexcept {
        mesh.materialSlots[0].importedSlotName = other;
        mesh.materialSlots[1].importedSlotName = second;
        mesh.materialSlots[3].importedSlotName = red;
        mesh.sectionInfo[0].info.materialIndex = -1;
    }));
    CHECK(details.layout->CanDeleteSlot(0));
    CHECK(details.layout->IsSlotUsed(1));
    CHECK(details.layout->IsSlotUsed(3));

    details.layout->DeleteSlot(0);
    CHECK(details.layout->SlotCount() == 3u);
    CHECK(details.layout->IsSlotUsed(0));
    CHECK(!details.layout->IsSlotUsed(1));
    CHECK(details.layout->IsSlotUsed(2));
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.sectionInfo.Size() == 1 && mesh.sectionInfo[0].section == 1 &&
               mesh.sectionInfo[0].info.materialIndex == 0;
    }));
}

// 초점이 있는 이름 칸: 편집하지 않았으면 실행 취소를 따라가 초점을 잃어도 기록이 없고(다시 실행이
// 남는다), 편집 중이면 그대로 두었다가 초점을 잃을 때 확정한다.
TEST(MeshDetails_FocusedNameBox) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element0");
    ui::EditableTextBox* box = NameBoxOf(value);
    REQUIRE(box != nullptr);
    ui::EditableText& name = box->Editor();
    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();

    name.OnFocusReceived(FocusUser);
    REQUIRE(name.SetText("Body"));
    details.layout->RenameSlot(0, "Body");
    CHECK(history.UndoCount() == before + 1);
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(name.IsFocused());
    CHECK(name.GetText() == StringView("Red"));
    name.OnFocusLost(FocusUser);
    CHECK(history.UndoCount() == before);
    CHECK(history.RedoCount() == 1u);

    name.OnFocusReceived(FocusUser);
    REQUIRE(name.SetText("Local"));
    details.layout->RenameSlot(0, "Outside");
    CHECK(name.GetText() == StringView("Local"));
    name.OnFocusLost(FocusUser);
    const Name local = scene.Intern("Local");
    CHECK(scene.ReadBox(
        [&](const StaticMesh& mesh) noexcept { return mesh.materialSlots[0].slotName == local; }));
}

// 옛 칸의 확정: 다시 지은 뒤의 옛 칸, Release 뒤, 배치 객체가 사라진 뒤에 초점을 잃은 칸은 아무것도
// 쓰지 않는다(격자는 행 요소를 다음 배치까지 쥔다).
TEST(MeshDetails_StaleNameBoxDoesNotWrite) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    const auto nameIs = [&scene](usize slot, Name expected) noexcept {
        return scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            return slot < mesh.materialSlots.Size() &&
                   mesh.materialSlots[slot].slotName == expected;
        });
    };

    SharedPtr<ui::Element> rebuilt = details.MakeValue(scene.allocator, "Element1");
    REQUIRE(NameBoxOf(rebuilt) != nullptr);
    NameBoxOf(rebuilt)->Editor().OnFocusReceived(FocusUser);
    REQUIRE(NameBoxOf(rebuilt)->Editor().SetText("Stale"));
    details.layout->DeleteSlot(1);
    CHECK(details.layout->SlotCount() == 3u);
    NameBoxOf(rebuilt)->Editor().OnFocusLost(FocusUser);
    CHECK(nameIs(1, Name{}));

    SharedPtr<ui::Element> released = details.MakeValue(scene.allocator, "Element0");
    SharedPtr<ui::Element> orphan = details.MakeValue(scene.allocator, "Element2");
    REQUIRE(NameBoxOf(released) != nullptr);
    REQUIRE(NameBoxOf(orphan) != nullptr);
    NameBoxOf(released)->Editor().OnFocusReceived(FocusUser);
    NameBoxOf(orphan)->Editor().OnFocusReceived(FocusUser);
    REQUIRE(NameBoxOf(released)->Editor().SetText("Late"));
    REQUIRE(NameBoxOf(orphan)->Editor().SetText("Late"));
    REQUIRE(details.view->SetTargets({}));
    details.layout->Release();
    NameBoxOf(released)->Editor().OnFocusLost(FocusUser);
    details.layout = nullptr;
    NameBoxOf(orphan)->Editor().OnFocusLost(FocusUser);
    CHECK(nameIs(0, scene.Intern("Red")));
    CHECK(nameIs(2, scene.Intern("Extra")));
}

// 묻는 동안 문서가 바뀌었으면 OK여도 지우지 않는다(같은 번호가 다른 슬롯일 수 있다). 배치 객체가
// 사라진 뒤의 답은 아무것도 하지 않는다.
TEST(MeshDetails_DeleteAnswerAfterChange) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    details.defer = true;
    details.layout->DeleteSlot(1);
    REQUIRE(details.asks == 1u);
    details.layout->AddSlot();
    CHECK(details.layout->SlotCount() == 5u);
    details.pending.Execute(true);
    CHECK(details.layout->SlotCount() == 5u);

    // OK로 답했으므로 다시 묻지 않는다.
    details.layout->DeleteSlot(1);
    CHECK(details.asks == 1u);
    CHECK(details.layout->SlotCount() == 4u);

    Details other(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(other.ready);
    other.defer = true;
    other.layout->DeleteSlot(1);
    REQUIRE(other.asks == 1u);
    other.view = nullptr;
    other.layout->Release();
    other.layout = nullptr;
    other.pending.Execute(true);
    CHECK(scene.ReadBox(
        [](const StaticMesh& mesh) noexcept { return mesh.materialSlots.Size() == 4; }));
}

// 지우기 경고 창(hook 없음): 한 번에 하나만 열고, 창을 닫으면 지우지 않고 다음에 다시 묻는다.
// Release가 열린 창을 닫는다.
TEST(MeshDetails_DeleteWarningWindow) {
    Scene scene;
    REQUIRE(scene.ready);
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    details.layout->SetConfirmDeleteHook({});
    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element1");
    REQUIRE(value);
    ui::Application app(scene.allocator);
    ui::Application dialogApp(scene.allocator);
    auto modals = SharedPtr<CountingModals>::TryMake(scene.allocator, dialogApp);
    REQUIRE(modals);
    REQUIRE(app.SetModalWindowService(modals.Value()));
    REQUIRE(dialogApp.SetModalWindowService(modals.Value()));
    app.SetRoot(value);

    details.layout->DeleteSlot(1);
    CHECK(modals.Value()->opens == 1u);
    details.layout->DeleteSlot(1);
    CHECK(modals.Value()->opens == 1u);
    modals.Value()->PressClose();
    CHECK(modals.Value()->closes == 1u);
    CHECK(details.layout->SlotCount() == 4u);

    details.layout->DeleteSlot(1);
    CHECK(modals.Value()->opens == 2u);
    details.layout->Release();
    CHECK(modals.Value()->closes == 2u);
    CHECK(modals.Value()->open == 0u);
    CHECK(scene.ReadBox(
        [](const StaticMesh& mesh) noexcept { return mesh.materialSlots.Size() == 4; }));
    dialogApp.SetRoot({});
    app.SetRoot({});
}

} // namespace mesh_details_layout_tests_file

#endif
