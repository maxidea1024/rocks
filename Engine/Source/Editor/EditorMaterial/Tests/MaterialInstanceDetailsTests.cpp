#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/Instances/MaterialInstanceDetails.h"
#include "../Private/Instances/MaterialInstanceGroups.h"
#include "../Private/Instances/MaterialInstanceRowLabel.h"
#include "../Private/MaterialMaskCell.h"
#include "../Private/MaterialReferenceCell.h"
#include "MaterialFunctionInstanceTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Localization/TextContext.h>
#include <MaterialSchema/Nodes/Parameters/ParameterChannelNames.generated.h>
#include <MaterialSchema/Nodes/Parameters/ParameterChannelNames.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridCustomFilter.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Controls/CheckBox.h>

// 인스턴스 창의 세부 패널 시험이다(Docs/Design/MaterialEditor 15.5절): 묶음 안 묶음, 이름이 겹치는
// 줄, 노드가 준 범위와 이름, 줄의 순서와 거르기, 남은 override, 마스크 칸을 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

using editor::MaterialInstanceDetails;
using editor::MaterialInstanceGroup;
using editor::MaterialInstanceRowLabel;

constexpr Guid TintParameter{0x4d49, 7};
constexpr Guid RangeParameter{0x4d49, 8};
constexpr Guid MaskParameter{0x4d49, 9};
constexpr StringView BasePath = "/Game/Instances/M_Base";
constexpr StringView ParameterRoot = "Parameter Groups";
constexpr StringView ScalarGroup = "Scalar Parameter Values";
constexpr StringView SaveRow = "Save Instances";

// 이름과 묶음만 있는 줄이다.
bool AddRow(Array<MaterialInstanceRow>& rows, StringView name, StringView group,
            std::initializer_list<StringView> calls = {}) noexcept {
    MaterialInstanceRow row(rows.GetAllocator());
    row.cell = MaterialInstanceCell::Scalar;
    bool ok = row.parameter.name.TryAssign(name) && row.parameter.group.TryAssign(group);
    for (const StringView call : calls) {
        String text(rows.GetAllocator());
        ok = ok && text.TryAssign(call) && row.parameter.calls.TryPushBack(Move(text));
    }

    return ok && rows.TryPushBack(Move(row));
}

// 시험의 clipboard다.
String& DetailsClipboard() noexcept {
    static SystemAllocator allocator;
    static String text(allocator);
    return text;
}

// 세부 패널과 그 Inspector 보기다. 소멸: 패널(보기를 놓는다) → 값 칸 등록부.
struct DetailsPanel {
    explicit DetailsPanel(MaterialInstanceBench& bench) noexcept
        : allocator(bench.env.allocator), editors(allocator) {
        auto made = SharedPtr<MaterialInstanceDetails>::TryMake(allocator, allocator);
        auto text = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        if (!made || !text || !editor::RegisterDefaultValueEditors(editors) ||
            !editor::RegisterMaterialReferenceCell(editors) ||
            !editor::RegisterMaterialMaskCell(editors)) {
            return;
        }

        shaper = text.Value();
        details = Move(made.Value());
        editor::MaterialInstanceDetailsArgs args;
        args.details.allocator = &allocator;
        args.details.shaper = shaper;
        args.makeDetails = editor::AssetDetailsFactory::CreateRaw(this, &DetailsPanel::MakeContent);
        args.editing = bench.instances.Get();
        args.packages = bench.set.Get();
        args.catalog = &bench.catalog.Catalog();
        args.readPath = Delegate<Result<void>(AssetId, String&)>::CreateLambda(
            [](AssetId, String& out) noexcept { return out.TryAssign(BasePath); });
        args.saveSibling = Delegate<void()>::CreateLambda([this]() noexcept { ++siblings; });
        args.saveChild = Delegate<void()>::CreateLambda([this]() noexcept { ++children; });
        args.onOnlyOverriddenChanged = Delegate<void(bool)>::CreateLambda(
            [this](bool isOnly) noexcept { savedOnlyOverridden = isOnly; });
        args.platform = {
            .readClipboardText =
                [](String& out) noexcept { return out.TryAssign(DetailsClipboard().View()); },
            .writeClipboardText =
                [](StringView text) noexcept { return DetailsClipboard().TryAssign(text); }};
        args.notify = Delegate<void(Text)>::CreateLambda([this](Text) noexcept { ++problems; });
        ready = details->Start(Move(args)).IsOk() && view;
    }

