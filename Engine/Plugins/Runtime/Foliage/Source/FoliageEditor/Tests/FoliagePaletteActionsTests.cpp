// 팔레트의 줄에 하는 일의 시험이다(Docs/Design/Foliage 11.9절, 11.14절 FL3a5): 더하기, 빼기,
// 바꾸기, 타입으로 고르기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageToolTestSupport.h"

#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/Primitives/TriggerBox.h>

namespace rocks::test::foliage_palette_actions_tests_file {

namespace {

using namespace rocks::test::foliage_tools_support;

using TypeRef = SoftObjectRef<FoliageType>;

// 클래스를 고르지 않은 타입, 메시만 그리는 타입, 상자를 놓는 타입이다.
constexpr uint64 EmptyActorType = 0x7fa0;
constexpr uint64 MeshOnlyActorType = 0x7fa1;
constexpr uint64 BoxActorType = 0x7fa2;

TypeRef RefOf(uint64 id) noexcept {
    TypeRef type(FoliageAllocator());
    CHECK(type.TryAssign(asset_test::FixedId(id), StringView()));
    return type;
}

Span<const TypeRef> Only(const TypeRef& type) noexcept {
    return Span<const TypeRef>(&type, 1);
}

Span<const AssetId> Only(const AssetId& type) noexcept {
    return Span<const AssetId>(&type, 1);
}

// 풀이 놓인 도구다.
struct PaletteBench {
    PaletteBench() noexcept
        : ground(bench.surface.AddPlate(0.0)), rig(bench), grass(asset_test::FixedId(GrassType)),
          tree(asset_test::FixedId(TreeType)) {
        rig.types.Add(TreeType, [](FoliageTypeStaticMesh&) noexcept {});
        rig.Load();
        REQUIRE(rig.editor.Paint(*bench.grass, 0.0, 0.0) == BrushCount);
        rig.Load();
        REQUIRE(Placed(grass) == BrushCount && rig.editor.History().Reset());
    }

    FoliageToolTypes& Types() noexcept {
        return rig.session->Types();
    }

    FoliagePaletteActions& Palette() noexcept {
        return rig.session->Palette();
    }

    // 목록에 없으면 가장 큰 값이다.
    usize Placed(const AssetId& type) noexcept {
        const FoliageToolType* const entry = Types().Find(type);
        return entry != nullptr ? entry->placed : NumericLimits<usize>::Max();
    }

    bool Lists(const AssetId& type) noexcept {
        return Types().Find(type) != nullptr;
    }

