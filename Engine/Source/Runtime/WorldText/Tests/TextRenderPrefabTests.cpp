#include "../../../Developer/PrefabEditor/Tests/PrefabOverrideTestScene.h"
#include "TextRenderBench.h"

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

} // namespace text_render_prefab_tests_file