    ~DetailsPanel() {
        if (details) {
            details->Stop();
        }
    }

    Result<editor::AssetDetailsContent> MakeContent(const editor::AssetDetailsArgs& args) noexcept {
        using ContentResult = Result<editor::AssetDetailsContent>;
        auto made = SharedPtr<editor::InspectorView>::TryMake(allocator, allocator, args.shaper,
                                                              ui::Platform{});
        if (!made) {
            return ContentResult::Failure(made.Error());
        }

        if (auto started = made.Value()->Initialize({.editors = &editors,
                                                     .instanceLayouts = args.instanceLayouts,
                                                     .emptyText = args.emptyText,
                                                     .customFilter = args.customFilter});
            !started) {
            return ContentResult::Failure(started.Error());
        }

        view = made.Value();
        filter = args.customFilter;
        editor::AssetDetailsContent content;
        content.element = SharedPtr<ui::Element>(view);
        content.release = Delegate<void()>::CreateLambda([this]() noexcept {
            view->ForgetDocument();
            view.Reset();
        });
        content.retarget = Delegate<Result<void>(const editor::AssetDetailsTargets&)>::CreateLambda(
            [this](const editor::AssetDetailsTargets& targets) noexcept {
                return view->SetTargets({.document = targets.document,
                                         .commands = targets.commands,
                                         .objects = targets.objects,
                                         .defaults = targets.defaults});
            });
        return ContentResult::Success(Move(content));
    }

    ui::PropertyGridSource& Source() noexcept {
        return view->Grid()->Source();
    }

    static bool Shows(const ui::PropertyGridText& name, StringView expected) noexcept {
        auto shown = ResolveText(name.text, TextContextSnapshot::Source());
        return shown && shown.Value().value.View() == expected;
    }

    uint32 CountOf(uint64 parent) noexcept {
        return parent == 0 ? Source().RootCount() : Source().ChildCount(parent);
    }

    uint64 KeyAt(uint64 parent, uint32 index) noexcept {
        return parent == 0 ? Source().RootKey(index) : Source().ChildKey(parent, index);
    }

    // 이름을 바깥부터 따라간 줄이다. 없으면 0이다.
    uint64 Find(std::initializer_list<StringView> path) noexcept {
        uint64 key = 0;
        for (const StringView name : path) {
            uint64 found = 0;
            for (uint32 index = 0; found == 0 && index < CountOf(key); ++index) {
                const uint64 child = KeyAt(key, index);
                ui::PropertyGridItem item;
                if (Source().Describe(child, item) && Shows(item.displayName, name)) {
                    found = child;
                }
            }

            if (found == 0) {
                return 0;
            }

            key = found;
        }

        return key;
    }

    // parent 바로 아래의 이름이 차례로 names인가다.
    bool Lists(uint64 parent, std::initializer_list<StringView> names) noexcept {
        if (CountOf(parent) != names.size()) {
            return false;
        }

        uint32 index = 0;
        for (const StringView name : names) {
            ui::PropertyGridItem item;
            if (!Source().Describe(KeyAt(parent, index++), item) ||
                !Shows(item.displayName, name)) {
                return false;
            }
        }

        return true;
    }

    Allocator& allocator;
    editor::InspectorValueEditors editors;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<editor::InspectorView> view;
    SharedPtr<MaterialInstanceDetails> details;
    uint32 siblings = 0;
    uint32 children = 0;
    uint32 problems = 0;
    SharedPtr<ui::PropertyGridCustomFilter> filter;
    Optional<bool> savedOnlyOverridden;
    bool ready = false;
};

template <class T>
T* FindElement(ui::Element* root, usize& skip) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* self = ui::ElementCast<T>(root); self != nullptr && skip-- == 0) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* found = FindElement<T>(root->ChildAt(index), skip)) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

