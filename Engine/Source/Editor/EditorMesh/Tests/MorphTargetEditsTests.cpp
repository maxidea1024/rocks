#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Morphs/MorphTargetEdits.h"
#include "../Private/Morphs/MorphTargetRenameDialog.h"
#include "MeshEditorExtensionTestSupport.h"
#include "MeshImportFlowTestSupport.h"
#include "MorphTargetTestSupport.h"

#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// morph target 이름 바꾸기·지우기와 이름을 묻는 대화상자의 시험이다(Docs/Design/MeshEditor 17.10절
// MX9f2).
namespace morph_target_edits_tests_file {

using namespace morph_target_test;
using editor::MorphTargetEdits;
using mesh_import_flow_test::RecordingWindow;

namespace {

// 단추 차례다(Rename, Cancel).
constexpr usize RenameButton = 0;
constexpr usize CancelButton = 1;

// 문서에 이은 상태와 편집, 대화상자를 받을 창이다.
struct EditsBench {
    explicit EditsBench(editor::MeshEditorExtensions* extensions = nullptr) noexcept
        : state(SharedPtr<MorphTargetState>::TryMake(Memory(), Memory())),
          window(Memory(), "Morph Targets"), edits(Memory()), app(Memory()), dialogApp(Memory()) {
        Scene& scene = morphs.assets.scene;
        auto made = SharedPtr<CountingModals>::TryMake(Memory(), dialogApp);
        auto from = SharedPtr<ui::Overlay>::TryMake(Memory(), Memory());
        if (!settings.ready || !morphs.ready || !state || !made || !from ||
            !app.SetModalWindowService(made.Value()) ||
            !dialogApp.SetModalWindowService(made.Value()) ||
            !state.Value()->Start({.document = scene.bodyDoc, .mesh = scene.body})) {
            return;
        }

        modals = made.Value();
        root = from.Value();
        app.SetRoot(root);
        ready = edits
                    .Start({.document = scene.bodyDoc,
                            .packages = &scene.assets.session.Packages(),
                            .mesh = scene.body,
                            .state = state.Value(),
                            .window = &window,
                            .shaper = scene.shaper,
                            .extensions = extensions})
                    .IsOk();
        edits.SetOnRenamed(
            MorphTargetEdits::Renamed::CreateLambda([this](Name from, Name to) noexcept {
                renamedFrom = from;
                renamedTo = to;
                ++renames;
            }));
    }

    ~EditsBench() noexcept {
        edits.Release();
        dialogApp.SetRoot({});
        app.SetRoot({});
    }

    Allocator& Memory() noexcept {
        return morphs.assets.scene.allocator;
    }

    MorphTargetState& State() noexcept {
        return *state.Value();
    }

    Name Of(StringView name) noexcept {
        return morphs.Of(name);
    }

    // 목록의 이름을 공백으로 이은 글이다.
    bool Lists(StringView expected) noexcept {
        String text(Memory());
        for (const MorphTargetInfo& info : State().Targets()) {
            if (!text.IsEmpty()) {
                CHECK(text.TryAppend(" "));
            }

            CHECK(State().AppendName(info.entry.name, text));
        }

        return text.View() == expected;
    }

    usize Records() noexcept {
        return morphs.assets.scene.bodyDoc->History().UndoCount();
    }

    ui::CustomDialog* Dialog() noexcept {
        return edits.Dialog() != nullptr ? edits.Dialog()->Dialog() : nullptr;
    }

    ui::EditableTextBox& Box() noexcept {
        return *edits.Dialog()->NameBox();
    }

    // 이름 칸에 text를 친다. 글은 모두 골라져 있다.
    void Type(StringView text) noexcept {
        Box().Editor().SelectAllText();
        for (const char letter : text) {
            CHECK(dialogApp.RouteKey(
                0, input::InputEvent::Text(static_cast<uint32>(static_cast<uint8>(letter)))));
        }
    }

