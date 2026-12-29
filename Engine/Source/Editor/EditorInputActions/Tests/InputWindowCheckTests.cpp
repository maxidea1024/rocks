#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/InputWindowCheck.h"
#include "InputCellScene.h"

#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>

// 입력 에셋 창의 self-test를 창 없이 돌린다(Docs/Design/InputActions 9.10절 IA6c7): 실제 보기를
// 앱에 올리고 포인터와 키를 흘린다. 그림은 셸 self-test가 남긴다.
using namespace rocks;
using namespace rocks::input_cell_test;

namespace input_window_check_tests_file {

namespace {

// 입력 에셋 창의 크기다.
constexpr Vec2 WindowArea{640.0f, 720.0f};
// 셸이 한 번 그릴 때 밀린 배치까지 끝내는 만큼이다.
constexpr uint32 FramesPerDraw = 3;

struct WindowCheckScene : CellScene {
    explicit WindowCheckScene(AssetEnv& testEnv) noexcept
        : CellScene(testEnv), app(testEnv.allocator) {
    }

    ~WindowCheckScene() {
        app.SetRoot({});
    }

    bool Paint() noexcept {
        for (uint32 frame = 0; frame < FramesPerDraw; ++frame) {
            view->FlushPending();
            if (!app.SynthesizePointerMoves() ||
                !app.UpdatePaintCache(ui::Geometry::Root(WindowArea, {}), 1)) {
                return false;
            }
        }

        return true;
    }

    // 지금 보이는 창을 검사한다.
    bool Check(ObjectHandle object, bool isScratch = true) noexcept {
        app.SetRoot(view);
        const editor::InputWindowCheckArgs args{.allocator = &env.allocator,
                                                .assets = &scene.session,
                                                .document = shown,
                                                .commands = &edits,
                                                .object = object,
                                                .layout = layout.Get()};
        editor::PanelSelfCheckContext context;
        context.scratchProject = isScratch;
        context.capture = editor::PanelSelfCheckCapture::CreateLambda([this](StringView) noexcept {
            ++captures;
            return Paint();
        });
        context.drawFrames =
            editor::PanelSelfCheckDrawFrames::CreateLambda([this]() noexcept { return Paint(); });
        return editor::InputWindowCheck(*view, args, context).Run();
    }

    ui::Application app;
    uint32 captures = 0;
};

} // namespace

// 빈 컨텍스트를 채우고 끌고 듣고 지운다. 사용자의 프로젝트면 아무것도 고치지 않는다.
TEST(InputWindowCheck_Context) {
    AssetEnv env;
    WindowCheckScene scene(env);
    REQUIRE(scene.ready && scene.ShowContext());
    scene.layout->ClearMappings(BaseInputMappings);
    const uint64 revision = scene.shown->Revision();
    CHECK(scene.Check(scene.target.context, false));
    CHECK(scene.shown->Revision() == revision && scene.captures == 0);

    CHECK(scene.Check(scene.target.context));
    CHECK(scene.captures == 5 && scene.Bindings().Size() == 3);
}

TEST(InputWindowCheck_ActionAndHaptic) {
    AssetEnv env;
    WindowCheckScene scene(env);
    REQUIRE(scene.ready && scene.Show(AssetId{scene.jump}));
    const ObjectHandle action = scene.ObjectOf(AssetId{scene.jump});
    CHECK(scene.Check(action));
    const auto* edited = scene.Read<input::InputAction>(action);
    CHECK(edited->settings.triggers.Size() == 1 && edited->settings.modifiers.Size() == 1);

    const AssetId effect = scene.Create<input::HapticEffectAsset>("/Game/Rumble");
    // 문서보다 패키지를 먼저 연다.
    const ObjectHandle rumble = scene.ObjectOf(effect);
    REQUIRE(scene.Show(effect));
    CHECK(scene.Check(rumble) && scene.captures == 2);
}

} // namespace input_window_check_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