// '|'는 묶음 안 묶음이고, 앞뒤 공백과 빈 이름은 버린다. 대소문자만 다르면 한 묶음이다. 이름이
// 없으면 종류의 묶음이다.
TEST(MaterialInstanceGroups_Nesting) {
    SystemAllocator allocator;
    Array<MaterialInstanceRow> rows(allocator);
    REQUIRE(AddRow(rows, "A", "Surface | Detail"));
    REQUIRE(AddRow(rows, "B", "surface"));
    REQUIRE(AddRow(rows, "C", "Surface||detail"));
    REQUIRE(AddRow(rows, "D", ""));
    REQUIRE(AddRow(rows, "E", " | "));
    REQUIRE(AddRow(rows, "F", "Hidden"));
    rows.Last().cell = MaterialInstanceCell::None;
    REQUIRE(AddRow(rows, "G", "50%/Detail"));

    Array<MaterialInstanceGroup> groups(allocator);
    REQUIRE(editor::BuildMaterialInstanceGroups(rows.View(), groups));
    REQUIRE(groups.Size() == 4);
    CHECK(groups[0].name.View() == "Surface");
    CHECK(groups[0].parent == IndexNone);
    REQUIRE(groups[0].rows.Size() == 1);
    CHECK(groups[0].rows[0] == 1);
    CHECK(groups[1].name.View() == "Detail");
    CHECK(groups[1].parent == 0);
    CHECK(groups[1].tag.View() == "Surface|Detail");
    REQUIRE(groups[1].rows.Size() == 2);
    CHECK(groups[1].rows[0] == 0 && groups[1].rows[1] == 2);
    CHECK(groups[2].name.IsEmpty());
    CHECK(groups[2].defaultGroup == MaterialParameterDefaultGroup::Scalar);
    CHECK(groups[2].rows.Size() == 2);
    CHECK(groups[3].name.View() == "50%/Detail");
    CHECK(groups[3].tag.View() == "50%25%2FDetail");

    Array<usize> all(allocator);
    REQUIRE(editor::CollectMaterialInstanceGroupRows(groups.View(), 0, all));
    REQUIRE(all.Size() == 3);
    CHECK(all[0] == 1 && all[1] == 0 && all[2] == 2);
}

// 한 묶음에 같은 이름이 둘 이상이면 부른 함수로, 그것도 같으면 번호로 가른다.
TEST(MaterialInstanceRowLabel_TellsSameNamesApart) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    Array<MaterialInstanceRow> rows(bench.env.allocator);
    REQUIRE(AddRow(rows, "Tint", ""));
    REQUIRE(AddRow(rows, "Tint", "", {"Weather", "Wetness"}));
    REQUIRE(AddRow(rows, "tint", "", {"Wetness"}));
    REQUIRE(AddRow(rows, "Tint", "", {"Snow"}));
    REQUIRE(AddRow(rows, "Tint", "Other"));
    REQUIRE(AddRow(rows, "Tint", "Twice"));
    REQUIRE(AddRow(rows, "Tint", "Twice"));
    Array<MaterialInstanceRowLabel> labels(bench.env.allocator);
    REQUIRE(editor::DescribeMaterialInstanceRows(*bench.set, bench.catalog.Catalog(), rows.View(),
                                                 labels));
    const StringView expected[] = {"Tint", "Tint (Wetness 1)", "tint (Wetness 2)", "Tint (Snow)",
                                   "Tint", "Tint (1)",         "Tint (2)"};
    REQUIRE(labels.Size() == sizeof(expected) / sizeof(expected[0]));
    for (usize index = 0; index < labels.Size(); ++index) {
        CHECK(labels[index].name.View() == expected[index]);
    }

    CHECK(labels[0].calls.IsEmpty());
    CHECK(labels[1].calls.View() == "Weather > Wetness");
}

