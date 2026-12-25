#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/TextureEditorCommands.h"
#include "../Private/TextureEditorPreferences.h"
#include "../Private/TexturePreviewPanel.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorTexture/TextureEditorIds.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>

// 텍스처 편집기 명령 시험이다(Docs/Design/TextureEditor.ko.md 3장 2·3): 정의와 기본 단축키, 맞춤·
// 채널·배경 명령이 화면 상태와 설정을 바꾸고 체크 표시가 따르는가, 텍스처가 준비되기 전에는 mip
// 명령이 꺼지는가, 화면을 놓거나 화면이 사라지면 모두 꺼지는가.
namespace texture_editor_commands_tests_file {

using namespace rocks;
using editor::TextureEditorPreferences;
using editor::TexturePreviewPanel;
using editor::TextureViewBackground;
using editor::TextureViewFit;
using editor::TextureViewSampling;

namespace {

ui::CommandChords ChordsOf(const ui::CommandSet& set, Guid id) noexcept {
    const ui::CommandInfo* info = set.Find(id);
    return info != nullptr ? info->defaults : ui::CommandChords{};
}

// 렌더 서비스 없는 화면과 그 명령 목록이다(화면은 안내 글만 보인다).
struct CommandsBench {
    CommandsBench() noexcept : bindings(allocator) {
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator, allocator);
        if (!shaper || !made) {
            return;
        }

        set = Move(made.Value());
        auto view = SharedPtr<TexturePreviewPanel>::TryMake(
            allocator, allocator, shaper.Value(),
            editor::TexturePreviewPanelArgs{.texture = {},
                                            .preferences = &preferences,
                                            .channels = editor::TextureViewAllChannels});
        if (!view || !view.Value()->Initialize() || !editor::DefineTextureEditorCommands(*set)) {
            return;
        }

        panel = Move(view.Value());
        auto mapped =
            editor::MakeTextureEditorCommandList(allocator, set, bindings, panel, preferences);
        if (mapped) {
            list = Move(mapped.Value());
        }
    }

    SystemAllocator allocator;
    ui::BindingManager bindings;
    TextureEditorPreferences preferences;
    SharedPtr<ui::CommandSet> set;
    SharedPtr<TexturePreviewPanel> panel;
    SharedPtr<ui::CommandList> list;
};

} // namespace

TEST(TextureEditor_CommandsDefine) {
    SystemAllocator allocator;
    ui::CommandSet set(allocator);
    REQUIRE(editor::DefineTextureEditorCommands(set));
    CHECK(set.Commands().Size() == editor::TextureEditorCommandCount);

    const ui::CommandChords fit = ChordsOf(set, editor::TextureScaleToFitCommand);
    CHECK((fit.primary == ui::KeyChord{.key = input::Key::F}));
    CHECK((fit.secondary == ui::KeyChord{.key = input::Key::Digit0, .control = true}));
    CHECK((ChordsOf(set, editor::TextureActualSizeCommand).primary ==
           ui::KeyChord{.key = input::Key::Digit1, .control = true}));
    CHECK((ChordsOf(set, editor::TextureZoomInCommand).primary ==
           ui::KeyChord{.key = input::Key::Equals, .control = true}));
    CHECK((ChordsOf(set, editor::TextureZoomOutCommand).primary ==
           ui::KeyChord{.key = input::Key::Minus, .control = true}));

    // 다시 정의해도 그대로다(모듈 재시작).
    REQUIRE(editor::DefineTextureEditorCommands(set));
    CHECK(set.Commands().Size() == editor::TextureEditorCommandCount);
}