    MorphSettings settings;
    MorphScene morphs;
    Result<SharedPtr<MorphTargetState>> state;
    RecordingWindow window;
    MorphTargetEdits edits;
    ui::Application app;
    ui::Application dialogApp;
    SharedPtr<CountingModals> modals;
    SharedPtr<ui::Element> root;
    Name renamedFrom{};
    Name renamedTo{};
    uint32 renames = 0;
    bool ready = false;
};

} // namespace

// 이름 바꾸기는 모든 LOD를 함께 고치는 실행 취소 하나다. 가중치는 새 이름을 따르고, 실행 취소하면
// Auto다.
TEST(MorphTargetEdits_Renames) {
    EditsBench bench;
    REQUIRE(bench.ready && bench.edits.CanEdit() && bench.Lists("Blink Smile Frown"));
    const Name blink = bench.Of("Blink");
    bench.State().SetWeight(Span<const Name>(&blink, 1), 0.5f);
    const usize records = bench.Records();
    REQUIRE(bench.edits.Rename(blink, "Wink"));
    // 원본의 속성 차례를 따르므로 새 이름의 자리로 간다.
    CHECK(bench.Records() == records + 1u && bench.Lists("Smile Wink Frown") &&
          bench.State().Targets()[1].entry.lods == 0b011u);
    CHECK(bench.renames == 1u && bench.renamedFrom == blink && bench.renamedTo == bench.Of("Wink"));
    CHECK(bench.State().Weight(bench.Of("Wink")) == Optional<float>(0.5f) &&
          !bench.State().Weight(blink).HasValue());

    // 글이 같으면 기록하지 않고, 대소문자만 바꾸면 기록한다.
    REQUIRE(bench.edits.Rename(bench.Of("Wink"), " Wink "));
    CHECK(bench.Records() == records + 1u && bench.renames == 1u);
    REQUIRE(bench.edits.Rename(bench.Of("Wink"), "WINK"));
    CHECK(bench.Records() == records + 2u && bench.Lists("Smile WINK Frown") &&
          bench.State().Weight(bench.Of("Wink")) == Optional<float>(0.5f));

    REQUIRE(bench.morphs.assets.Undo() && bench.morphs.assets.Undo());
    CHECK(bench.Lists("Blink Smile Frown") && !bench.State().Weight(blink).HasValue());
    CHECK(bench.window.notices == 0u);
}

// 쓸 수 없는 이름은 까닭이 있고, 바꾸려 하면 알리고 그대로 둔다.
TEST(MorphTargetEdits_RejectsNames) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const Name smile = bench.Of("Smile");
    CHECK(ShowsAs(bench.edits.NameProblem(smile, " "), "Morph targets must have a name!"));
    CHECK(ShowsAs(bench.edits.NameProblem(smile, "None"), "\"None\" cannot be used as a name."));
    CHECK(ShowsAs(bench.edits.NameProblem(smile, "FROWN"), "Name in use!"));
    CHECK(ShowsAs(bench.edits.NameProblem(smile, "Frown "), "Name in use!"));
    CHECK(ShowsAs(bench.edits.NameProblem(smile, "\u1100\u1161"),
                  "The name is too long or has characters that cannot be saved."));
    CHECK(bench.edits.NameProblem(smile, "SMILE").IsEmpty() &&
          bench.edits.NameProblem(smile, "Position").IsEmpty());
    const usize records = bench.Records();
    CHECK(bench.edits.Rename(smile, "Frown").Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Records() == records && bench.Lists("Blink Smile Frown") && bench.renames == 0u);
    CHECK(bench.window.notices == 1u &&
          bench.window.notice.View() == StringView("The morph targets could not be changed."));
}

// 지우기는 고른 것 모두의 속성을 모든 LOD에서 빼는 실행 취소 하나다.
TEST(MorphTargetEdits_Deletes) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const Name targets[] = {bench.Of("Blink"), bench.Of("Frown")};
    bench.State().SetWeight(targets, 1.0f);
    const usize records = bench.Records();
    REQUIRE(bench.edits.Delete(targets));
    CHECK(bench.Records() == records + 1u && bench.Lists("Smile") &&
          !bench.State().Weight(targets[0]).HasValue());
    REQUIRE(bench.morphs.assets.Undo());
    CHECK(bench.Lists("Blink Smile Frown") && bench.State().Targets()[0].entry.lods == 0b011u);
}

// 고칠 수 없는 메시에서는 꺼지고, 부르면 알린다.
TEST(MorphTargetEdits_ReadOnly) {
    EditsBench bench;
    REQUIRE(bench.ready);
    Scene& scene = bench.morphs.assets.scene;
    EditorPackageSet& packages = scene.assets.session.Packages();
    const auto outermost = packages.Registry().GetOutermost(packages.Access(), scene.body);
    REQUIRE(outermost);
    const EditorPackageInfo* const info = packages.FindByPackage(outermost.Value());
    REQUIRE(info != nullptr);
    CHECK(packages.MarkWriteProtected(info->id));
    const Name smile = bench.Of("Smile");
    CHECK(!bench.edits.CanEdit());
    CHECK(bench.edits.Rename(smile, "Grin").Error() == ErrorCode::PermissionDenied);
    CHECK(bench.edits.Delete(Span<const Name>(&smile, 1)).Error() == ErrorCode::PermissionDenied);
    CHECK(bench.Lists("Blink Smile Frown") && bench.window.notices == 2u);
}