// 슬라이더의 범위, 채널의 이름, 설명은 파라미터 노드의 것이다.
TEST(MaterialInstanceRowLabel_ReadsTheNode) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(WithBorrow<Material>(
        bench.set->Registry(), RepresentativeOf(*bench.set, BaseMaterialId),
        [&](Material& material) noexcept {
            NodeLayout place(bench.set->Registry().ObjectAllocator());
            place.node = RangeParameter;
            return bench.AddParameter(material, "Material.ScalarParameter", "Range", RangeParameter,
                                      [](NodePropertyWriter& out) noexcept {
                                          return out.WriteFloat("sliderMin", -1.0f) &&
                                                 out.WriteFloat("sliderMax", 2.0f);
                                      }) &&
                   bench.AddParameter(
                       material, "Material.VectorParameter", "Tint", TintParameter,
                       [&](NodePropertyWriter& out) noexcept {
                           const TypeSchema& schema =
                               GeneratedType<material::ParameterChannelNames>::Schema();
                           NodePropertyWriter names(bench.env.allocator, schema);
                           auto bytes =
                               names.WriteText("g", "Wetness")
                                   ? names.Finish()
                                   : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
                           return bytes &&
                                  out.WriteRecord("channelNames", schema, bytes.Value().View());
                       }) &&
                   place.bubble.TryAssign("How far it goes") && !material.layout.graphs.IsEmpty() &&
                   material.layout.graphs[0].nodes.TryPushBack(Move(place));
        }));
    REQUIRE(bench.Start());
    Array<MaterialInstanceRowLabel> labels(bench.env.allocator);
    REQUIRE(editor::DescribeMaterialInstanceRows(*bench.set, bench.catalog.Catalog(),
                                                 bench.instances->Rows(), labels));
    const usize range = bench.RowOf("Range");
    const usize tint = bench.RowOf("Tint");
    const usize gloss = bench.RowOf("Gloss");
    REQUIRE(range < labels.Size() && tint < labels.Size() && gloss < labels.Size());
    REQUIRE(labels[range].slider.HasValue());
    CHECK(labels[range].slider.Value().low == -1.0);
    CHECK(labels[range].slider.Value().high == 2.0);
    CHECK(labels[range].description.View() == "How far it goes");
    CHECK(!labels[gloss].slider.HasValue());
    CHECK(labels[gloss].description.IsEmpty());
    CHECK(labels[tint].channels[0].IsEmpty());
    CHECK(labels[tint].channels[1].View() == "Wetness");
}

// 분류는 UE의 순서다. 파라미터가 하나도 보이지 않아도 저장 단추는 있고, 결과에 닿지 않는 파라미터는
// Show Inactive에서만 흐린 이름으로 보인다.
TEST(MaterialInstanceDetails_OrderAndInactive) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    DetailsPanel panel(bench);
    REQUIRE(panel.ready);
    CHECK(panel.Lists(0, {ParameterRoot, "General", "Previewing"}));
    CHECK(panel.Lists(panel.Find({ParameterRoot}), {SaveRow}));

    const uint64 usage = panel.Find({"General", "Usage Flag Overrides"});
    REQUIRE(usage != 0);
    const uint64 general = panel.Find({"General"});
    CHECK(panel.KeyAt(general, panel.CountOf(general) - 1) == usage);
    CHECK(panel.CountOf(usage) == 8);
    CHECK(panel.Find({"General", "Usage Flag Overrides", "Skeletal Mesh"}) != 0);

    panel.details->SetFilter({.showInactive = true});
    CHECK(panel.Lists(panel.Find({ParameterRoot}), {ScalarGroup, "Static Switch Parameter Values",
                                                    "Texture Parameter Values", SaveRow}));
    CHECK(panel.Lists(panel.Find({ParameterRoot, ScalarGroup}), {"Gloss", "Shade"}));
    ui::PropertyGridItem gloss;
    REQUIRE(panel.Source().Describe(panel.Find({ParameterRoot, ScalarGroup, "Gloss"}), gloss));
    CHECK(gloss.subduedName);
    CHECK(DetailsPanel::Shows(gloss.toolTip, "Found in: /Game/Instances/M_Base"));
    REQUIRE(gloss.editConditionToggle.HasValue());
    CHECK(gloss.editConditionToggle.Value() == ui::CheckState::Unchecked);
}