TEST(TextureEditor_CommandListNeedsPanelAndSet) {
    CommandsBench bench;
    REQUIRE(bench.list);
    CHECK(editor::MakeTextureEditorCommandList(bench.allocator, {}, bench.bindings, bench.panel,
                                               bench.preferences)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(editor::MakeTextureEditorCommandList(bench.allocator, bench.set, bench.bindings, {},
                                               bench.preferences)
              .Error() == ErrorCode::InvalidArgument);
    for (const ui::CommandInfo& info : bench.set->Commands()) {
        CHECK(bench.list->IsMapped(info.id));
    }
}

TEST(TextureEditor_FitCommandsFollowView) {
    CommandsBench bench;
    REQUIRE(bench.list);
    CHECK(bench.panel->Layout().Fit() == TextureViewFit::ScaleToFit);
    CHECK(bench.list->IsChecked(editor::TextureScaleToFitCommand));

    REQUIRE(bench.list->Execute(editor::TextureScaleToFillCommand));
    CHECK(bench.panel->Layout().Fit() == TextureViewFit::ScaleToFill);
    CHECK(bench.list->IsChecked(editor::TextureScaleToFillCommand));
    CHECK(!bench.list->IsChecked(editor::TextureScaleToFitCommand));
    CHECK(bench.preferences.Values().fit == TextureViewFit::ScaleToFill);

    // 100%는 저장한다. 확대·축소는 이 창만 바꾼다 — 다음 편집기의 맞춤이 바뀌지 않는다.
    REQUIRE(bench.list->Execute(editor::TextureActualSizeCommand));
    CHECK(bench.panel->Layout().ZoomStep() == 0);
    CHECK(bench.list->IsChecked(editor::TextureActualSizeCommand));
    CHECK(bench.preferences.Values().fit == TextureViewFit::Custom);
    REQUIRE(bench.list->Execute(editor::TextureScaleToFitCommand));
    CHECK(bench.preferences.Values().fit == TextureViewFit::ScaleToFit);
    REQUIRE(bench.list->Execute(editor::TextureZoomInCommand));
    CHECK(bench.panel->Layout().Fit() == TextureViewFit::Custom);
    CHECK(bench.preferences.Values().fit == TextureViewFit::ScaleToFit);
}

TEST(TextureEditor_ChannelCommandsToggle) {
    CommandsBench bench;
    REQUIRE(bench.list);
    const Guid channels[] = {editor::TextureRedChannelCommand, editor::TextureGreenChannelCommand,
                             editor::TextureBlueChannelCommand, editor::TextureAlphaChannelCommand};
    for (const Guid channel : channels) {
        CHECK(bench.list->IsEnabled(channel));
        CHECK(bench.list->IsChecked(channel));
        REQUIRE(bench.list->Execute(channel));
        CHECK(!bench.list->IsChecked(channel));
        REQUIRE(bench.list->Execute(channel));
        CHECK(bench.list->IsChecked(channel));
    }

    CHECK(!bench.list->IsChecked(editor::TextureDesaturateCommand));
    REQUIRE(bench.list->Execute(editor::TextureDesaturateCommand));
    CHECK(bench.panel->State().desaturate);
    CHECK(bench.list->IsChecked(editor::TextureDesaturateCommand));
}

TEST(TextureEditor_SettingCommandsStore) {
    CommandsBench bench;
    REQUIRE(bench.list);
    CHECK(bench.list->IsChecked(editor::TextureCheckeredBackgroundCommand));
    REQUIRE(bench.list->Execute(editor::TextureSolidBackgroundCommand));
    CHECK(bench.preferences.Values().background == TextureViewBackground::SolidColor);
    CHECK(bench.list->IsChecked(editor::TextureSolidBackgroundCommand));
    CHECK(!bench.list->IsChecked(editor::TextureCheckeredBackgroundCommand));
    REQUIRE(bench.list->Execute(editor::TextureCheckeredFillBackgroundCommand));
    CHECK(bench.preferences.Values().background == TextureViewBackground::CheckeredFill);

    CHECK(bench.list->IsChecked(editor::TextureDrawBorderCommand));
    REQUIRE(bench.list->Execute(editor::TextureDrawBorderCommand));
    CHECK(!bench.preferences.Values().drawBorder);
    CHECK(!bench.list->IsChecked(editor::TextureDrawBorderCommand));

    REQUIRE(bench.list->Execute(editor::TextureNearestSamplingCommand));
    CHECK(bench.preferences.Values().sampling == TextureViewSampling::NearestPoint);
    CHECK(bench.list->IsChecked(editor::TextureNearestSamplingCommand));
    REQUIRE(bench.list->Execute(editor::TextureDefaultSamplingCommand));
    CHECK(bench.preferences.Values().sampling == TextureViewSampling::Default);
}

TEST(TextureEditor_CommandsNeedLivePanel) {
    CommandsBench bench;
    REQUIRE(bench.list);
    // 텍스처를 모르는 동안 mip 명령은 꺼진다.
    CHECK(bench.panel->Status() == editor::TexturePreviewStatus::Unavailable);
    CHECK(bench.panel->Info() == nullptr);
    CHECK(!bench.list->IsEnabled(editor::TextureFixedMipCommand));
    CHECK(!bench.list->IsEnabled(editor::TextureNextMipCommand));
    CHECK(!bench.list->IsEnabled(editor::TexturePreviousMipCommand));
    CHECK(bench.list->IsEnabled(editor::TextureScaleToFitCommand));

    bench.panel->Release();
    for (const ui::CommandInfo& info : bench.set->Commands()) {
        CHECK(!bench.list->IsEnabled(info.id));
    }

    // 목록이 셋을 함께 쥔다 — 바깥이 놓아도 읽을 수 있다.
    bench.panel.Reset();
    bench.set.Reset();
    CHECK(!bench.list->IsEnabled(editor::TextureScaleToFitCommand));
    CHECK(bench.list->Definitions().Commands().Size() == editor::TextureEditorCommandCount);
}

} // namespace texture_editor_commands_tests_file
