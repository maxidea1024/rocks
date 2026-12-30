#include "../Private/MaterialUsageLayout.h"
#include "MaterialInstanceDetailsTestPanel.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Object/NativeClass.h>
#include <UiFramework/Controls/CheckBox.h>

// 머티리얼 Details의 Usage 줄 시험이다(Docs/Design/MaterialEditor 7.6절 MED121): 줄의 이름과 순서,
// 켜기와 끄기, undo, 되돌리기, 표에 없는 이름, 영역에 따른 보임, 복사·붙여넣기, 읽기 전용을 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

constexpr StringView UsageRoot = "Usage";
constexpr StringView SplineRow = "Used with Spline Mesh";
constexpr StringView StaticRow = "Used with Static Mesh";
constexpr StringView TerrainRow = "Used with Terrain";
constexpr StringView OldInput = "OldVertexInput";
constexpr StringView UsageTestTitle = "Change Usage";

// 머티리얼 하나를 보이는 Inspector다. 소멸: 보기 → 줄 → 시험대.
struct UsagePanel : InspectorPanel {
    explicit UsagePanel(
        MaterialInstanceBench& bench,
        std::initializer_list<StringView> inputs = {material::StaticMeshVertexInputName}) noexcept
        : InspectorPanel(bench.env.allocator), bench(bench) {
        platform = DetailsClipboardPlatform();
        const bool filled = bench.WithMaterial(BaseMaterialId, [&](Material& material) noexcept {
            bool ok = true;
            for (const StringView input : inputs) {
                // 같은 이름이 둘인 배열도 만들 수 있게 그대로 더한다.
                ok = ok && material.usage.vertexInputs.TryPushBack(bench.Intern(input)).IsOk();
            }

            return ok;
        });
        auto opened = bench.editing->OpenDocument(FixedId(BaseMaterialId));
        if (!filled || !opened || !shaper) {
            return;
        }

        bench.document = opened.Value();
        object = RepresentativeOf(*bench.set, BaseMaterialId);
        auto made = SharedPtr<editor::MaterialUsageLayout>::TryMake(allocator, *bench.document,
                                                                    bench.commands, object);
        if (!made) {
            return;
        }

        usages = Move(made.Value());
        layouts[0] = {.type = ObjectTypeIdOf<Material>(),
                      .customize =
                          Delegate<Result<void>(editor::InspectorLayoutBuilder&)>::CreateRaw(
                              usages.Get(), &editor::MaterialUsageLayout::Build)};
        editor::AssetDetailsArgs args;
        args.allocator = &allocator;
        args.document = bench.document;
        args.commands = &bench.commands;
        args.object = object;
        args.shaper = shaper;
        args.instanceLayouts = layouts;
        auto content = MakeContent(args);
        if (!content) {
            return;
        }

        release = Move(content.Value().release);
        ready = shown
                    ->SetTargets({.document = bench.document,
                                  .commands = &bench.commands,
                                  .objects = Span<const ObjectHandle>(&object, 1)})
                    .IsOk();
    }

    ~UsagePanel() {
        row.Reset();
        if (release.IsBound()) {
            release.Execute();
        }
    }

    // 배열이 차례로 names인가다.
    bool Holds(std::initializer_list<StringView> names) noexcept {
        return bench.WithMaterial(BaseMaterialId, [&](Material& material) noexcept {
            const Array<Name>& inputs = material.usage.vertexInputs;
            bool isSame = inputs.Size() == names.size();
            usize index = 0;
            for (const StringView name : names) {
                isSame = isSame && inputs[index++] == bench.Intern(name);
            }

            return isSame;
        });
    }

    // 줄의 체크 상자를 새로 만들어 돌려준다. 없으면 null이다. 묶은 값은 프레임의 속성 갱신
    // 단계에서만 읽으므로, 화면이 없는 시험은 그 단계를 직접 돌린다.
    ui::CheckBox* Check(StringView name) noexcept {
        auto* check = FindInValue<ui::CheckBox>({UsageRoot, name});
        if (check != nullptr) {
            row->UpdateBoundAttributes();
        }

        return check;
    }

    // 줄의 체크 상자를 누른다.
    bool Press(StringView name) noexcept {
        auto* check = Check(name);
        const bool pressed =
            check != nullptr && check->PerformAccessibleAction(ui::AccessibleAction::Toggle, {});
        shown->FlushPending();
        return pressed;
    }

    ui::PropertyGridItem Row(StringView name) noexcept {
        ui::PropertyGridItem item;
        CHECK(Source().Describe(Find({UsageRoot, name}), item));
        return item;
    }

