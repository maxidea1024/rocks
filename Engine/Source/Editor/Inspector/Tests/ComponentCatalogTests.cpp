#include <Base/Compiler.h>

// 컴포넌트 더하기 목록과 고르는 화면의 시험이다(Docs/Design/RocksStrata 47.6.1절 6·7 — 창 없이):
// 묶음 차례(Common → Basic Shapes → 범주 이름순)와 묶음 안 순서, 고를 수 없는 타입, 없는 타입은
// 빠짐, 낱말 검색, 화면의 제목 줄·강조 옮기기(제목 건너뛰기·끝에서 멈춤)·검색 뒤 첫 항목 강조·
// 고르기(강조·누르기).
#if ROCKS_WITH_EDITOR_DATA

#include "../Private/ComponentTree/ComponentCatalog.h"
#include "../Private/ComponentTree/ComponentPicker.h"
#include "../Private/ComponentTree/ComponentPickerRow.h"
#include "InspectorTestFixture.h"

#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/ComponentTypes.h>
#include <Input/InputEvent.h>
#include <Localization/TextCollator.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/ListView.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

using namespace rocks;

namespace component_catalog_tests_file {

using editor::ComponentCatalog;
using editor::ComponentCatalogEntry;
using editor::ComponentCatalogRank;
using editor::ComponentPicker;
using editor::ComponentPickerLine;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;

namespace {

constexpr Vec2 PickerTestViewSize{ComponentPicker::Width, ComponentPicker::MaxHeight};
constexpr usize PickerShapeCount = 5;
// "Directional Light"에도 들었다 — 이름순으로 그것이 먼저다.
constexpr char FilterLetters[] = {'r', 'e', 'c', 't'};

// World 타입과, 정하면 메시 컴포넌트(WorldIntegration)가 든 등록부다.
struct CatalogTypes {
    explicit CatalogTypes(bool meshes) noexcept : types(allocator), modules(types, allocator) {
        ready = RegisterWorldTypes(modules).IsOk() &&
                (!meshes || RegisterWorldIntegrationTypes(modules).IsOk());
    }

    ~CatalogTypes() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool ready = false;
};

bool SourceIs(const Text& text, StringView expected) noexcept {
    return text.SourcePattern() == expected;
}

// rank·이름이 같은 첫 항목의 차례다(없으면 IndexNone).
usize FindEntry(Span<const ComponentCatalogEntry> entries, ComponentCatalogRank rank,
                StringView name) noexcept {
    for (usize index = 0; index < entries.Size(); ++index) {
        if (entries[index].rank == rank && SourceIs(entries[index].name, name)) {
            return index;
        }
    }

    return IndexNone;
}

bool EntryMatches(const ComponentCatalogEntry& entry, StringView filter) noexcept {
    auto matched = ComponentCatalog::Matches(entry, filter, TextContextSnapshot::Source());
    CHECK(matched.IsOk());
    return matched && matched.Value();
}

// 고르는 화면과 고른 항목 기록이다.
struct PickerScene {
    explicit PickerScene(CatalogTypes& setup) noexcept : picked(setup.allocator) {
        auto shaper = SharedPtr<InspectorTestShaper>::TryMake(setup.allocator, setup.allocator);
        auto made = shaper ? SharedPtr<ComponentPicker>::TryMake(setup.allocator, setup.allocator,
                                                                 shaper.Value(), ui::Platform{})
                           : Result<SharedPtr<ComponentPicker>>::Failure(shaper.Error());
        PickerScene* self = this;
        if (made &&
            made.Value()->Initialize(
                setup.types, ComponentPicker::PickedHandler::CreateLambda(
                                 [self](const ComponentCatalogEntry& entry) noexcept {
                                     ++self->calls;
                                     CHECK(self->picked.TryAssign(entry.name.SourcePattern()));
                                 }))) {
            picker = made.Value();
        }
    }

    bool HighlightIs(StringView name) const noexcept {
        const ComponentCatalogEntry* entry = picker->Highlighted();
        return entry != nullptr && SourceIs(entry->name, name);
    }

