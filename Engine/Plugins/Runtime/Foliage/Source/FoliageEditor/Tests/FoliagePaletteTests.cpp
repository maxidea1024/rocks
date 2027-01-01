// 식생 팔레트의 저장과 되돌리기(Docs/Design/Foliage 11.9절, 11.14절 FL3a5).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageToolTestSupport.h"

#include <Foliage/FoliagePaletteActor.generated.h>
#include <Foliage/FoliagePaletteActor.h>

namespace rocks::test::foliage_palette_tests_file {

namespace {

using namespace rocks::test::foliage_tools_support;

using TypeRef = SoftObjectRef<FoliageType>;
using TypeRefs = Array<TypeRef>;

TypeRef RefOf(uint64 id) noexcept {
    TypeRef type(FoliageAllocator());
    CHECK(type.TryAssign(asset_test::FixedId(id), StringView()));
    return type;
}

// 되돌리기 하나로 고친다. 바뀐 것이 없으면 기록을 남기지 않는다.
bool ChangePalette(EditorRig& rig, Span<const TypeRef> added, Span<const AssetId> removed) {
    editor::TransactionScope scope(rig.History(), "Change Palette");
    const auto edited =
        EditFoliagePalette(rig.Current(), rig.History(), {.added = added, .removed = removed});
    CHECK(edited);
    const bool isChanged = edited && edited.Value();
    if (!isChanged) {
        CHECK(scope.Cancel());
    }

    return isChanged;
}

// 팔레트가 ids를 그 차례로 갖는지다.
bool Lists(World& world, Span<const uint64> ids) noexcept {
    TypeRefs types(FoliageAllocator());
    if (!AppendFoliagePalette(world, types) || types.Size() != ids.Size()) {
        return false;
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        if (types[index].asset != asset_test::FixedId(ids[index])) {
            return false;
        }
    }

    return true;
}

// 레벨에 이미 있던 팔레트를 만든다.
void SpawnPalette(World& world, Span<const uint64> ids) noexcept {
    auto actor = world.SpawnActor<FoliagePaletteActor>();
    REQUIRE(actor);
    CHECK(world.With<FoliagePaletteActor>(actor.Value(),
                                          [ids](FoliagePaletteActor& palette) noexcept {
                                              for (const uint64 id : ids) {
                                                  CHECK(palette.types.TryPushBack(RefOf(id)));
                                              }
                                          }));
}

constexpr uint64 GrassOnly[] = {GrassType};
constexpr uint64 TreeOnly[] = {TreeType};
constexpr uint64 GrassAndTree[] = {GrassType, TreeType};
constexpr uint64 GrassAndMissing[] = {GrassType, MissingType};
constexpr uint64 TreeAndMissing[] = {TreeType, MissingType};
constexpr uint64 AllTypes[] = {GrassType, TreeType, MissingType};

usize CountPalettes(World& world) noexcept {
    return world.GetSubsystem<FoliageWorldSubsystem>()->Palettes().Size();
}

} // namespace

// 첫 타입이 Actor를 만들고, 더 더해도 그 Actor를 쓰고, 비면 지운다. 하나하나 되돌린다.
TEST(FoliageEditor_PaletteEditsAreUndoable) {
    StrokeBench bench;
    EditorRig rig(bench);
    World& world = rig.Current();
    const TypeRef both[] = {RefOf(GrassType), RefOf(TreeType)};
    CHECK(Lists(world, {}) && CountPalettes(world) == 0);
    CHECK(ChangePalette(rig, Span<const TypeRef>(both, 1), {}));
    REQUIRE(CountPalettes(world) == 1);
    const ObjectHandle palette = world.GetSubsystem<FoliageWorldSubsystem>()->Palettes()[0];
    CHECK(Lists(world, GrassOnly) && ChangePalette(rig, both, {}));
    CHECK(Lists(world, GrassAndTree) && CountPalettes(world) == 1);
    CHECK(world.GetSubsystem<FoliageWorldSubsystem>()->Palettes()[0] == palette);

    // 이미 있는 것을 더하거나 없는 것을 빼면 기록이 없다.
    const AssetId unknown = asset_test::FixedId(MissingType);
    const usize recorded = rig.History().UndoCount();
    CHECK(!ChangePalette(rig, both, Span<const AssetId>(&unknown, 1)));
    CHECK(rig.History().UndoCount() == recorded);

    const AssetId ids[] = {both[0].asset, both[1].asset};
    CHECK(ChangePalette(rig, {}, Span<const AssetId>(ids, 1)) && Lists(world, TreeOnly));
    CHECK(ChangePalette(rig, {}, ids) && Lists(world, {}) && CountPalettes(world) == 0);

    CHECK(rig.Undo() && Lists(world, TreeOnly) && rig.Undo());
    CHECK(Lists(world, GrassAndTree) && rig.Undo() && Lists(world, GrassOnly));
    CHECK(rig.Undo() && Lists(world, {}) && CountPalettes(world) == 0);
    for (int32 step = 0; step < 4; ++step) {
        CHECK(rig.Redo());
    }

    CHECK(Lists(world, {}) && CountPalettes(world) == 0);
}

// 병합한 레벨에는 팔레트가 둘일 수 있다. 합쳐 읽고, 고칠 때 하나로 줄이고, 되돌리면 둘로 돌아간다.
TEST(FoliageEditor_TwoPalettesReadAsOne) {
    StrokeBench bench;
    World& world = bench.Current();
    SpawnPalette(world, GrassAndTree);
    SpawnPalette(world, TreeAndMissing);
    EditorRig rig(bench);
    CHECK(CountPalettes(world) == 2 && Lists(world, AllTypes));

    const AssetId tree = asset_test::FixedId(TreeType);
    CHECK(ChangePalette(rig, {}, Span<const AssetId>(&tree, 1)));
    CHECK(CountPalettes(world) == 1 && Lists(world, GrassAndMissing));
    CHECK(rig.Undo() && CountPalettes(world) == 2);
    CHECK(Lists(world, AllTypes));
}

// 목록은 팔레트와 놓인 타입을 합친 것이고 놓인 수를 센다. 둘 다 아니면 빠진다. 꺼 둔 것은 남는다.
TEST(FoliageEditor_TypeListFollowsPaletteAndPlants) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    rig.Load();
    FoliageToolTypes& types = rig.session->Types();
    const AssetId grass = bench.type.asset;
    REQUIRE(types.Count() == 1 && types.At(0).placed == 0);
    CHECK(rig.Click(0.0, 0.0));
    rig.Tick();
    CHECK(types.At(0).placed == BrushCount);

    // 팔레트에서 빼도 놓인 것이 있으면 남는다.
    CHECK(ChangePalette(rig.editor, {}, Span<const AssetId>(&grass, 1)));
    rig.Tick();
    CHECK(types.Count() == 1 && types.SetEnabled(grass, false) && !types.HasEnabled());
    CHECK(rig.editor.Undo() && rig.editor.Undo());
    rig.Tick();
    CHECK(types.Count() == 1 && types.At(0).placed == 0 && !types.At(0).isEnabled);
    CHECK(ChangePalette(rig.editor, {}, Span<const AssetId>(&grass, 1)));
    rig.Tick();
    CHECK(types.Count() == 0 && types.TurnedOff().Size() == 1);
    CHECK(rig.editor.Undo());
    rig.Tick();
    CHECK(types.Count() == 1 && !types.At(0).isEnabled && types.SetEnabled(grass, true));
    CHECK(types.TurnedOff().IsEmpty() && !types.SetEnabled(asset_test::FixedId(TreeType), false));
}

} // namespace rocks::test::foliage_palette_tests_file
#endif