// 함수 인스턴스에는 머티리얼 속성이 없다. General에는 부모만 있고, 레이어와 혼합의 인스턴스에서만
// 보인다(UE).
TEST(MaterialInstanceDetails_FunctionInstance) {
    FunctionInstanceBench bench;
    REQUIRE(bench.ok && bench.Start(ChildFunctionInstanceId));
    {
        DetailsPanel panel(bench);
        REQUIRE(panel.ready);
        panel.details->SetFilter({.showInactive = true});
        CHECK(panel.Lists(0, {ParameterRoot, "Previewing"}));
        CHECK(panel.Lists(panel.Find({ParameterRoot, ScalarGroup}), {"Gloss"}));
    }

    REQUIRE(bench.MakeLayers() && bench.set->MarkDirty(FixedId(BaseFunctionId)));
    bench.instances->Flush();
    DetailsPanel panel(bench);
    REQUIRE(panel.ready);
    CHECK(panel.Lists(0, {ParameterRoot, "General", "Previewing"}));
    CHECK(panel.Lists(panel.Find({"General"}), {"Parent"}));
}

// 덮은 것만 보일 때는 값을 켜고 끄는 대로 줄과 묶음이 생기고 없어진다.
TEST(MaterialInstanceDetails_OnlyOverridden) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    DetailsPanel panel(bench);
    REQUIRE(panel.ready);
    panel.details->SetFilter({.showInactive = true, .onlyOverridden = true});
    CHECK(panel.Lists(panel.Find({ParameterRoot}), {SaveRow}));
    CHECK(panel.Find({"General", "Usage Flag Overrides"}) == 0);
    CHECK(panel.Find({"General", "Material Property Overrides"}) == 0);

    REQUIRE(bench.Override(bench.RowOf("Shade"), true));
    panel.details->Update();
    CHECK(panel.Lists(panel.Find({ParameterRoot}), {ScalarGroup, SaveRow}));
    CHECK(panel.Lists(panel.Find({ParameterRoot, ScalarGroup}), {"Shade"}));

    REQUIRE(bench.Undo());
    panel.details->Update();
    CHECK(panel.Lists(panel.Find({ParameterRoot}), {SaveRow}));
}

// 보기 메뉴의 항목도 같은 거르기를 바꾸고 저장하게 알린다. 패널을 놓은 뒤에는 아무 일도 없다.
TEST(MaterialInstanceDetails_FilterFromTheViewMenu) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    DetailsPanel panel(bench);
    REQUIRE(panel.ready && panel.filter);
    CHECK(!panel.filter->isActive.Execute());
    panel.filter->toggle.Execute();
    CHECK(panel.filter->isActive.Execute() && panel.details->Filter().onlyOverridden);
    REQUIRE(panel.savedOnlyOverridden.HasValue());
    CHECK(panel.savedOnlyOverridden.Value());
    CHECK(panel.Lists(panel.Find({ParameterRoot}), {SaveRow}));

    panel.details->Stop();
    panel.details.Reset();
    panel.filter->toggle.Execute();
    CHECK(!panel.filter->isActive.Execute() && panel.savedOnlyOverridden.Value());
}

