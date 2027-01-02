// 고른 식생 타입의 세부 정보 시험이다(Docs/Design/Foliage 11.11절 "세부 정보", 11.14절 FL3a6c).
#include "FoliageDetailsTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Details/FoliageReapplyField.h"

#include <Base/InitializerList.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <Meta/EditorMetadata.h>
#include <Meta/TypeSchema.h>
#include <UiFramework/Layout/Splitter.h>

namespace rocks::test::foliage_details_tests_file {

namespace {

using namespace rocks::test::foliage_details_support;

const AssetId Bush = FixedId(BushAsset);
constexpr StringView OakPath = "/Game/Trees/Oak";

StringView NameOf(const FieldSchema& field) noexcept {
    const Span<const char> name = EffectiveToolName(field);
    return StringView(name.Data(), name.Size());
}

StringView CategoryOf(const FieldSchema& field) noexcept {
    return field.editor == nullptr
               ? StringView()
               : StringView(field.editor->category.Data(), field.editor->category.Size());
}

usize CountReapplied(StringView field) noexcept {
    usize count = 0;
    for (const FoliageReapplyField& each : FoliageReapplyFields()) {
        count += each.field == field ? 1 : 0;
    }

    return count;
}

usize CountPaintOnly(StringView field) noexcept {
    usize count = 0;
    for (const StringView each : FoliagePaintOnlyFields()) {
        count += each == field ? 1 : 0;
    }

    return count;
}

bool IsFlagUsed(StringView flag) noexcept {
    for (const FoliageReapplyField& each : FoliageReapplyFields()) {
        if (each.flagName == flag && each.hasCheck) {
            return true;
        }
    }

    return false;
}

// 표에 있는 것의 수에서 schema에 없는 이름이 드러난다.
struct FieldCounts {
    usize placing = 0;
    usize flags = 0;
};

FieldCounts CheckFields() noexcept {
    FieldCounts counts;
    for (const FieldSchema& field : GeneratedType<FoliageType>::Schema().fields) {
        const StringView name = NameOf(field);
        const StringView category = CategoryOf(field);
        if (category == "Painting" || category == "Placement") {
            ++counts.placing;
            CHECK(CountReapplied(name) + CountPaintOnly(name) == 1);
        } else if (category == "Reapply") {
            ++counts.flags;
            CHECK(IsFlagUsed(name));
        }
    }

    return counts;
}

bool ShowsTitle(DetailsScene& scene, StringView title) noexcept {
    return SaysText(scene.Panel().Types()->DetailsTitle()->BoundText(), title);
}

} // namespace

// 놓는 규칙의 필드는 모두 다시 적용할 때 보이거나 감추는 것으로 정해져 있다. 새 필드를 넣고 표를
// 잊으면 여기서 드러난다.
TEST(FoliageEditor_ReapplyTableCoversEveryRule) {
    const FieldCounts counts = CheckFields();
    CHECK(counts.placing == FoliageReapplyFields().Size() + FoliagePaintOnlyFields().Size());
    CHECK(counts.flags > 0);
}

// 고른 타입의 이름이나 수가 머리줄에 있고, 묶음은 UE의 차례다. 고르지 않으면 안내 글이다. 다시
// 적용하는 값은 보이지 않는다.
TEST(FoliageEditor_DetailsShowTheChosenTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DetailsScene scene(env);
    REQUIRE(scene.Start());
    CHECK(!scene.Details().Inspector()->IsShowingGrid() && ShowsTitle(scene, "Details"));

    REQUIRE(scene.ChooseOnly(Span<const AssetId>(&Bush, 1)));
    CHECK(scene.Details().Inspector()->IsShowingGrid() && ShowsTitle(scene, "Details: Bush"));
    constexpr StringView Categories[] = {
        "Actor", "Painting", "Placement", "Instance Settings", "Scalability", "Virtual Texture"};
    for (uint32 index = 0; index < Span<const StringView>(Categories).Size(); ++index) {
        CHECK(scene.Category(index) == Categories[index]);
    }

    for (uint32 index = 0; index < scene.Rows().RootCount(); ++index) {
        CHECK(scene.Category(index) != "Procedural");
    }

    CHECK(scene.Row("density") != 0 && scene.Row("averageNormal") != 0);
    CHECK(scene.Row("densityAdjustmentFactor") == 0 && scene.Row("reapplyDensity") == 0);
    CHECK(!scene.Item("radius").editConditionToggle.HasValue());

    const AssetId oak = scene.AddType(OakPath);
    REQUIRE(scene.ChooseOnly(Span<const AssetId>({Bush, oak})));
    CHECK(scene.Editing().Objects().Size() == 2);
    CHECK(ShowsTitle(scene, "Details: 2 foliage types selected"));
    REQUIRE(scene.ChooseOnly({}));
    CHECK(!scene.Details().Inspector()->IsShowingGrid() && scene.Editing().Objects().IsEmpty());

    // 열지 못하는 타입은 세지 않는다.
    editor::AssetOperationReport report(env.allocator);
    REQUIRE(scene.level.base.session.Delete(OakPath, editor::AssetDeleteMode::Force, report) &&
            scene.Update() && scene.ChooseOnly(Span<const AssetId>({Bush, oak})));
    CHECK(scene.Editing().Objects().Size() == 1 && ShowsTitle(scene, "Details: Bush"));
}

// 여러 타입을 함께 고친 것은 에셋의 되돌리기 하나다. 레벨의 기록은 그대로다. 되돌리는 키는 할 일이
// 있을 때만 받는다.
TEST(FoliageEditor_DetailsEditTypesTogether) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DetailsScene scene(env);
    REQUIRE(scene.Start());
    const AssetId oak = scene.AddType(OakPath);
    REQUIRE(scene.ChooseOnly(Span<const AssetId>({Bush, oak})));
    const float bushDensity = scene.Density(Bush);
    const float oakDensity = scene.Density(oak);
    REQUIRE(bushDensity != oakDensity && scene.Item("density").undetermined);
    REQUIRE(scene.Document().History().Reset() && scene.assetEditing->History().Reset());
    CHECK(!scene.PressChord(UndoKey) && !scene.PressChord(RedoKey));