    StrokeBench bench;
    ObjectHandle ground;
    ToolRig rig;
    AssetId grass;
    AssetId tree;
};

} // namespace

// 더하면 바로 목록에 켜져 있다. 다른 레벨에서 꺼 둔 타입도 켠다. 이미 있으면 기록이 없다.
TEST(FoliageEditor_PaletteAddsAndEnables) {
    PaletteBench at;
    const TypeRef tree = RefOf(TreeType);
    CHECK(at.Types().SetTurnedOff(Only(at.tree)));
    CHECK(at.Palette().Add(Only(tree)) && at.rig.editor.History().UndoCount() == 1);
    REQUIRE(at.Lists(at.tree));
    CHECK(at.Types().Find(at.tree)->isEnabled && at.Types().TurnedOff().IsEmpty());
    CHECK(at.Palette().Add(Only(tree)) && at.rig.editor.History().UndoCount() == 1);
    at.rig.Load();
    CHECK(at.Types().Find(at.tree)->paint.HasValue());

    CHECK(at.rig.editor.Undo());
    at.rig.Tick();
    CHECK(!at.Lists(at.tree) && at.Lists(at.grass));
}

// 빼면 놓인 것도 지운다. 되돌리기 하나로 둘 다 돌아온다.
TEST(FoliageEditor_PaletteRemovesPlantsToo) {
    PaletteBench at;
    at.Palette().Remove(Only(at.grass));
    at.rig.Tick();
    CHECK(!at.Lists(at.grass) && at.rig.Count() == 0);
    REQUIRE(at.rig.editor.History().UndoCount() == 1 && at.rig.editor.Undo());
    at.rig.Tick();
    CHECK(at.Placed(at.grass) == BrushCount && at.rig.Count() == BrushCount);

    // 팔레트에 없는 타입은 기록을 남기지 않는다.
    at.Palette().Remove(Only(at.tree));
    CHECK(at.rig.editor.History().UndoCount() == 0 && at.rig.notices.IsEmpty());
}

// 새 타입의 값을 읽은 뒤에 바꾼다. 켜고 끈 것도 옮긴다. 되돌리기 하나다.
TEST(FoliageEditor_PaletteReplacesATypeWhenReady) {
    PaletteBench at;
    CHECK(at.Types().SetEnabled(at.grass, false));
    at.Palette().Replace(Only(at.grass), RefOf(TreeType));
    CHECK(at.rig.session->NeedsTick() && at.rig.editor.History().UndoCount() == 0);
    at.rig.Load();
    at.rig.Tick();
    CHECK(!at.Palette().NeedsTick() && at.rig.editor.History().UndoCount() == 1);
    CHECK(!at.Lists(at.grass) && at.Placed(at.tree) == BrushCount);
    CHECK(!at.Types().Find(at.tree)->isEnabled);

    REQUIRE(at.rig.editor.Undo());
    at.rig.Tick();
    CHECK(at.Placed(at.grass) == BrushCount && !at.Lists(at.tree));

    // 자기 자신으로 바꾸기는 할 일이 없다.
    at.Palette().Replace(Only(at.grass), at.Types().Find(at.grass)->type);
    CHECK(!at.Palette().NeedsTick());
}

// 읽을 수 없는 타입으로는 바꾸지 않고 알린다. 기다리는 동안 버리면 목록에서 빠진다.
TEST(FoliageEditor_PaletteKeepsPlantsOfABrokenReplacement) {
    PaletteBench at;
    at.Palette().Replace(Only(at.grass), RefOf(MissingType));
    at.rig.Load();
    at.rig.Tick();
    CHECK(at.rig.Heard(FoliageEditNoticeKind::TypesBroken) == 1);
    CHECK(!at.Palette().NeedsTick() && !at.Lists(asset_test::FixedId(MissingType)));
    CHECK(at.Placed(at.grass) == BrushCount && at.rig.editor.History().UndoCount() == 0);

    at.Palette().Replace(Only(at.grass), RefOf(TreeType));
    CHECK(at.Lists(at.tree));
    at.rig.session->Suspend();
    CHECK(!at.Palette().NeedsTick() && !at.Lists(at.tree));
}

// 읽기 전용 레벨에서는 아무것도 바꾸지 않고 까닭을 알린다.
TEST(FoliageEditor_PaletteRefusesALockedLevel) {
    PaletteBench at;
    at.rig.canEditLevel = false;
    CHECK(!at.Palette().Add(Only(RefOf(TreeType))));
    at.Palette().Remove(Only(at.grass));
    at.Palette().Replace(Only(at.grass), RefOf(TreeType));
    CHECK(at.rig.Heard(FoliageEditNoticeKind::LevelLocked) == 3 && !at.Palette().NeedsTick());
    at.rig.Tick();
    CHECK(at.Placed(at.grass) == BrushCount && !at.Lists(at.tree));
    CHECK(at.rig.editor.History().UndoCount() == 0);
}

// 타입으로 고르고 뺀다. 고른 것의 타입을 안다. 타입을 정해 찾은 틀린 것은 고른 것에 더한다.
TEST(FoliageEditor_PaletteSelectsByType) {
    PaletteBench at;
    FoliageToolSession& session = *at.rig.session;
    at.Palette().SelectInstances(Only(at.tree), true);
    CHECK(session.Selection().IsEmpty());
    at.Palette().SelectInstances(Only(at.grass), true);
    CHECK(session.Selection().Count() == BrushCount);
    Array<AssetId> types(FoliageAllocator());
    CHECK(at.Palette().AppendSelectedTypes(types) && at.Palette().AppendSelectedTypes(types));
    CHECK(types.Size() == 1 && types[0] == at.grass);
    at.Palette().SelectInstances(Only(at.grass), false);
    CHECK(session.Selection().IsEmpty());

    // 바닥을 지우면 모두 틀린 것이다.
    const Array<FoliageInstanceKey> keys = AllKeys(at.bench);
    session.Actions().Pick(keys[0], false);
    REQUIRE(at.rig.Current().DestroyComponent(at.ground) && at.bench.surface.rig.Tick());
    session.Actions().FindInvalid(Only(at.tree));
    at.rig.Load();
    CHECK(session.Selection().Count() == 1);
    CHECK(at.rig.Heard(FoliageEditNoticeKind::NoInvalid) == 1);
    session.Actions().FindInvalid(Only(at.grass));
    at.rig.Load();
    CHECK(session.Selection().Count() == BrushCount);
}

// 여럿을 골랐을 때 Actor를 넣을 수 없는 타입은 지나가고 나머지를 한다.
TEST(FoliageEditor_PaletteIncludesPastUnfinishedTypes) {
    PaletteBench at;
    at.rig.types.Add<FoliageTypeActor>(EmptyActorType, [](FoliageTypeActor&) noexcept {});
    at.rig.types.Add<FoliageTypeActor>(MeshOnlyActorType, [](FoliageTypeActor& type) noexcept {
        type.actorClass = ClassRef<Actor>::Of<TriggerBox>();
        type.staticMeshOnly = true;
    });
    at.rig.types.Add<FoliageTypeActor>(BoxActorType, [](FoliageTypeActor& type) noexcept {
        type.actorClass = ClassRef<Actor>::Of<TriggerBox>();
    });
    const TypeRef added[] = {RefOf(EmptyActorType), RefOf(MeshOnlyActorType), RefOf(BoxActorType)};
    REQUIRE(at.Palette().Add(added) && at.rig.Current().SpawnActor<TriggerBox>({}));
    at.rig.Load();
    REQUIRE(at.rig.editor.History().Reset());

    const AssetId types[] = {added[0].asset, added[1].asset, added[2].asset};
    at.Palette().IncludeActors(types);
    at.Palette().UpdateActors(types);
    at.rig.Tick();
    CHECK(at.rig.editor.History().UndoCount() == 1 && at.rig.notices.IsEmpty());
    CHECK(at.Placed(types[2]) == 1 && at.Placed(types[0]) == 0 && at.Placed(types[1]) == 0);
}

} // namespace rocks::test::foliage_palette_actions_tests_file
#endif