    bool SetDomain(MaterialDomain domain) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<MaterialDomain>::Id();
        value.signedInteger = static_cast<int64>(domain);
        ObjectRegistry& objects = bench.document->History().Registry();
        PropertyPathBuffer path;
        const bool written =
            ParsePropertyPath(objects, objects.OwnerAccess(), object, "traits.domain", path) &&
            bench.commands
                .SetProperty(bench.Header(*bench.document), Span<const ObjectHandle>(&object, 1),
                             path.View(), value)
                .IsSuccess();
        shown->FlushPending();
        return written;
    }

    bool Undo() noexcept {
        const bool undone = bench.commands.Undo(bench.Header(*bench.document)).IsSuccess();
        shown->FlushPending();
        return undone;
    }

    MaterialInstanceBench& bench;
    ObjectHandle object{};
    SharedPtr<editor::MaterialUsageLayout> usages;
    editor::InspectorInstanceLayout layouts[1]{};
    Delegate<void()> release;
    bool ready = false;
};

} // namespace

// 배열 대신 사용 대상마다 한 줄이고, Static Mesh만 고급 줄이다. 분류는 Material 바로 뒤에 온다.
TEST(MaterialUsageLayout_OneRowPerUsage) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    UsagePanel panel(bench);
    REQUIRE(panel.ready);
    CHECK(panel.Lists(panel.Find({UsageRoot}),
                      {"Used with Skeletal Mesh", "Used with Morph Targets", "Used with Clothing",
                       SplineRow, TerrainRow, "Used with Plume Sprites", "Used with Plume Ribbons",
                       "Used with Plume Mesh Particles", "Used with Render Target", StaticRow}));
    CHECK(panel.Row(StaticRow).advanced);
    CHECK(!panel.Row(SplineRow).advanced);
    ui::PropertyGridItem first;
    REQUIRE(panel.Source().Describe(panel.KeyAt(0, 0), first));
    CHECK(InspectorPanel::Shows(first.displayName, "Material"));
    // Layered Surface는 필드가 없으면 없는 분류다.
    CHECK(panel.KeyAt(0, 1) == panel.Find({UsageRoot}) ||
          panel.KeyAt(0, 2) == panel.Find({UsageRoot}));

    for (const StringView name : {SplineRow, StaticRow}) {
        const ui::CheckBox* check = panel.Check(name);
        REQUIRE(check != nullptr);
        CHECK(check->GetState() ==
              (name == StaticRow ? ui::CheckState::Checked : ui::CheckState::Unchecked));
    }
}

// 누를 때마다 undo 하나다. 켜면 끝에 더하고 끄면 같은 이름을 모두 뺀다.
TEST(MaterialUsageLayout_PressIsOneUndo) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    UsagePanel panel(bench, {material::TerrainVertexInputName, material::StaticMeshVertexInputName,
                             material::TerrainVertexInputName});
    REQUIRE(panel.ready);
    const usize undos = bench.UndoCount();
    REQUIRE(panel.Press(SplineRow));
    CHECK(panel.Holds({material::TerrainVertexInputName, material::StaticMeshVertexInputName,
                       material::TerrainVertexInputName, material::SplineMeshVertexInputName}));
    CHECK(bench.UndoCount() == undos + 1);

    REQUIRE(panel.Press(TerrainRow));
    CHECK(panel.Holds({material::StaticMeshVertexInputName, material::SplineMeshVertexInputName}));
    CHECK(bench.UndoCount() == undos + 2);

    REQUIRE(panel.Undo());
    REQUIRE(panel.Undo());
    CHECK(panel.Holds({material::TerrainVertexInputName, material::StaticMeshVertexInputName,
                       material::TerrainVertexInputName}));
}

// 이미 그 상태면 기록을 남기지 않는다.
TEST(MaterialUsageLayout_SameStateLeavesNoRecord) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    UsagePanel panel(bench);
    REQUIRE(panel.ready);
    const usize undos = bench.UndoCount();
    CHECK(panel.usages->SetUsed(bench.Intern(material::StaticMeshVertexInputName), true,
                                UsageTestTitle));
    CHECK(panel.usages->SetUsed(bench.Intern(material::TerrainVertexInputName), false,
                                UsageTestTitle));
    CHECK(bench.UndoCount() == undos);
}

// 되돌리기의 기준은 새 머티리얼이다: Static Mesh는 켜지고 나머지는 꺼진다.
TEST(MaterialUsageLayout_ResetsToNewMaterial) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    UsagePanel panel(bench, {material::TerrainVertexInputName});
    REQUIRE(panel.ready);
    CHECK(panel.Row(StaticRow).customResetVisible);
    CHECK(panel.Row(TerrainRow).customResetVisible);
    CHECK(!panel.Row(SplineRow).customResetVisible);
    const usize undos = bench.UndoCount();
    panel.Source().OnResetToDefault(panel.Find({UsageRoot, StaticRow}));
    panel.Source().OnResetToDefault(panel.Find({UsageRoot, TerrainRow}));
    panel.shown->FlushPending();
    CHECK(panel.Holds({material::StaticMeshVertexInputName}));
    CHECK(bench.UndoCount() == undos + 2);
    CHECK(!panel.Row(StaticRow).customResetVisible);
    CHECK(!panel.Row(TerrainRow).customResetVisible);
}