    REQUIRE(scene.SetNumber("density", 25.0f));
    CHECK(scene.Density(Bush) == 25.0f && scene.Density(oak) == 25.0f);
    CHECK(!scene.Item("density").undetermined);
    CHECK(scene.AssetUndos() == 1 && scene.LevelUndos() == 0);
    const EditorPackageInfo* const info = scene.level.base.session.Packages().Find(oak);
    CHECK(info != nullptr && info->dirty);

    CHECK(scene.PressChord(UndoKey) && scene.Update());
    CHECK(scene.Density(Bush) == bushDensity && scene.Density(oak) == oakDensity);
    CHECK(!scene.PressChord(UndoKey) && scene.PressChord(RedoKey) && scene.Update());
    CHECK(scene.Density(Bush) == 25.0f && scene.Density(oak) == 25.0f);
    CHECK(!scene.PressChord(RedoKey) && scene.LevelUndos() == 0);
}

// 다시 적용하는 도구에서는 다시 적용할 수 있는 항목만, 저마다 상자와 함께 보인다. 축의 크기는
// 크기를 다시 정할 때만 보인다.
TEST(FoliageEditor_DetailsShowReapplyChecks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DetailsScene scene(env);
    REQUIRE(scene.Start() && scene.ChooseOnly(Span<const AssetId>(&Bush, 1)));
    scene.Mode()->SetTool(FoliageToolKind::Reapply);
    REQUIRE(scene.Update());
    CHECK(scene.Rows().RootCount() == 2 && scene.Category(0) == "Painting" &&
          scene.Category(1) == "Placement");
    for (const StringView field : FoliagePaintOnlyFields()) {
        CHECK(scene.Row(field) == 0);
    }

    for (const FoliageReapplyField& each : FoliageReapplyFields()) {
        if (each.needsScaling) {
            CHECK(scene.Row(each.field) == 0);
            continue;
        }

        const ui::PropertyGridItem item = scene.Item(each.field);
        CHECK(item.editConditionToggle.HasValue() == each.hasCheck);
        CHECK(!each.hasCheck || *item.editConditionToggle == ui::CheckState::Unchecked);
        CHECK(each.hasCheck || !item.enabled);
    }

    // 세 축이 같은 크기면 X만 있다.
    REQUIRE(scene.SetCheck("scaling", true));
    CHECK(scene.Row("scaleX") != 0 && scene.Row("scaleY") == 0 && scene.Row("scaleZ") == 0);
    REQUIRE(scene.ScaleAxesFreely());
    for (const FoliageReapplyField& each : FoliageReapplyFields()) {
        CHECK(scene.Row(each.field) != 0);
    }

    REQUIRE(scene.assetEditing->History().Undo() && scene.assetEditing->History().Undo() &&
            scene.Update());
    CHECK(scene.Row("scaleX") == 0);
    scene.Mode()->SetTool(FoliageToolKind::Paint);
    REQUIRE(scene.Update());
    CHECK(scene.Row("density") != 0 && scene.Row("scaleX") != 0);
    CHECK(!scene.Item("radius").editConditionToggle.HasValue());
}