// 대화상자는 지금 이름으로 열리고, 쓸 수 없는 이름이면 Rename이 꺼진다. 고른 것마다 차례로 묻고,
// 취소하면 다음 것으로 간다.
TEST(MorphTargetEdits_AsksForEachName) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const Name targets[] = {bench.Of("Blink"), bench.Of("Smile"), bench.Of("Frown")};
    bench.edits.BeginRename(targets, bench.root);
    REQUIRE(bench.modals->opens == 1u && bench.Dialog() != nullptr);
    CHECK(bench.Box().Editor().GetText() == StringView("Blink") &&
          FindText(bench.dialogApp.GetRoot().Get(), "Current Name:") != nullptr &&
          FindText(bench.dialogApp.GetRoot().Get(), "New Name:") != nullptr &&
          bench.Dialog()->ButtonAt(RenameButton)->IsEnabled());
    // 열려 있는 동안 다시 부르면 아무것도 하지 않는다.
    bench.edits.BeginRename(targets, bench.root);
    CHECK(bench.modals->opens == 1u);

    bench.Type("Smile");
    CHECK(ShowsAs(bench.Box().ErrorText(), "Name in use!") &&
          !bench.Dialog()->ButtonAt(RenameButton)->IsEnabled());
    // 쓸 수 없는 이름의 Enter는 닫지 않는다.
    CHECK(bench.dialogApp.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(bench.modals->opens == 1u && bench.modals->closes == 0u);
    bench.Type("Wink");
    CHECK(!bench.Box().HasError() && bench.Dialog()->ButtonAt(RenameButton)->IsEnabled());
    CHECK(bench.dialogApp.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(bench.Lists("Smile Wink Frown") && bench.modals->closes == 1u);

    REQUIRE(bench.modals->opens == 2u && bench.Dialog() != nullptr);
    CHECK(bench.Box().Editor().GetText() == StringView("Smile"));
    REQUIRE(bench.Dialog()->PressButton(CancelButton));
    REQUIRE(bench.modals->opens == 3u && bench.Dialog() != nullptr);
    CHECK(bench.Box().Editor().GetText() == StringView("Frown"));
    bench.Type("Pout");
    REQUIRE(bench.Dialog()->PressButton(RenameButton));
    CHECK(bench.Lists("Smile Wink Pout") && bench.Dialog() == nullptr &&
          bench.modals->opens == 3u && bench.modals->closes == 3u && bench.renames == 2u);
    // 이름마다 기록 하나다.
    REQUIRE(bench.morphs.assets.Undo());
    CHECK(bench.Lists("Smile Wink Frown"));
}

// 기다리는 동안 없어진 morph는 묻지 않고, 놓으면 열린 대화상자가 답 없이 닫힌다.
TEST(MorphTargetEdits_ReleasesWhileAsking) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const Name targets[] = {bench.Of("Blink"), bench.Of("Smile"), bench.Of("Frown")};
    bench.edits.BeginRename(targets, bench.root);
    REQUIRE(bench.modals->opens == 1u && bench.morphs.Delete("Morph-Smile"));
    bench.modals->PressClose();
    REQUIRE(bench.modals->opens == 2u && bench.Dialog() != nullptr);
    CHECK(bench.Box().Editor().GetText() == StringView("Frown"));
    bench.edits.Release();
    CHECK(bench.modals->closes == 2u && bench.modals->open == 0u && bench.renames == 0u &&
          bench.Lists("Blink Frown"));
    CHECK(!bench.edits.CanEdit());
    bench.edits.BeginRename(targets, bench.root);
    CHECK(bench.modals->opens == 2u);
}

// 메시 도구의 변경을 먼저 적용하지 못하면 지우지 않는다.
TEST(MorphTargetEdits_MeshEditsComeFirst) {
    SystemAllocator allocator;
    mesh_editor_extension_test::MeshEditGate gate(allocator);
    EditsBench bench(&gate.extensions);
    REQUIRE(bench.ready);
    const Name targets[] = {bench.Of("Blink")};
    const usize records = bench.Records();
    CHECK(bench.edits.Delete(targets).Error() == ErrorCode::NotReady);
    CHECK(gate.calls == 1u && bench.Records() == records);
    gate.error = ErrorCode::None;
    CHECK(bench.edits.Delete(targets) && gate.calls == 2u && bench.Records() == records + 1u);
}

} // namespace morph_target_edits_tests_file

#endif
