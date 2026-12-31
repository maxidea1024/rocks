#include "TextRenderBench.h"

#include <Base/Compiler.h>
#include <Font/Font.generated.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <World/Level.generated.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/WorldCreationPermit.h>

// 월드 글자의 필드 편집, 되돌리기, 저장이다(Docs/Design/Font 18.3절).
#if ROCKS_WITH_EDITOR_DATA
namespace text_render_component_edit_tests_file {

using namespace rocks;
using namespace rocks::text_render_test;
using namespace component_edit_test_support;

namespace {

// 쓸 때 읽는 PrimitiveComponent의 필드다.
constexpr const char* FieldsWithoutApply[] = {"canCharacterStepUpOn_", "ignoreRadialImpulse_",
                                              "ignoreRadialForce_", "returnMaterialOnMove_",
                                              "traceComplexOnMove_"};

const float Infinity = NumericLimits<float>::Max() * 2.0f;

// 최상위 필드 name의 id다.
Guid FieldOf(TypeRegistry& types, StringView name) noexcept {
    PropertyPathBuffer path;
    auto lease = types.Acquire(ObjectTypeIdOf<TextRenderComponent>());
    const bool found = lease && ParsePropertyPath(lease.Value(), name, path);
    CHECK(found);
    return found ? path.View().steps[0].fieldId : Guid{};
}

bool WriteNumber(TextBench& bench, StringView name, float number) noexcept {
    auto lease = bench.rig.types.Acquire(ObjectTypeIdOf<TextRenderComponent>());
    PropertyPathBuffer path;
    if (!lease || !ParsePropertyPath(lease.Value(), name, path)) {
        return false;
    }

    FieldValue value(bench.rig.allocator);
    value.kind = ValueKind::Float32;
    value.float32 = number;
    World& world = *bench.rig.world;
    return PathWrite(world.Objects(), world.Access(), bench.component, path.View(), value).IsOk();
}

} // namespace

TEST(TextRenderComponentEdit_EveryEditFieldHasASetter) {
    TextBench bench;
    REQUIRE(bench.Begin({.kind = WorldKind::Editor}));
    ComponentEditTarget target;
    target.world = bench.rig.world.Get();
    target.types = &bench.rig.types;
    target.allocator = &bench.rig.allocator;
    target.component = bench.component;
    target.type = GeneratedType<TextRenderComponent>::Id();
    CHECK(BrokenEditFields<TextRenderComponent>(target, FieldsWithoutApply) == 0);
}

// 되돌리기는 setter를 거치지 않는다. 그림과 크기가 되돌린 글을 따른다.
TEST(TextRenderComponentEdit_UndoRedrawsTheText) {
    TextBench bench;
    REQUIRE(bench.Begin({.kind = WorldKind::Editor}) && bench.SetFont(TestFonts::Plain) &&
            bench.Settle());
    World& world = *bench.rig.world;
    const Guid fields[] = {FieldOf(bench.rig.types, "text")};
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), bench.component, fields[0], before));
    REQUIRE(bench.SetText("ABAB") && bench.Frame());
    CHECK(bench.Size().y == 52.0);

    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {bench.component, Span<const Guid>(fields), Span<DetachedValue* const>(boxes)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    REQUIRE(bench.Frame());
    CHECK(bench.Size().y == 26.0);
    REQUIRE(bench.Drawn());
    CHECK(bench.Drawn()->VertexCount() == 8);
}

// 저장 파일의 유한하지 않은 값은 기본값으로 읽는다.
TEST(TextRenderComponentEdit_BadStoredNumbersReadAsDefaults) {
    TextBench bench;
    REQUIRE(bench.Begin({.kind = WorldKind::Editor}) && bench.SetFont(TestFonts::Plain) &&
            bench.Settle());
    const Vec3d size = bench.Size();
    for (const StringView field :
         {StringView("worldSize"), StringView("xScale"), StringView("yScale"),
          StringView("horizontalSpacing"), StringView("verticalSpacing")}) {
        REQUIRE(WriteNumber(bench, field, Infinity) && bench.Frame());
        CHECK(bench.Size() == size && bench.Drawn());
    }
}

// 저장하고 읽은 글자는 값이 모두 같다.
TEST(TextRenderComponentEdit_SaveRoundTrip) {
    TextBench source;
    REQUIRE(source.Begin({.kind = WorldKind::Editor}) && source.SetFont(TestFonts::Tall));
    REQUIRE(source.Do([](TextRenderComponent& text) noexcept {
        text.SetText(Text::FromValue("CAB"));
        text.SetTextColor(Color(1, 2, 3, 4));
        text.SetHorizontalAlignment(TextRenderHorizontalAlignment::Right);
        text.SetVerticalAlignment(TextRenderVerticalAlignment::QuadTop);
        CHECK(text.SetXScale(-2.0f) && text.SetYScale(3.0f) && text.SetWorldSize(50.0f));
        CHECK(text.SetHorizontalSpacing(1.5f) && text.SetVerticalSpacing(-2.5f));
    }));
    World& from = *source.rig.world;
    auto bytes =
        SaveObjectGraph(source.rig.allocator, from.Objects(), from.Access(), source.component);
    REQUIRE(bytes);
    // 저장한 컴포넌트는 Actor 아래에 있으므로 다른 Actor 아래로 읽는다.
    const auto owner = from.SpawnActor<SceneActor>();
    REQUIRE(owner);
    auto permit = from.BeginExternalCreation();
    REQUIRE(permit);
    ObjectGraphLoadOptions load;
    load.worldOnlyCreationKey = permit.Value().CreationKey();
    load.baseOuter = owner.Value();
    auto root = LoadObjectGraph(source.rig.allocator, from.Objects(), source.rig.types,
                                from.Access(), bytes.Value().View(), load);
    REQUIRE(root);
    {
        auto borrowed =
            from.Objects().Resolve<TextRenderComponent>(from.Access(), root.Value().Handle());
        REQUIRE(borrowed);
        auto text = borrowed.Value().Get();
        REQUIRE(text);
        const TextRenderComponent& loaded = *text.Value();
        CHECK(loaded.GetText().IsIdentical(Text::FromValue("CAB")));
        CHECK(loaded.TextFont().asset == asset_test::FixedId(TestFonts::Tall));
        CHECK(loaded.TextColor() == Color(1, 2, 3, 4));
        CHECK(loaded.HorizontalAlignment() == TextRenderHorizontalAlignment::Right &&
              loaded.VerticalAlignment() == TextRenderVerticalAlignment::QuadTop);
        CHECK(loaded.XScale() == -2.0f && loaded.YScale() == 3.0f && loaded.WorldSize() == 50.0f);
        CHECK(loaded.HorizontalSpacing() == 1.5f && loaded.VerticalSpacing() == -2.5f);
    }

    root.Value().Reset();
    permit.Value().Release();
}

} // namespace text_render_component_edit_tests_file
#endif
