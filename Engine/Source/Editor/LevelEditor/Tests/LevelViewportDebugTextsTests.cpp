#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Viewport/LevelViewportDebugTexts.h"

#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiWorld/DebugTextLayer.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/World.h>

// 레벨 viewport 디버그 글자 시험이다(Docs/Design/RocksStrata 37.19절 STD377): 카메라로 놓은 자리,
// 모니터 배율, 카메라 뒤, 보인 것으로 세는 때, World가 없을 때 지우기.
#if ROCKS_WITH_EDITOR_DATA

namespace level_viewport_debug_texts_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr IntVec2 DebugTextsPixelSize{640, 480};
constexpr float DebugTextsDpiScale = 1.0f;

// 디버그 글자 subsystem이 있는 World다. BeginPlay를 부르지 않는다(편집 World와 같다).
struct DebugTextsWorld {
    DebugTextsWorld() noexcept : types(allocator), modules(types, allocator) {
        const bool registered = RegisterWorldTypes(modules).IsOk();
        subsystems[0] = DebugTextSubsystem::Type();
        WorldDesc desc;
        desc.name = "LevelViewportDebugTexts";
        desc.context = {0x4C564454ull, 1};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        auto shaperMade =
            SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        if (made && shaperMade) {
            world = Move(made.Value());
            shaper = Move(shaperMade.Value());
            ready = registered && world->Initialize().IsOk();
        }
    }

    ~DebugTextsWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    DebugTextSubsystem& Texts() noexcept {
        return *world->GetSubsystem<DebugTextSubsystem>();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    WorldSubsystemType subsystems[1] = {};
    SharedPtr<ui::test::ToolElementsTestShaper> shaper;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

TEST(LevelViewportDebugTexts_FollowTheCamera) {
    DebugTextsWorld scene;
    REQUIRE(scene.ready);
    LevelViewportDebugTexts texts;
    REQUIRE(texts.Initialize(scene.allocator, scene.shaper));
    CHECK(texts.Initialize(scene.allocator, scene.shaper).Error() == ErrorCode::AlreadyExists);

    EditorViewportCamera camera;
    const auto projection = EditorViewportProjection::Make(camera, DebugTextsPixelSize);
    REQUIRE(projection);
    const Vec3d ahead = projection->ViewLocation() + projection->Axes().forward * 500.0 +
                        projection->Axes().right * 40.0 + projection->Axes().up * 30.0;
    const Vec3d behind = projection->ViewLocation() - projection->Axes().forward * 500.0;
    REQUIRE(scene.Texts().Add(ahead, "Ahead", {}));
    REQUIRE(scene.Texts().Add(behind, "Behind", {}));

    // 눈앞의 글자만 투영과 같은 자리에 보인다. 걸어 둔 요청은 놓으면 풀린다.
    CHECK(!texts.IsRequested());
    texts.Request();
    CHECK(texts.IsRequested());
    texts.Show(scene.world.Get(), camera, DebugTextsPixelSize, DebugTextsDpiScale);
    CHECK(!texts.IsRequested());
    REQUIRE(texts.Layer()->Items().Size() == 1);
    const Optional<Vec2d> pixel = projection->WorldToPixel(ahead);
    REQUIRE(pixel);
    // 글자는 온전한 픽셀로 올려 놓는다(DebugTextLayer).
    const Vec2 snapped(math::Ceil(static_cast<float>(pixel->x)),
                       math::Ceil(static_cast<float>(pixel->y)));
    CHECK(static_cast<double>(snapped.x) != pixel->x);
    CHECK(texts.Layer()->Items()[0].position == snapped);

    // 배율이 2면 같은 픽셀이 논리 자리의 절반이다.
    texts.Show(scene.world.Get(), camera, DebugTextsPixelSize, DebugTextsDpiScale * 2.0f);
    REQUIRE(texts.Layer()->Items().Size() == 1);
    CHECK(texts.Layer()->Items()[0].position == snapped / 2.0f);

    // World가 없으면 지운다.
    texts.Show(nullptr, camera, DebugTextsPixelSize, DebugTextsDpiScale);
    CHECK(texts.Layer()->Items().IsEmpty());
}

TEST(LevelViewportDebugTexts_CountsAfterShowing) {
    DebugTextsWorld scene;
    REQUIRE(scene.ready);
    LevelViewportDebugTexts texts;
    REQUIRE(texts.Initialize(scene.allocator, scene.shaper));
    EditorViewportCamera camera;
    REQUIRE(scene.Texts().Add(Vec3d::Zero(), "Text", {}));

    // 보이지 않은 글자는 세지 않는다.
    texts.NoteShown(scene.world.Get());
    REQUIRE(scene.Texts().Texts().Size() == 1);
    CHECK(!scene.Texts().Texts()[0].shown);

    // 크기가 없는 viewport는 보인 것이 아니다.
    texts.Show(scene.world.Get(), camera, IntVec2{0, 0}, DebugTextsDpiScale);
    texts.NoteShown(scene.world.Get());
    CHECK(!scene.Texts().Texts()[0].shown);

    texts.Show(scene.world.Get(), camera, DebugTextsPixelSize, DebugTextsDpiScale);
    CHECK(!scene.Texts().Texts()[0].shown);
    texts.NoteShown(scene.world.Get());
    CHECK(scene.Texts().Texts()[0].shown);

    // 레벨이 바뀌면 지우고, 지운 글자는 세지 않는다.
    REQUIRE(scene.Texts().Add(Vec3d::Zero(), "Next", {}));
    texts.Show(scene.world.Get(), camera, DebugTextsPixelSize, DebugTextsDpiScale);
    texts.Request();
    texts.Clear();
    CHECK(!texts.IsRequested());
    CHECK(texts.Layer()->Items().IsEmpty());
    texts.NoteShown(scene.world.Get());
    REQUIRE(scene.Texts().Texts().Size() == 2);
    CHECK(!scene.Texts().Texts()[1].shown);
}

} // namespace level_viewport_debug_texts_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
