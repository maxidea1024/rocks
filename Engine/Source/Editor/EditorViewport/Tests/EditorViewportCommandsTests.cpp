#include <Core/Memory/SystemAllocator.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>

// 편집 viewport 명령 셋 시험이다(Docs/Design/RocksStrata 37.12절 3·10): 모든 명령의 정의 순서·
// 기본 단축키(UE FEditorViewportCommands), 다시 정의해도 그대로, 보기 종류·보기 모드 찾기.

using namespace rocks;

namespace editor_viewport_commands_tests_file {

using editor::DefineEditorViewportCommands;
using editor::EditorViewportCommandCount;
using editor::EditorViewportType;

namespace {

ui::KeyChord ChordOf(const ui::CommandSet& set, Guid id) noexcept {
    const ui::CommandInfo* info = set.Find(id);
    return info != nullptr ? info->defaults.primary : ui::KeyChord{};
}

} // namespace

TEST(EditorViewport_CommandsDefine) {
    SystemAllocator allocator;
    ui::CommandSet set(allocator);
    REQUIRE(DefineEditorViewportCommands(set));
    CHECK(set.Commands().Size() == EditorViewportCommandCount);

    // 보기 종류(UE Alt+G·H·J·K, 반대쪽은 Shift).
    CHECK((ChordOf(set, editor::EditorViewportPerspectiveCommand) ==
           ui::KeyChord{.key = input::Key::G, .alt = true}));
    CHECK((ChordOf(set, editor::EditorViewportFrontCommand) ==
           ui::KeyChord{.key = input::Key::H, .alt = true}));
    CHECK((ChordOf(set, editor::EditorViewportBackCommand) ==
           ui::KeyChord{.key = input::Key::H, .shift = true, .alt = true}));
    CHECK((ChordOf(set, editor::EditorViewportTopCommand) ==
           ui::KeyChord{.key = input::Key::J, .alt = true}));
    CHECK((ChordOf(set, editor::EditorViewportBottomCommand) ==
           ui::KeyChord{.key = input::Key::J, .shift = true, .alt = true}));
    CHECK((ChordOf(set, editor::EditorViewportLeftCommand) ==
           ui::KeyChord{.key = input::Key::K, .alt = true}));
    CHECK((ChordOf(set, editor::EditorViewportRightCommand) ==
           ui::KeyChord{.key = input::Key::K, .shift = true, .alt = true}));

    // 보기 모드(UE Alt+2–6, Reflections는 없음).
    CHECK((ChordOf(set, editor::EditorViewportWireframeModeCommand) ==
           ui::KeyChord{.key = input::Key::Digit2, .alt = true}));
    CHECK((ChordOf(set, editor::EditorViewportUnlitModeCommand) ==
           ui::KeyChord{.key = input::Key::Digit3, .alt = true}));
    CHECK((ChordOf(set, editor::EditorViewportLitModeCommand) ==
           ui::KeyChord{.key = input::Key::Digit4, .alt = true}));
    CHECK((ChordOf(set, editor::EditorViewportDetailLightingModeCommand) ==
           ui::KeyChord{.key = input::Key::Digit5, .alt = true}));
    CHECK((ChordOf(set, editor::EditorViewportLightingOnlyModeCommand) ==
           ui::KeyChord{.key = input::Key::Digit6, .alt = true}));
    // 스냅(UE X·Z, 격자 크기 [·], 각도 Shift+[·], Actor Ctrl+Shift+K)이다.
    CHECK((ChordOf(set, editor::EditorViewportCurrentSnapToggleCommand) ==
           ui::KeyChord{.key = input::Key::X}));
    CHECK((ChordOf(set, editor::EditorViewportSurfaceSnappingCommand) ==
           ui::KeyChord{.key = input::Key::Z}));
    CHECK((ChordOf(set, editor::EditorViewportDecrementLocationGridCommand) ==
           ui::KeyChord{.key = input::Key::LeftBracket}));
    CHECK((ChordOf(set, editor::EditorViewportIncrementRotationGridCommand) ==
           ui::KeyChord{.key = input::Key::RightBracket, .shift = true}));
    CHECK((ChordOf(set, editor::EditorViewportActorSnappingCommand) ==
           ui::KeyChord{.key = input::Key::K, .shift = true, .control = true}));
    // 미리보기 토글(UE O·I)이다.
    CHECK((ChordOf(set, editor::EditorViewportToggleFloorCommand) ==
           ui::KeyChord{.key = input::Key::O}));
    CHECK((ChordOf(set, editor::EditorViewportToggleEnvironmentCommand) ==
           ui::KeyChord{.key = input::Key::I}));
    CHECK((ChordOf(set, editor::EditorViewportTogglePostProcessingCommand) ==
           ui::KeyChord{.key = input::Key::P}));
    CHECK((ChordOf(set, editor::EditorViewportNextProfileCommand) ==
           ui::KeyChord{.key = input::Key::Down, .shift = true, .alt = true}));
    CHECK((ChordOf(set, editor::EditorViewportPreviousProfileCommand) ==
           ui::KeyChord{.key = input::Key::Up, .shift = true, .alt = true}));
    REQUIRE(set.Find(editor::EditorViewportReflectionsModeCommand) != nullptr);
    CHECK(ChordOf(set, editor::EditorViewportReflectionsModeCommand) == ui::KeyChord{});

    // Realtime Ctrl+R, Frame Selected F.
    CHECK((ChordOf(set, editor::EditorViewportToggleRealtimeCommand) ==
           ui::KeyChord{.key = input::Key::R, .control = true}));
    CHECK((ChordOf(set, editor::EditorViewportFrameSelectedCommand) ==
           ui::KeyChord{.key = input::Key::F}));
    // Grid는 단축키가 없다(UE show flag 명령).
    CHECK(ChordOf(set, editor::EditorViewportToggleGridCommand) == ui::KeyChord{});
    // 노출 토글도 단축키가 없다(UE ToggleInGameExposure).
    REQUIRE(set.Find(editor::EditorViewportToggleGameExposureCommand) != nullptr);
    CHECK(ChordOf(set, editor::EditorViewportToggleGameExposureCommand) == ui::KeyChord{});

    // 정의 순서는 보기 종류 일곱 → 보기 모드 열하나 → Realtime → Frame Selected → Grid → 기본
    // 보기 → 볼륨 표본 → 가상 텍스처의 물체 → 노출이다.
    CHECK(set.Commands()[0].id == editor::EditorViewportPerspectiveCommand);
    CHECK(set.Commands()[7].id == editor::EditorViewportLitModeCommand);
    CHECK(set.Commands()[13].id == editor::EditorViewportLightmapDensityModeCommand);
    CHECK(set.Commands()[14].id == editor::EditorViewportStationaryLightOverlapModeCommand);
    CHECK(set.Commands()[15].id == editor::EditorViewportLightmapTexelsModeCommand);
    CHECK(set.Commands()[16].id == editor::EditorViewportVirtualTextureResidencyModeCommand);
    CHECK(set.Commands()[17].id == editor::EditorViewportVirtualTexturePagesModeCommand);
    CHECK(set.Commands()[18].id == editor::EditorViewportToggleRealtimeCommand);
    CHECK(set.Commands()[19].id == editor::EditorViewportFrameSelectedCommand);
    CHECK(set.Commands()[20].id == editor::EditorViewportToggleGridCommand);
    CHECK(set.Commands()[21].id == editor::EditorViewportUseDefaultShowFlagsCommand);
    CHECK(set.Commands()[22].id == editor::EditorViewportToggleVolumeLightmapSamplesCommand);
    CHECK(set.Commands()[23].id == editor::EditorViewportToggleVirtualTexturePrimitivesCommand);
    CHECK(set.Commands()[24].id == editor::EditorViewportToggleGameExposureCommand);
    // 볼륨 표본도 show flag라 단축키가 없다.
    CHECK(ChordOf(set, editor::EditorViewportToggleVolumeLightmapSamplesCommand) == ui::KeyChord{});
    CHECK(ChordOf(set, editor::EditorViewportToggleVirtualTexturePrimitivesCommand) ==
          ui::KeyChord{});

    // 다시 정의해도 그대로다(모듈 다시 시작).
    REQUIRE(DefineEditorViewportCommands(set));
    CHECK(set.Commands().Size() == EditorViewportCommandCount);
}

TEST(EditorViewport_CommandsLookup) {
    CHECK(editor::EditorViewportTypeCommandOf(EditorViewportType::Top).id ==
          editor::EditorViewportTopCommand);
    CHECK(editor::EditorViewportTypeCommandOf(EditorViewportType::Perspective).id ==
          editor::EditorViewportPerspectiveCommand);
    CHECK(editor::EditorViewportViewModeCommandOf(render::RenderViewMode::Reflections).id ==
          editor::EditorViewportReflectionsModeCommand);
    CHECK(editor::EditorViewportViewModeCommandOf(render::RenderViewMode::Wireframe).id ==
          editor::EditorViewportWireframeModeCommand);
}

// 구운 조명과 가상 텍스처를 보는 모드는 최적화 무리다(Docs/Design/Ignis 14.19.7절, VirtualTexture
// 9.1.5절) — 레벨 viewport만 잇는다.
TEST(EditorViewport_ViewModeGroups) {
    using editor::EditorViewportViewModeGroup;
    const auto groupOf = [](render::RenderViewMode mode) noexcept {
        return editor::EditorViewportViewModeCommandOf(mode).group;
    };
    CHECK(groupOf(render::RenderViewMode::Lit) == EditorViewportViewModeGroup::Common);
    CHECK(groupOf(render::RenderViewMode::Wireframe) == EditorViewportViewModeGroup::Common);
    CHECK(groupOf(render::RenderViewMode::Reflections) == EditorViewportViewModeGroup::Common);
    CHECK(groupOf(render::RenderViewMode::LightmapDensity) ==
          EditorViewportViewModeGroup::Optimization);
    CHECK(groupOf(render::RenderViewMode::StationaryLightOverlap) ==
          EditorViewportViewModeGroup::Optimization);
    CHECK(groupOf(render::RenderViewMode::LightmapTexels) ==
          EditorViewportViewModeGroup::Optimization);
    CHECK(groupOf(render::RenderViewMode::VirtualTextureResidency) ==
          EditorViewportViewModeGroup::Optimization);
    CHECK(groupOf(render::RenderViewMode::VirtualTexturePages) ==
          EditorViewportViewModeGroup::Optimization);
}

} // namespace editor_viewport_commands_tests_file
