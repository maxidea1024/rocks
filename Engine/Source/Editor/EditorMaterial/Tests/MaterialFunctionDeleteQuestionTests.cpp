#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/Functions/MaterialFunctionDeleteQuestion.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <GraphView/GraphCanvas.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <TestSupport/Test.h>

// 함수의 입력과 출력을 지우기 전에 묻는 부품의 시험이다(Docs/Design/MaterialEditor 15.6절 "창"
// 6항): 이름 모으기(접은 그래프 안까지), 레이어의 출력, 답에 따른 지우기, 멈춘 뒤.
#if ROCKS_WITH_EDITOR_DATA

namespace material_function_delete_question_tests_file {

using namespace material_graph_tools_test;
using editor::GraphCanvas;
using editor::ListDoomedFunctionPins;
using editor::MaterialFunctionDeleteQuestion;

namespace {

constexpr StringView InputType = rocks::material::MaterialFunctionInputNodeTypeName;
constexpr StringView OutputType = rocks::material::MaterialFunctionOutputNodeTypeName;
constexpr Guid Input = ToolNode(1);
constexpr Guid Output = ToolNode(2);
constexpr Guid Plain = ToolNode(3);
constexpr Guid Folded = ToolNode(4);
constexpr Guid FoldedIn = ToolNode(5);
constexpr Guid FoldedOut = ToolNode(6);
constexpr Guid Inside = ToolNode(7);

// 입력 Height, 출력 Normal, Constant3, 안에 입력 Inner가 있는 접은 노드다.
struct QuestionBench {
    QuestionBench() noexcept : question(tools.nodes.env.allocator) {
        ok = Make();
    }

    ~QuestionBench() {
        question.Stop();
        if (canvas) {
            (void)canvas->SetModel({});
        }
    }

    bool Make() noexcept {
        Allocator& allocator = tools.nodes.env.allocator;
        tools.document.domain = tools.nodes.Intern(rocks::material::MaterialFunctionDomainName);
        if (!tools.ok || !AddPin(0, Input, InputType, "inputName", "Height") ||
            !AddPin(0, Output, OutputType, "outputName", "Normal") ||
            !tools.Add(0, Plain, ColorType) ||
            !tools.AddCollapsed(InnerGraph, Folded, FoldedIn, FoldedOut) ||
            !AddPin(1, Inside, InputType, "inputName", "Inner") || !tools.Open()) {
            return false;
        }

        auto madeShaper =
            SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        if (!madeShaper) {
            return false;
        }

        shaper = SharedPtr<ui::TextShaper>(madeShaper.Value());
        auto made = SharedPtr<GraphCanvas>::TryMake(allocator, allocator, shaper);
        if (!made || !made.Value()->SetModel(tools.model)) {
            return false;
        }

        canvas = Move(made.Value());
        return true;
    }

    bool AddPin(usize graph, Guid id, StringView type, StringView field, StringView name) noexcept {
        NodePropertyWriter writer(
            tools.nodes.env.allocator,
            tools.nodes.catalog.Catalog().Find(tools.nodes.Intern(type))->propertiesSchema());
        auto bytes = writer.WriteText(field, name) && writer.WriteGuid("id", id)
                         ? writer.Finish()
                         : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        return bytes && tools.Add(graph, id, tools.nodes.Intern(type), bytes.Value().View());
    }

    bool Start(bool asksOutputs = true) noexcept {
        question.SetAnswerHook(MaterialFunctionDeleteQuestion::AnswerHook::CreateLambda(
            [this](StringView names) noexcept {
                ++asked;
                CHECK(lastNames.TryAssign(names));
                return accepts;
            }));
        return question
            .Start({.canvas = canvas,
                    .catalog = &tools.nodes.catalog.Catalog(),
                    .asksOutputs = asksOutputs,
                    .shaper = shaper})
            .IsOk();
    }

    bool Delete(Span<const Guid> nodes) noexcept {
        canvas->SetSelection(nodes);
        return canvas->DeleteSelection().IsSuccess();
    }

    bool Lists(Span<const Guid> doomed, bool asksOutputs, StringView expected) noexcept {
        StringBuilder<> names(tools.nodes.env.allocator);
        auto read = tools.model->Read();
        return read &&
               ListDoomedFunctionPins(read.Value().View(), tools.nodes.catalog.Catalog(), doomed,
                                      asksOutputs, tools.nodes.env.allocator, names) &&
               names.View() == expected;
    }

    GraphToolsBench tools;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<GraphCanvas> canvas;
    MaterialFunctionDeleteQuestion question;
    String lastNames{tools.nodes.env.allocator};
    int32 asked = 0;
    bool accepts = false;
    bool ok = false;
};

} // namespace

TEST(MaterialFunctionDeleteQuestion_ListsPins) {
    QuestionBench bench;
    REQUIRE(bench.ok);
    const Guid both[] = {Input, Output, Plain};
    CHECK(bench.Lists(both, true, "Height, Normal"));
    CHECK(bench.Lists(both, false, "Height"));
    // 접은 노드를 지우면 안의 입력도 지워진다.
    const Guid folded[] = {Plain, Folded};
    CHECK(bench.Lists(folded, true, "Inner"));
    const Guid plain[] = {Plain};
    CHECK(bench.Lists(plain, true, ""));
}

TEST(MaterialFunctionDeleteQuestion_DeletesOnlyWhenAccepted) {
    QuestionBench bench;
    REQUIRE(bench.ok && bench.Start());
    CHECK(bench.question
              .Start({.canvas = bench.canvas, .catalog = &bench.tools.nodes.catalog.Catalog()})
              .Error() == ErrorCode::AlreadyExists);
    const Guid input[] = {Input};
    CHECK(bench.Delete(input));
    CHECK(bench.asked == 1 && bench.lastNames.View() == "Height" && bench.tools.Has(Input));
    bench.accepts = true;
    const Guid mixed[] = {Input, Plain};
    CHECK(bench.Delete(mixed));
    CHECK(bench.asked == 2 && !bench.tools.Has(Input) && !bench.tools.Has(Plain));
    CHECK(bench.tools.model->Undo().IsSuccess() && bench.tools.Has(Input));

    // 입력도 출력도 아니면 묻지 않는다.
    const Guid plain[] = {Plain};
    CHECK(bench.Delete(plain));
    CHECK(bench.asked == 2 && !bench.tools.Has(Plain));

    // 멈춘 뒤에는 묻지 않고 지운다.
    bench.question.Stop();
    CHECK(!bench.question.IsAsking());
    CHECK(bench.Delete(input) && bench.asked == 2 && !bench.tools.Has(Input));
}

} // namespace material_function_delete_question_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