    SharedPtr<ComponentPicker> picker;
    String picked;
    int32 calls = 0;
};

} // namespace

// 레벨 스크립트의 더하기 목록이다: 한 타입의 파생을 모두 빼고 나머지는 순서까지 그대로다.
TEST(ComponentCatalog_ExcludesDerivedTypes) {
    CatalogTypes setup(true);
    REQUIRE(setup.ready);
    Array<ComponentCatalogEntry> all(setup.allocator);
    Array<ComponentCatalogEntry> kept(setup.allocator);
    REQUIRE(ComponentCatalog::Collect(setup.types, all) &&
            ComponentCatalog::Collect(setup.types, kept));
    REQUIRE(ComponentCatalog::Exclude(setup.types, ObjectTypeIdOf<PrimitiveComponent>(), kept));
    CHECK(FindEntry(kept.View(), ComponentCatalogRank::Common, "Static Mesh") == IndexNone);
    CHECK(FindEntry(kept.View(), ComponentCatalogRank::BasicShapes, "Cube") == IndexNone);
    CHECK(FindEntry(kept.View(), ComponentCatalogRank::Common, "Scene") != IndexNone);
    usize at = 0;
    for (const ComponentCatalogEntry& entry : all) {
        auto primitive = setup.types.IsA(entry.type, ObjectTypeIdOf<PrimitiveComponent>());
        REQUIRE(primitive);
        if (primitive.Value()) {
            continue;
        }

        REQUIRE(at < kept.Size());
        CHECK(kept[at].type == entry.type && kept[at].rank == entry.rank);
        ++at;
    }

    CHECK(at == kept.Size() && at < all.Size());

    // 등록되지 않은 기준 타입은 오류이고 목록이 빈다.
    CatalogTypes empty(false);
    REQUIRE(empty.ready);
    REQUIRE(!all.IsEmpty());
    CHECK(!ComponentCatalog::Exclude(empty.types, ObjectTypeIdOf<PrimitiveComponent>(), all));
    CHECK(all.IsEmpty());
}

TEST(ComponentCatalog_OrdersGroupsAndNames) {
    CatalogTypes setup(true);
    REQUIRE(setup.ready);
    Array<ComponentCatalogEntry> entries(setup.allocator);
    REQUIRE(ComponentCatalog::Collect(setup.types, entries));
    REQUIRE(!entries.IsEmpty());

    // Common은 정한 순서이고, 이 등록부에 없는 소리 컴포넌트는 빠진다.
    CHECK(entries[0].rank == ComponentCatalogRank::Common);
    CHECK(SourceIs(entries[0].group, "Common"));
    CHECK(SourceIs(entries[0].name, "Static Mesh"));
    const usize light = FindEntry(entries.View(), ComponentCatalogRank::Common, "Point Light");
    const usize scene = FindEntry(entries.View(), ComponentCatalogRank::Common, "Scene");
    REQUIRE(light != IndexNone && scene != IndexNone);
    CHECK(light < scene);
    CHECK(FindEntry(entries.View(), ComponentCatalogRank::Common, "Audio") == IndexNone);

    // 기본 도형은 메시 컴포넌트 타입이고 메시 경로를 지닌다.
    const usize cube = FindEntry(entries.View(), ComponentCatalogRank::BasicShapes, "Cube");
    REQUIRE(cube != IndexNone);
    CHECK(cube == scene + 1);
    CHECK(entries[cube].type == entries[0].type);
    CHECK(entries[cube].shapePath == StringView("/Engine/BasicShapes/Cube"));
    CHECK(entries[cube].shapeName == StringView("Cube"));

    // 범주는 이름순이고 묶음 안도 이름순이다. Common의 타입은 자기 범주에도 나온다.
    usize shapes = 0;
    for (usize index = 1; index < entries.Size(); ++index) {
        const ComponentCatalogEntry& before = entries[index - 1];
        const ComponentCatalogEntry& entry = entries[index];
        CHECK(static_cast<uint8>(before.rank) <= static_cast<uint8>(entry.rank));
        shapes += entry.rank == ComponentCatalogRank::BasicShapes ? 1u : 0u;
        if (before.rank != ComponentCatalogRank::Category) {
            continue;
        }

        // 시험에는 문맥 공급자가 없어 보이는 글자가 원문이고 순서는 루트다.
        const TextCollator collator = TextCollator::Root();
        const int group = collator.Compare(
            before.group.SourcePattern(), entry.group.SourcePattern(), TextCompareLevel::Identical);
        CHECK(group < 0 || (group == 0 && collator.Compare(before.name.SourcePattern(),
                                                           entry.name.SourcePattern(),
                                                           TextCompareLevel::Identical) <= 0));
    }

    CHECK(shapes == PickerShapeCount);
    const usize inLights = FindEntry(entries.View(), ComponentCatalogRank::Category, "Point Light");
    REQUIRE(inLights != IndexNone);
    CHECK(SourceIs(entries[inLights].group, "Lights"));
    CHECK(entries[inLights].type == ObjectTypeIdOf<PointLightComponent>());

    // 추상이거나 목록에서 숨긴 타입은 없다.
    for (const ComponentCatalogEntry& entry : entries) {
        CHECK(entry.type != ObjectTypeIdOf<Component>());
        auto lease = setup.types.Acquire(entry.type);
        REQUIRE(lease);
        CHECK(editor::IsAddableComponentType(lease.Value()));
    }

    // Component가 아닌 타입이다.
    auto actor = setup.types.Acquire(ObjectTypeIdOf<Actor>());
    REQUIRE(actor);
    CHECK(!editor::IsAddableComponentType(actor.Value()));
}

TEST(ComponentCatalog_LeavesOutMissingTypes) {
    CatalogTypes setup(false);
    REQUIRE(setup.ready);
    Array<ComponentCatalogEntry> entries(setup.allocator);
    REQUIRE(ComponentCatalog::Collect(setup.types, entries));
    REQUIRE(!entries.IsEmpty());
    CHECK(SourceIs(entries[0].name, "Point Light"));
    for (const ComponentCatalogEntry& entry : entries) {
        CHECK(entry.rank != ComponentCatalogRank::BasicShapes);
    }
}

TEST(ComponentCatalog_MatchesEveryWord) {
    CatalogTypes setup(false);
    REQUIRE(setup.ready);
    Array<ComponentCatalogEntry> entries(setup.allocator);
    REQUIRE(ComponentCatalog::Collect(setup.types, entries));
    const usize found = FindEntry(entries.View(), ComponentCatalogRank::Category, "Spot Light");
    REQUIRE(found != IndexNone);
    const ComponentCatalogEntry& spot = entries[found];
    CHECK(EntryMatches(spot, ""));
    CHECK(EntryMatches(spot, "  "));
    CHECK(EntryMatches(spot, "spot"));
    CHECK(EntryMatches(spot, "LIGHT sp"));
    // 묶음 이름에서도 찾는다.
    CHECK(EntryMatches(spot, "lights"));
    CHECK(!EntryMatches(spot, "point"));
    CHECK(!EntryMatches(spot, "spot rect"));
}

TEST(ComponentPicker_MovesHighlightAndPicks) {
    CatalogTypes setup(false);
    REQUIRE(setup.ready);
    PickerScene scene(setup);
    REQUIRE(scene.picker);
    ComponentPicker& picker = *scene.picker;
    const Span<const ComponentPickerLine> lines = picker.Lines();
    REQUIRE(lines.Size() > 2u);
    CHECK(lines.Size() > picker.Entries().Size());
    CHECK(lines[0].heading);
    CHECK(!lines[1].heading);

    // 처음에는 강조가 없어 Enter가 아무것도 고르지 않는다.
    CHECK(picker.Highlighted() == nullptr);
    CHECK(!picker.PickHighlighted());
    CHECK(scene.calls == 0);

    // 아래는 첫 항목(제목은 건넌다)이고 위 끝에서 멈춘다.
    REQUIRE(picker.MoveHighlight(1));
    CHECK(scene.HighlightIs("Point Light"));
    CHECK(!picker.MoveHighlight(-1));
    CHECK(scene.HighlightIs("Point Light"));
    REQUIRE(picker.MoveHighlight(1));
    CHECK(scene.HighlightIs("Scene"));

    // Common의 끝 다음은 다음 묶음의 첫 항목이다. 되돌아오면 앞 묶음의 끝이다.
    REQUIRE(picker.MoveHighlight(1));
    REQUIRE(picker.Highlighted() != nullptr);
    CHECK(picker.Highlighted()->rank == ComponentCatalogRank::Category);
    REQUIRE(picker.MoveHighlight(-1));
    CHECK(scene.HighlightIs("Scene"));
    CHECK(picker.PickHighlighted());
    CHECK(scene.calls == 1);
    CHECK(scene.picked.View() == StringView("Scene"));
}

TEST(ComponentPicker_FiltersAsTyped) {
    CatalogTypes setup(false);
    REQUIRE(setup.ready);
    PickerScene scene(setup);
    REQUIRE(scene.picker);
    ComponentPicker& picker = *scene.picker;
    const usize all = picker.Lines().Size();

    // 맞는 첫 항목이 강조되고, 맞는 것이 없는 묶음은 제목도 없다.
    picker.SetFilter("spot");
    REQUIRE(picker.Lines().Size() == 2u);
    CHECK(picker.Lines()[0].heading);
    CHECK(SourceIs(picker.Entries()[picker.Lines()[0].entry].group, "Lights"));
    CHECK(scene.HighlightIs("Spot Light"));

    picker.SetFilter("no such component");
    CHECK(picker.Lines().IsEmpty());
    CHECK(picker.Highlighted() == nullptr);
    CHECK(!picker.MoveHighlight(1));

    picker.SetFilter("");
    CHECK(picker.Lines().Size() == all);
    CHECK(picker.Highlighted() == nullptr);
}

TEST(ComponentPicker_KeysAndClicks) {
    CatalogTypes setup(false);
    REQUIRE(setup.ready);
    PickerScene scene(setup);
    REQUIRE(scene.picker);
    ComponentPicker& picker = *scene.picker;
    ui::Application app(setup.allocator);
    app.SetRoot(scene.picker);
    const auto place = [&]() noexcept {
        CHECK(app.UpdatePaintCache(ui::Geometry::Root(PickerTestViewSize, {}), 1).IsOk());
    };
    const auto press = [&](input::Key key) noexcept {
        CHECK(app.RouteKey(0, input::InputEvent::KeyDown(key)).IsOk());
        CHECK(app.RouteKey(0, input::InputEvent::KeyUp(key)).IsOk());
        place();
    };
    place();

    // 글자는 검색 상자에 남고 ↓·Enter는 목록의 것이다.
    REQUIRE(app.SetFocus(0, picker));
    for (const char letter : FilterLetters) {
        CHECK(app.RouteKey(0, input::InputEvent::Text(static_cast<uint32>(letter))).IsOk());
    }

    place();
    CHECK(scene.HighlightIs("Directional Light"));
    press(input::Key::Down);
    CHECK(scene.HighlightIs("Rect Light"));
    press(input::Key::Enter);
    CHECK(scene.calls == 1);
    CHECK(scene.picked.View() == StringView("Rect Light"));

    // 제목 줄을 누르면 아무 일도 없고 항목을 누르면 그것이다.
    const ui::Geometry& list = picker.List()->GetGeometry();
    const auto clickLine = [&](float line) noexcept {
        const Vec2 at = list.render.Apply(
            {list.size.x * 0.5f, (line + 0.5f) * editor::ComponentPickerRowHeight});
        CHECK(app.RoutePointer({ui::PointerEventType::Down, at}).IsOk());
        CHECK(app.RoutePointer({ui::PointerEventType::Up, at}).IsOk());
    };
    clickLine(0.0f);
    CHECK(scene.calls == 1);
    clickLine(1.0f);
    CHECK(scene.calls == 2);
    app.Shutdown();
}

} // namespace component_catalog_tests_file

#endif
