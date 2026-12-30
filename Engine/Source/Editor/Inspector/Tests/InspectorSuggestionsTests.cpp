#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <EditorBackend/Documents/FieldSuggestions.h>
#include <Inspector/InspectorValueEditors.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 문서가 값을 제안하는 글 칸 시험이다(Docs/Design/RocksStrata 29장 ST6d11): 단추가 붙는 행, 목록과
// 고르기, 빈 목록, 읽기 전용.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_suggestions_tests_file {

using editor::FieldSuggestions;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorProbeComponent;

namespace {

constexpr Vec2 SuggestionsView{400, 300};
constexpr StringView FirstWord = "Metal";
constexpr StringView SecondWord = "Surface";
constexpr usize ProbeDepth = 3;

// 글이 아닌 필드까지 모두 제안하겠다고 답하는 제안이다.
struct WordSuggestions final : FieldSuggestions {
    bool Offers(const Guid&) const noexcept override {
        return offers;
    }

    Result<void> List(const Guid&, Array<String>& out) const noexcept override {
        ++lists;
        for (const StringView word : words) {
            String text(out.GetAllocator());
            if (!text.TryAssign(word) || !out.TryPushBack(Move(text))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    Span<const StringView> words;
    bool offers = true;
    mutable uint32 lists = 0;
};

// World 문서와 같은 편집 위에서 값을 제안하는 문서다.
class SuggestingDocument final : public editor::EditDocument {
public:
    SuggestingDocument(Allocator& allocator, editor::WorldDocument& world,
                       const FieldSuggestions& suggestions) noexcept
        : EditDocument(allocator, world.Editing()), world_(world), suggestions_(suggestions) {
    }

    ~SuggestingDocument() override {
        Stop();
    }

    bool Contains(ObjectHandle object) const noexcept override {
        return world_.Contains(object);
    }

    EditScope TargetScope(ObjectHandle object) const noexcept override {
        return world_.TargetScope(object);
    }

    const FieldSuggestions* Suggestions() const noexcept override {
        return &suggestions_;
    }

private:
    editor::WorldDocument& world_;
    const FieldSuggestions& suggestions_;
};

struct SuggestionsBench {
    SuggestionsBench() noexcept
        : editors(fixture.allocator), app(fixture.allocator), source(fixture.allocator) {
        if (!fixture.Start()) {
            return;
        }

        probe = fixture.MakeProbe<InspectorProbeComponent>();
        auto suggesting = UniquePtr<SuggestingDocument>::TryMake(
            fixture.allocator, fixture.allocator, *fixture.document, words);
        if (!suggesting) {
            return;
        }

        document = Move(suggesting.Value());
        isRegistered = document->Start() && fixture.documents.Register(*document);
        auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        auto made = SharedPtr<ui::Overlay>::TryMake(fixture.allocator, fixture.allocator);
        if (!isRegistered || !shaper || !made || !editor::RegisterDefaultValueEditors(editors)) {
            return;
        }

        overlay = made.Value();
        app.SetRoot(overlay);
        source.SetValueEditors(&editors, InspectorUiContext{.shaper = shaper.Value()});
        const ObjectHandle targets[] = {probe};
        ok = !probe.IsNull() &&
             source.SetTargets(
                 {.document = document.Get(), .commands = &fixture.commands, .objects = targets});
    }

    ~SuggestionsBench() {
        (void)source.SetTargets({});
        app.Shutdown();
        if (isRegistered) {
            fixture.documents.Unregister(*document);
        }
    }

    // field 행의 키다.
    uint64 Key(StringView field) noexcept {
        return FindKey(0, field, 0);
    }

    // field의 값 칸을 새로 지어 화면에 놓는다.
    ui::HorizontalStack* Show(StringView field) noexcept {
        auto cell = source.MakeValueElement(Describe(source, Key(field)), fixture.allocator);
        if (!cell || !cell.Value() || !overlay->TryAddChild(cell.Value()) || !Frame()) {
            return nullptr;
        }

        return ui::ElementCast<ui::HorizontalStack>(cell.Value().Get());
    }

    bool Frame() noexcept {
        app.BeginFrame();
        return app.PrepareLayout(ui::Geometry::Root(SuggestionsView, {}), 1).IsOk();
    }

    // anchor를 펼친 메뉴의 index번째 줄이다.
    ui::MenuRow* Row(ui::MenuAnchor& anchor, usize index) noexcept {
        if (!anchor.Open() || !Frame()) {
            return nullptr;
        }

        ui::Element* menu = anchor.MenuContent();
        for (usize at = 0; menu != nullptr && at < menu->ChildCount(); ++at) {
            auto* row = ui::ElementCast<ui::MenuRow>(menu->ChildAt(at));
            if (row != nullptr && index-- == 0) {
                return row;
            }
        }

        return nullptr;
    }

    String Note() noexcept {
        String out(fixture.allocator);
        fixture.WithProbe(probe, [&](InspectorProbeComponent& value) noexcept {
            CHECK(out.TryAssign(value.note.View()));
        });
        return out;
    }

    Fixture fixture;
    WordSuggestions words;
    UniquePtr<SuggestingDocument> document;
    InspectorValueEditors editors;
    ui::Application app;
    SharedPtr<ui::Overlay> overlay;
    InspectorSource source;
    ObjectHandle probe{};
    bool isRegistered = false;
    bool ok = false;

private:
    uint64 FindKey(uint64 parent, StringView field, usize depth) noexcept {
        const uint32 count = parent == 0 ? source.RootCount() : source.ChildCount(parent);
        for (uint32 index = 0; index < count && depth < ProbeDepth; ++index) {
            const uint64 key = parent == 0 ? source.RootKey(index) : source.ChildKey(parent, index);
            const FieldSchema* schema = source.Handle(key).Field();
            if (schema != nullptr &&
                StringView(schema->name.Data(), schema->name.Size()) == field) {
                return key;
            }

            if (const uint64 found = FindKey(key, field, depth + 1); found != 0) {
                return found;
            }
        }

        return 0;
    }
};

} // namespace

// 글과 이름 필드만 제안을 받는다. 제안하지 않는 필드의 칸은 글 칸 하나다.
TEST(InspectorSuggestions_TextFieldsOnly) {
    SuggestionsBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Key("note") != 0 && bench.Key("tag") != 0 && bench.Key("speed") != 0);
    CHECK(bench.source.Handle(bench.Key("note")).OffersSuggestions());
    CHECK(bench.source.Handle(bench.Key("tag")).OffersSuggestions());
    CHECK(!bench.source.Handle(bench.Key("speed")).OffersSuggestions());
    Array<String> listed(bench.fixture.allocator);
    CHECK(bench.source.Handle(bench.Key("speed")).Suggestions(listed).Error() ==
          ErrorCode::Unsupported);

    bench.words.offers = false;
    CHECK(!bench.source.Handle(bench.Key("note")).OffersSuggestions());
    CHECK(bench.Show("note") == nullptr);
    CHECK(bench.words.lists == 0);
}

// 단추가 연 목록에서 고른 값이 undo 하나로 들어가고 글 칸도 따라간다. 목록은 열 때마다 새로
// 읽는다.
TEST(InspectorSuggestions_PicksAValue) {
    SuggestionsBench bench;
    REQUIRE(bench.ok);
    ui::HorizontalStack* cell = bench.Show("note");
    REQUIRE(cell != nullptr && cell->ChildCount() == 2);
    auto* box = ui::ElementCast<ui::EditableTextBox>(cell->ChildAt(0));
    auto* button = ui::ElementCast<ui::MenuAnchor>(cell->ChildAt(1));
    REQUIRE(box != nullptr && button != nullptr);
    CHECK(button->IsEnabled() && button->HasToolTip());

    // 제안할 값이 없으면 쓸 수 없는 줄 하나다.
    const ui::MenuRow* empty = bench.Row(*button, 0);
    REQUIRE(empty != nullptr);
    CHECK(!empty->IsEnabled());
    button->Close();

    const StringView words[] = {FirstWord, SecondWord};
    bench.words.words = words;
    const usize undone = bench.fixture.History().UndoCount();
    const ui::MenuRow* first = bench.Row(*button, 0);
    REQUIRE(first != nullptr);
    CHECK(first->LabelText() == FirstWord);
    button->Close();
    ui::MenuRow* second = bench.Row(*button, 1);
    REQUIRE(second != nullptr);
    CHECK(second->LabelText() == SecondWord);
    second->Invoke();
    CHECK(!button->IsOpen());
    CHECK(bench.words.lists == 3);
    CHECK(bench.Note().View() == SecondWord);
    CHECK(bench.fixture.History().UndoCount() == undone + 1);
    bench.source.SyncCells(nullptr);
    CHECK(box->Editor().GetText() == SecondWord);
}

// 읽기 전용 문서면 단추를 누를 수 없다.
TEST(InspectorSuggestions_ReadOnly) {
    SuggestionsBench bench;
    REQUIRE(bench.ok);
    bench.document->SetReadOnly(true);
    REQUIRE(bench.source.Rebuild());
    ui::HorizontalStack* cell = bench.Show("note");
    REQUIRE(cell != nullptr && cell->ChildCount() == 2);
    CHECK(!cell->ChildAt(1)->IsEnabled());
}

} // namespace inspector_suggestions_tests_file

#endif
