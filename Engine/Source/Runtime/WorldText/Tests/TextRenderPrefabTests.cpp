#include "../../../Developer/PrefabEditor/Tests/PrefabOverrideTestScene.h"
#include "TextRenderBench.h"

#include <Base/InitializerList.h>
#include <Font/EngineFontAssets.h>
#include <Font/Font.generated.h>
#include <WorldText/TextRenderActor.generated.h>
#include <WorldText/TextRenderActor.h>

// prefab에 든 월드 글자의 시험이다(Docs/Design/Font 18.5절 "경계").
namespace text_render_prefab_tests_file {

using namespace rocks;
using namespace rocks::text_render_test;
using prefab_override_test::CollectScene;
using prefab_override_test::ExpectEmpty;

// 크기를 저장 필드에 두지 않으므로, 놓기만 한 글자에는 override가 생기지 않는다.
TEST(TextRenderPrefab_PlacedTextHasNoOverrides) {
    CollectScene scene(0x54585450);
    REQUIRE(scene.ready && RegisterWorldTextTypes(scene.modules));
    const ObjectHandle actor = scene.Author<TextRenderActor>();
    const ObjectHandle text = scene.RootOf(*scene.source, actor);
    REQUIRE(scene.source->With<TextRenderComponent>(text, [&](TextRenderComponent& value) noexcept {
        SoftObjectRef<Font> font(scene.allocator);
        font.asset = asset_test::FixedId(TestFonts::Plain);
        CHECK(value.SetFont(font) && value.SetWorldSize(40.0f));
        value.SetText(Text::FromValue("AB"));
        value.SetTextColor(Color(1, 2, 3, 4));
    }));
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned && scene.target->UpdateEditorFrame(prefab_override_test::FrameSeconds));
    const ObjectHandle placed = scene.RootOf(*scene.target, nodes[0]);
    // 놓은 뒤 크기를 물어도 저장할 값은 그대로다.
    REQUIRE(scene.target->With<TextRenderComponent>(
        placed, [](TextRenderComponent& value) noexcept { (void)value.TextWorldSize(); }));

    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    ExpectEmpty(set, *archetype);
    CHECK(scene.issues.IsEmpty());
}

// 아무것도 고치지 않은 글자는 엔진 글꼴을 쓴다. 글자는 Actor가 선언한 subobject라, 그 기본값의 Soft
// 참조가 있어도 저장되고 놓은 것에 override가 생기지 않는다. 글꼴을 비운 것은 저장한 값이다.
TEST(TextRenderPrefab_DefaultFontIsNotAnOverride) {
    for (const bool cleared : {false, true}) {
        CollectScene scene(0x54585451);
        REQUIRE(scene.ready && RegisterWorldTextTypes(scene.modules));
        const ObjectHandle actor = scene.Author<TextRenderActor>();
        if (cleared) {
            REQUIRE(scene.source->With<TextRenderComponent>(
                scene.RootOf(*scene.source, actor), [&](TextRenderComponent& value) noexcept {
                    CHECK(value.SetFont(SoftObjectRef<Font>(scene.allocator)));
                }));
        }

        const ObjectHandle roots[] = {actor};
        auto archetype = scene.Make(roots);
        REQUIRE(archetype);
        Array<ObjectHandle> nodes(scene.allocator);
        auto spawned = scene.Spawn(archetype, nodes);
        REQUIRE(spawned && scene.target->UpdateEditorFrame(prefab_override_test::FrameSeconds));
        const AssetId expected = cleared ? AssetId{} : EngineTextFontId;
        REQUIRE(scene.target->With<TextRenderComponent>(
            scene.RootOf(*scene.target, nodes[0]), [&](TextRenderComponent& value) noexcept {
                CHECK(value.TextFont().asset == expected);
            }));
        PrefabOverrideSet set(scene.allocator);
        REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
        ExpectEmpty(set, *archetype);
        CHECK(scene.issues.IsEmpty());
    }
}

} // namespace text_render_prefab_tests_file