// 묶음의 값을 복사해 붙이면 켠 줄과 끈 줄이 모두 그대로 돌아온다. undo 하나다. 닿지 않는 파라미터도
// 든다. 맞지 않는 글은 바꾸지 않고 알린다.
TEST(MaterialInstanceDetails_CopiesAndPastesAGroup) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    REQUIRE(bench.Override(bench.RowOf("Gloss"), true));
    REQUIRE(bench.SetScalar(bench.RowOf("Gloss"), EditedGloss));
    DetailsPanel panel(bench);
    REQUIRE(panel.ready);
    panel.details->SetFilter({.showInactive = true});
    const auto group = [&panel]() noexcept { return panel.Find({ParameterRoot, ScalarGroup}); };
    REQUIRE(group() != 0 && panel.Source().CanCopy(group()));
    panel.Source().OnCopy(group());
    CHECK(DetailsClipboard().View() ==
          "Gloss.Override=True,Gloss.Value=\"0.75\",Shade.Override=False");

    REQUIRE(bench.Override(bench.RowOf("Gloss"), false));
    REQUIRE(bench.Override(bench.RowOf("Shade"), true));
    panel.details->Update();
    const usize undos = bench.UndoCount();
    REQUIRE(panel.Source().CanPaste(group()));
    panel.Source().OnPaste(group());
    CHECK(bench.UndoCount() == undos + 1 && panel.problems == 0);
    CHECK(bench.Stored(GlossParameter) == Optional<float>(EditedGloss));
    CHECK(!bench.Stored(ShadeParameter).HasValue());

    REQUIRE(DetailsClipboard().TryAssign("Gloss.Override=True,Gloss.Value=\"None\""));
    panel.Source().OnPaste(group());
    CHECK(panel.problems == 1 && bench.UndoCount() == undos + 1);
    REQUIRE(DetailsClipboard().TryAssign("Elsewhere.Override=False"));
    panel.Source().OnPaste(group());
    CHECK(panel.problems == 2 && bench.UndoCount() == undos + 1);
    REQUIRE(DetailsClipboard().TryAssign("Gloss"));
    CHECK(!panel.Source().CanPaste(group()));
}

// 부모에 없는 override는 묶음 뒤의 줄에 보이고, Remove가 지운다. 저장 단추는 창에 알린다.
TEST(MaterialInstanceDetails_TrailingRows) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(
        bench.AddScalarOverride(ChildInstanceId, BaseMaterialId, MissingParameter, EditedGloss));
    REQUIRE(bench.Start());
    DetailsPanel panel(bench);
    REQUIRE(panel.ready);
    constexpr StringView Unused = "1 override is not used by the parent.";
    REQUIRE(panel.Lists(panel.Find({ParameterRoot}), {Unused, SaveRow}));

    const auto press = [&](StringView row, usize number) noexcept {
        ui::PropertyGridItem item;
        if (!panel.Source().Describe(panel.Find({ParameterRoot, row}), item)) {
            return false;
        }

        auto made = panel.Source().MakeWholeRowElement(item, bench.env.allocator);
        auto* button = made ? FindElement<ui::ActionButton>(made.Value().Get(), number) : nullptr;
        return button != nullptr &&
               button->PerformAccessibleAction(ui::AccessibleAction::Invoke, {});
    };
    REQUIRE(press(SaveRow, 0));
    CHECK(panel.siblings == 1 && panel.children == 0);
    REQUIRE(press(SaveRow, 1));
    CHECK(panel.siblings == 1 && panel.children == 1);
    REQUIRE(press(Unused, 0));
    bench.instances->Flush();
    panel.details->Update();
    CHECK(!bench.Stored(MissingParameter).HasValue());
    CHECK(panel.Lists(panel.Find({ParameterRoot}), {SaveRow}));
}

// 후처리 바탕이면 읽는 이름의 묶음과 쓰는 이름의 줄이 필드 뒤에 온다.
TEST(MaterialInstanceDetails_SceneTextures) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok && bench.SetParent(ParentInstanceId, PostMaterialId) && bench.Start());
    DetailsPanel panel(bench);
    REQUIRE(panel.ready);
    CHECK(panel.Lists(0, {ParameterRoot, "General", "Previewing", "Post Process Overrides"}));
    const uint64 post = panel.Find({"Post Process Overrides"});
    const uint64 inputs = panel.Find({"Post Process Overrides", "User Scene Texture Inputs"});
    const uint64 output = panel.Find({"Post Process Overrides", "User Scene Texture Output"});
    const uint32 count = panel.CountOf(post);
    REQUIRE(count > 2 && inputs != 0 && output != 0);
    CHECK(panel.KeyAt(post, count - 2) == inputs);
    CHECK(panel.KeyAt(post, count - 1) == output);
    CHECK(panel.Lists(inputs, {"Glow"}));
}