// 표에 없는 이름은 그 이름으로 한 줄이고, 끄면 빠진다. 쿠커가 정하는 이름도 숨기지 않는다.
TEST(MaterialUsageLayout_ShowsUnknownNames) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    UsagePanel panel(bench, {OldInput, material::StaticMeshVertexInputName, OldInput});
    REQUIRE(panel.ready);
    CHECK(panel.CountOf(panel.Find({UsageRoot})) == 11);
    CHECK(panel.Row(OldInput).customResetVisible);
    REQUIRE(panel.Press(OldInput));
    CHECK(panel.Holds({material::StaticMeshVertexInputName}));
    REQUIRE(panel.Undo());
    CHECK(panel.Holds({OldInput, material::StaticMeshVertexInputName, OldInput}));
}

// Name은 대소문자를 가리지 않으므로 대소문자만 다른 이름은 표의 줄이다. 줄을 따로 더하지 않는다.
TEST(MaterialUsageLayout_IgnoresNameCase) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    UsagePanel panel(bench, {"staticmesh", "TERRAIN"});
    REQUIRE(panel.ready);
    CHECK(panel.CountOf(panel.Find({UsageRoot})) == 10);
    for (const StringView name : {StaticRow, TerrainRow}) {
        const ui::CheckBox* check = panel.Check(name);
        REQUIRE(check != nullptr);
        CHECK(check->GetState() == ui::CheckState::Checked);
    }

    REQUIRE(panel.Press(TerrainRow));
    CHECK(panel.Holds({material::StaticMeshVertexInputName}));
}

// UI 머티리얼은 Static Mesh만 보인다. 숨긴 줄의 값은 남는다.
TEST(MaterialUsageLayout_UserInterfaceShowsStaticMeshOnly) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    UsagePanel panel(bench,
                     {material::StaticMeshVertexInputName, material::TerrainVertexInputName});
    REQUIRE(panel.ready);
    REQUIRE(panel.SetDomain(MaterialDomain::UserInterface));
    CHECK(panel.Lists(panel.Find({UsageRoot}), {StaticRow}));
    CHECK(panel.Holds({material::StaticMeshVertexInputName, material::TerrainVertexInputName}));
    REQUIRE(panel.Undo());
    CHECK(panel.CountOf(panel.Find({UsageRoot})) == 10);
}

// 보통 bool 칸과 같은 글을 복사하고 붙인다. 다른 글은 아무것도 바꾸지 않는다.
TEST(MaterialUsageLayout_CopyAndPaste) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    UsagePanel panel(bench);
    REQUIRE(panel.ready);
    const uint64 staticKey = panel.Find({UsageRoot, StaticRow});
    const uint64 terrainKey = panel.Find({UsageRoot, TerrainRow});
    REQUIRE(panel.Source().CanCopy(staticKey));
    panel.Source().OnCopy(staticKey);
    CHECK(DetailsClipboard().View() == "true");
    panel.Source().OnPaste(terrainKey);
    CHECK(panel.Holds({material::StaticMeshVertexInputName, material::TerrainVertexInputName}));

    REQUIRE(DetailsClipboard().TryAssign("maybe"));
    panel.Source().OnPaste(terrainKey);
    CHECK(panel.Holds({material::StaticMeshVertexInputName, material::TerrainVertexInputName}));

    REQUIRE(DetailsClipboard().TryAssign(" False\n"));
    panel.Source().OnPaste(terrainKey);
    CHECK(panel.Holds({material::StaticMeshVertexInputName}));
    panel.Source().OnCopy(terrainKey);
    CHECK(DetailsClipboard().View() == "false");
}

// 읽기 전용 문서에서는 줄이 꺼지고 값이 바뀌지 않는다.
TEST(MaterialUsageLayout_ReadOnlyDocument) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    UsagePanel panel(bench);
    REQUIRE(panel.ready);
    bench.document->SetReadOnly(true);
    CHECK(!panel.Row(TerrainRow).enabled);
    CHECK(!panel.usages->SetUsed(bench.Intern(material::TerrainVertexInputName), true,
                                 UsageTestTitle));
    CHECK(panel.Holds({material::StaticMeshVertexInputName}));
    bench.document->SetReadOnly(false);
    CHECK(panel.Row(TerrainRow).enabled);
}

// 문서를 놓은 뒤 남은 줄은 읽지도 쓰지도 않는다.
TEST(MaterialUsageLayout_AfterRelease) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    UsagePanel panel(bench);
    REQUIRE(panel.ready);
    const Name terrain = bench.Intern(material::TerrainVertexInputName);
    panel.usages->Release();
    CHECK(panel.usages->StateOf(terrain) == ui::CheckState::Indeterminate);
    CHECK(panel.usages->SetUsed(terrain, true, UsageTestTitle).Error() == ErrorCode::WrongContext);
    CHECK(!panel.Row(StaticRow).customResetVisible);
    CHECK(panel.Holds({material::StaticMeshVertexInputName}));
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