// 표의 상자는 저마다 제 값을 고친다. 고른 타입끼리 다르면 섞인 모양이고, 누르면 모두가 되돌리기
// 하나로 바뀐다.
TEST(FoliageEditor_ReapplyChecksWriteTheTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DetailsScene scene(env);
    REQUIRE(scene.Start());
    const AssetId oak = scene.AddType(OakPath);
    scene.Mode()->SetTool(FoliageToolKind::Reapply);
    REQUIRE(scene.ChooseOnly(Span<const AssetId>(&Bush, 1)) && scene.SetCheck("scaling", true) &&
            scene.ScaleAxesFreely());
    for (const FoliageReapplyField& each : FoliageReapplyFields()) {
        if (!each.hasCheck) {
            continue;
        }

        const auto read = [&each](const FoliageType& type) noexcept { return type.*each.flag; };
        REQUIRE(scene.SetCheck(each.field, true));
        CHECK(scene.Of(Bush, read) && !scene.Of(oak, read));
        CHECK(*scene.Item(each.field).editConditionToggle == ui::CheckState::Checked);
    }

    // 함께 켜지는 항목도 제 조건은 따른다. 상자 타입은 면에 맞추지 않는다.
    CHECK(!scene.Item("alignMaxAngle").enabled);
    REQUIRE(scene.EditBush([](FoliageType& type) noexcept { type.alignToNormal = true; }) &&
            scene.Update());
    CHECK(scene.Item("alignMaxAngle").enabled);
    REQUIRE(scene.ChooseOnly(Span<const AssetId>({Bush, oak})));
    CHECK(*scene.Item("radius").editConditionToggle == ui::CheckState::Indeterminate);
    REQUIRE(scene.assetEditing->History().Reset() && scene.SetCheck("radius", true));
    const auto radius = [](const FoliageType& type) noexcept { return type.reapplyRadius; };
    CHECK(scene.Of(Bush, radius) && scene.Of(oak, radius) && scene.AssetUndos() == 1);
    CHECK(scene.PressChord(UndoKey) && scene.Update());
    CHECK(scene.Of(Bush, radius) && !scene.Of(oak, radius));
    CHECK(*scene.Item("radius").editConditionToggle == ui::CheckState::Indeterminate);
}

// 고른 것 가운데 하나라도 쓸 수 없으면 까닭을 보이고 아무것도 고치지 않는다. 레벨을 고칠 수 없는
// 것은 세부 정보를 막지 않는다.
TEST(FoliageEditor_DetailsLockReadOnlyTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DetailsScene scene(env);
    REQUIRE(scene.Start());
    const AssetId oak = scene.AddType(OakPath);
    scene.block = EditorModeBlock::Tryout;
    REQUIRE(scene.ChooseOnly(Span<const AssetId>({Bush, oak})));
    CHECK(!IsShown(scene.Details().ReadOnlyNotice()) && scene.SetNumber("density", 25.0f));

    REQUIRE(scene.level.base.session.Packages().MarkWriteProtected(oak));
    scene.Mode()->RequestUpdate();
    REQUIRE(scene.Update());
    CHECK(IsShown(scene.Details().ReadOnlyNotice()) && scene.Item("density").readOnly);
    CHECK(!scene.Details().Inspector()->FindField(scene.Item("density").persistId).IsEditable());
    scene.Editing().SetFlag("reapplyRadius", true, "Edit Reapply Settings");
    CHECK(!scene.Of(Bush, [](const FoliageType& type) noexcept { return type.reapplyRadius; }));

    REQUIRE(scene.ChooseOnly(Span<const AssetId>(&Bush, 1)));
    CHECK(!IsShown(scene.Details().ReadOnlyNotice()) && scene.SetNumber("density", 30.0f));
    CHECK(scene.Density(Bush) == 30.0f && scene.Density(oak) == 25.0f);
}