// 맞지 않는 텍스처의 줄에는 경고와 그 글이 든 툴팁이 있다. 텍스처의 설정을 고치면 사라진다.
TEST(MaterialInstanceDetails_TextureWarning) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    const auto configure = [&](TextureCompressionSettings compression) noexcept {
        return WithBorrow<Texture2D>(bench.set->Registry(),
                                     RepresentativeOf(*bench.set, NewTextureId),
                                     [&](Texture2D& texture) noexcept {
                                         texture.compressionSettings = compression;
                                         return true;
                                     }) &&
               bench.set->MarkDirty(FixedId(NewTextureId));
    };
    REQUIRE(configure(TextureCompressionSettings::Normalmap));
    const usize row = bench.RowOf("Albedo");
    REQUIRE(bench.Override(row, true));
    DetailsPanel panel(bench);
    REQUIRE(panel.ready);
    panel.details->SetFilter({.showInactive = true});
    const auto describe = [&panel]() noexcept {
        ui::PropertyGridItem item;
        CHECK(panel.Source().Describe(
            panel.Find({ParameterRoot, "Texture Parameter Values", "Albedo"}), item));
        return item;
    };
    CHECK(!describe().nameWarning.text.IsValid());

    REQUIRE(bench.Set(bench.instances->RowObject(row), "texture.assetId", bench.Asset(NewTextureId))
                .IsSuccess());
    bench.instances->Flush();
    panel.details->Update();
    constexpr StringView Warning =
        "The material samples this texture as Color, but its settings are for Normal.";
    ui::PropertyGridItem item = describe();
    CHECK(panel.Shows(item.nameWarning, Warning) && !item.nameWarningIsError);
    auto toolTip = ResolveText(item.toolTip.text, TextContextSnapshot::Source());
    REQUIRE(toolTip);
    const StringView whole = toolTip.Value().value.View();
    REQUIRE(whole.ByteCount() > Warning.ByteCount());
    CHECK(StringView(whole.Data(), Warning.ByteCount()) == Warning);

    REQUIRE(configure(TextureCompressionSettings::Default));
    panel.details->Update();
    CHECK(!describe().nameWarning.text.IsValid());
}

// 마스크 줄은 체크 넷의 칸 하나다. 켠 줄의 체크를 누르면 그 채널만 바뀌고 undo 하나다.
TEST(MaterialInstanceDetails_MaskCell) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(WithBorrow<Material>(
        bench.set->Registry(), RepresentativeOf(*bench.set, BaseMaterialId),
        [&](Material& material) noexcept {
            return bench.AddParameter(material, "Material.StaticComponentMaskParameter", "Channels",
                                      MaskParameter, [](NodePropertyWriter& out) noexcept {
                                          return out.WriteBool("defaultR", true).IsOk();
                                      });
        }));
    REQUIRE(bench.Start());
    const usize row = bench.RowOf("Channels");
    REQUIRE(bench.Override(row, true));
    DetailsPanel panel(bench);
    REQUIRE(panel.ready);
    panel.details->SetFilter({.showInactive = true});
    const uint64 key =
        panel.Find({ParameterRoot, "Static Component Mask Parameter Values", "Channels"});
    REQUIRE(key != 0);
    CHECK(panel.CountOf(key) == 0);
    ui::PropertyGridItem item;
    REQUIRE(panel.Source().Describe(key, item));
    auto cell = panel.Source().MakeValueElement(item, bench.env.allocator);
    REQUIRE(cell);
    ui::CheckBox* checks[4] = {};
    for (usize channel = 0; channel < 4; ++channel) {
        usize skip = channel;
        checks[channel] = FindElement<ui::CheckBox>(cell.Value().Get(), skip);
        REQUIRE(checks[channel] != nullptr);
        CHECK(checks[channel]->GetState() ==
              (channel == 0 ? ui::CheckState::Checked : ui::CheckState::Unchecked));
    }

    const usize undos = bench.UndoCount();
    REQUIRE(checks[2]->PerformAccessibleAction(ui::AccessibleAction::Toggle, {}));
    bench.instances->Flush();
    CHECK(bench.UndoCount() == undos + 1);
    CHECK(bench.Show(row, [](MaterialParameterObject& value) noexcept {
        return value.mask.r && !value.mask.g && value.mask.b && !value.mask.a;
    }));
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
