// 볼륨의 세부 정보에 있는 단추의 시험이다(Docs/Design/Foliage 13.9절, 13.11절 FL5d).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Details/FoliageVolumeLayout.h"
#include "../Private/Volumes/FoliageSpawnText.h"
#include "../Private/Volumes/FoliageVolumeBlock.h"
#include "FoliageForestTestSupport.h"

#include <Inspector/InspectorTargets.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>

namespace rocks::test::foliage_volume_layout_tests_file {

namespace {

using namespace rocks::test::foliage_forest_support;

// 볼륨의 세부 정보를 연 장면이다.
struct VolumeDetailsScene : ForestScene {
    explicit VolumeDetailsScene(AssetEnv& env) noexcept : ForestScene(env) {
    }

    ~VolumeDetailsScene() {
        if (window) {
            CHECK(window->SetTargets({}));
            CHECK(window->Parent()->RemoveChild(*window));
        }
    }

    bool Start() noexcept {
        if (!ForestScene::Start() || !layout.Register(classLayouts, service)) {
            return false;
        }

        auto made =
            SharedPtr<editor::InspectorView>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!made || !made.Value()->Initialize({.editors = &editors,
                                                .viewId = "FoliageVolumeWindow",
                                                .layouts = &classLayouts,
                                                .notifications = &notifications})) {
            return false;
        }

        window = made.Value();
        return view->Parent()->TryAddChild(window).IsOk();
    }

    bool Open(Span<const ObjectHandle> volumes) noexcept {
        shown.Clear();
        return shown.TryAppend(volumes) &&
               window->SetTargets({.document = &Document(),
                                   .commands = &level.levels->Commands(),
                                   .objects = shown.View()}) &&
               UpdateWindow();
    }

    bool UpdateWindow() noexcept {
        bool isShown = true;
        for (int32 pass = 0; pass < 2; ++pass) {
            Frame();
            window->FlushPending();
            isShown = isShown && Show();
        }

        return isShown;
    }

    ui::ActionButton* Button(StringView text) noexcept {
        return FindPart<ui::ActionButton>(
            window->Grid(),
            [text](const ui::ActionButton& each) noexcept { return each.GetText() == text; });
    }

    bool IsOn(StringView text) noexcept {
        const ui::ActionButton* const button = Button(text);
        return button != nullptr && button->IsEnabled();
    }

    // 꺼진 단추의 툴팁이 까닭 block을 말하는지다.
    bool SaysWhy(StringView text, FoliageVolumeBlock block) noexcept {
        ui::ActionButton* const button = Button(text);
        if (button == nullptr) {
            return false;
        }

        auto tip = button->MakeToolTip();
        return tip && FindPart<ui::TextLabel>(tip.Value().Get(), [&](const ui::TextLabel& label) {
                          return SaysText(FoliageVolumeBlockText(block), label.GetText());
                      }) != nullptr;
    }

    FoliageVolumeLayout layout;
    SharedPtr<editor::InspectorView> window;
    Array<ObjectHandle> shown{FoliageAllocator()};
};

} // namespace

// 단추는 세부 정보의 볼륨에 일하고, 할 수 없으면 꺼져 까닭을 말한다.
TEST(FoliageEditor_VolumeButtonsFollowTheVolumes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    VolumeDetailsScene scene(env);
    REQUIRE(scene.Start());
    CHECK(scene.layout.Register(scene.classLayouts, scene.service).Error() ==
          ErrorCode::AlreadyExists);
    const ObjectHandle volume = scene.AddVolume(0.0, 200.0);
    const ObjectHandle bare = scene.AddVolume(0.0, 200.0, false);
    REQUIRE(scene.Open(Span<const ObjectHandle>(&bare, 1)));
    CHECK(!scene.IsOn("Resimulate") && !scene.IsOn("Clear"));
    CHECK(scene.SaysWhy("Resimulate", FoliageVolumeBlock::NoSpawner));

    const ObjectHandle both[] = {bare, volume};
    REQUIRE(scene.Open(both));
    REQUIRE(scene.IsOn("Resimulate") && !scene.IsOn("Clear"));
    CHECK(scene.SaysWhy("Clear", FoliageVolumeBlock::NoPlants));
    PressKey(*scene.Button("Resimulate"));
    REQUIRE(scene.Forest().IsRunning() && scene.UpdateWindow() && scene.Finish());
    CHECK(scene.CountGrown(volume) > 0);
    REQUIRE(scene.UpdateWindow());
    REQUIRE(scene.IsOn("Resimulate") && scene.IsOn("Clear"));
    PressKey(*scene.Button("Clear"));
    REQUIRE(scene.UpdateWindow());
    CHECK(scene.CountGrown(volume) == 0 && !scene.IsOn("Clear"));

    scene.block = EditorModeBlock::Tryout;
    REQUIRE(scene.UpdateWindow());
    CHECK(!scene.IsOn("Resimulate"));
    CHECK(scene.SaysWhy("Resimulate", FoliageVolumeBlock::LevelLocked));
    scene.block = EditorModeBlock::None;
    REQUIRE(scene.UpdateWindow());
    CHECK(scene.IsOn("Resimulate"));

    // 등록을 놓은 뒤에 남은 단추는 꺼진다.
    scene.layout.Release();
    scene.layout.Release();
    REQUIRE(scene.Show());
    CHECK(!scene.IsOn("Resimulate") && !scene.IsOn("Clear"));
}

} // namespace rocks::test::foliage_volume_layout_tests_file
#endif