// 머리줄이 세부 정보를 접고, 선을 끌면 높이가 바뀐다. 모드를 껐다 켜도 남는다.
TEST(FoliageEditor_DetailsFoldAndResize) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DetailsScene scene(env);
    REQUIRE(scene.Start());
    FoliageTypesArea& area = *scene.Panel().Types();
    CHECK(area.DetailsHeader()->IsExpanded() && IsShown(&scene.Details()));
    PressKey(*area.DetailsHeader()->HeaderButton());
    REQUIRE(scene.Update());
    CHECK(!scene.Mode()->PaletteLook().showsDetails && !IsShown(&scene.Details()));
    CHECK(area.Split()->SlotLength(1) == 0.0f);
    PressKey(*area.DetailsHeader()->HeaderButton());
    REQUIRE(scene.Update());
    CHECK(IsShown(&scene.Details()) && area.Split()->SlotLength(1) > 0.0f);

    ui::Splitter& split = *area.Split();
    const float before = split.SlotLength(1);
    const Vec2 grab{split.GetGeometry().size.x * 0.5f,
                    (split.SlotLength(0) + split.SlotOffset(1)) * 0.5f};
    constexpr float Drag = 20.0f;
    const auto at = [&split, &grab](ui::PointerEventType type, float down) noexcept {
        return ui::PointerEvent{
            .type = type, .position = split.GetGeometry().render.Apply({grab.x, grab.y + down})};
    };
    CHECK(split.OnPreviewPointerDown(at(ui::PointerEventType::Down, 0.0f)).handled);
    (void)split.OnPointerEvent(at(ui::PointerEventType::Move, Drag));
    (void)split.OnPointerEvent(at(ui::PointerEventType::Up, Drag));
    REQUIRE(scene.Update());
    const float after = split.SlotLength(1);
    CHECK(after < before);
    const float share = scene.Mode()->PaletteLook().detailsShare;
    CHECK(share > 0.0f && share < FoliagePaletteLook::DefaultDetailsShare);
    CHECK(share == split.SlotValue(1) / (split.SlotValue(0) + split.SlotValue(1)));

    FoliagePaletteLook look = scene.Mode()->PaletteLook();
    look.showsDetails = false;
    scene.Mode()->SetPaletteLook(look);
    REQUIRE(scene.modes.Activate(editor::SelectionModeId) && scene.Enter());
    CHECK(scene.Mode()->PaletteLook().detailsShare == share);
    CHECK(!scene.Mode()->PaletteLook().showsDetails);
}

// 닫았다 다시 연 타입은 새 객체를 보인다. 모드가 끝나면 대상을 놓는다.
TEST(FoliageEditor_DetailsFollowPackagesAndTheMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DetailsScene scene(env);
    REQUIRE(scene.Start());
    const AssetId oak = scene.AddType(OakPath);
    REQUIRE(scene.ChooseOnly(Span<const AssetId>(&oak, 1)));
    REQUIRE(scene.Editing().Objects().Size() == 1);
    const ObjectHandle first = scene.Editing().Objects()[0];
    REQUIRE(scene.level.base.session.Packages().Close(oak));
    REQUIRE(scene.Details().Refresh(Span<const AssetId>(&oak, 1), false));
    REQUIRE(scene.Editing().Objects().Size() == 1);
    CHECK(!(scene.Editing().Objects()[0] == first) && scene.Row("density") != 0);

    const SharedPtr<ui::Element> kept = scene.panel;
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(!scene.Editing().IsStarted() && scene.Details().Inspector()->TargetCount() == 0);
    CHECK(scene.Details().Refresh(Span<const AssetId>(&oak, 1), false));
    CHECK(!scene.Editing().IsStarted() && !scene.PressChord(UndoKey));
}

// 에셋의 기록부가 없으면 비어 있고, Inspector 모듈이 없으면 팔레트만 있다.
TEST(FoliageEditor_DetailsNeedTheirServices) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DetailsScene scene(env);
    REQUIRE(scene.PaletteScene::Start() && scene.Choose(Bush) && scene.Update());
    CHECK(!scene.Editing().IsStarted() && !scene.Details().Inspector()->IsShowingGrid());
    CHECK(!scene.PressChord(UndoKey));

    const editor::PanelContext context{.allocator = scene.allocator, .shaper = scene.shaper};
    auto bare = scene.Mode()->MakePanel(context);
    REQUIRE(bare);
    FoliageTypesArea& area = *static_cast<FoliageEditorPanel&>(*bare.Value()).Types();
    CHECK(area.Details() == nullptr && area.DetailsHeader() == nullptr);
    CHECK(area.Palette() != nullptr && area.Refresh());
}

} // namespace rocks::test::foliage_details_tests_file
#endif
