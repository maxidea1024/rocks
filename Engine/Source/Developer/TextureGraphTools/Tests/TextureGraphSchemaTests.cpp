#include "TextureGraphToolsTestEnv.h"

#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphNodeTitle.h>

// 텍스처 그래프 schema 시험이다(Docs/Design/TextureGraph.ko.md 4장): 등록, 연결 판정, 핀 값의
// 저장과 거부, 제목.
namespace texture_graph_schema_tests_file {

using namespace texture_graph_tools_test_env;

namespace {

nodegraph::ConnectAction ConnectActionOf(TextureDocument& document, Guid from, Guid to,
                                         StringView toPin) noexcept {
    TextureToolsEnv& env = document.env;
    const nodegraph::GraphReadView view(document.document, env.nodes.Registry());
    nodegraph::PinList fromPins(env.allocator);
    nodegraph::PinList toPins(env.allocator);
    CHECK(view.CollectPins(document.Main(), document.Node(from), fromPins));
    CHECK(view.CollectPins(document.Main(), document.Node(to), toPins));
    nodegraph::ConnectQuery query;
    query.graph = &document.Main();
    query.from = {from, env.Intern("Output")};
    query.to = {to, env.Intern(toPin)};
    query.fromPin = fromPins.Find(query.from.pin);
    query.toPin = toPins.Find(query.to.pin);
    return env.nodes.Registry()
        .FindSchema(env.nodes.Catalog().Domain())
        ->CanConnect(view, query)
        .action;
}

} // namespace

TEST(TextureGraphCatalog_RegistersEveryNodeType) {
    TextureToolsEnv env;
    CHECK(env.ready);
    for (const TextureNodeType& type : TextureNodeTypes()) {
        CHECK(env.nodes.Catalog().Find(env.Intern(type.type)) == &type);
    }

    CHECK(env.nodes.Catalog().Find(env.Intern("Graph.Reroute")) == nullptr);
    CHECK(env.nodes.Catalog().OutputType() == env.Intern("Texture.Output"));
}

TEST(TextureGraphSchema_ImagesAcceptSingleValuesAndSettingsAcceptNothing) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid number = document.Add("Texture.Float");
    const Guid color = document.Add("Texture.Color");
    const Guid noise = document.Add("Texture.Noise");
    const Guid blur = document.Add("Texture.Blur");
    CHECK(ConnectActionOf(document, noise, blur, "Image") == nodegraph::ConnectAction::Make);
    CHECK(ConnectActionOf(document, number, blur, "Image") == nodegraph::ConnectAction::Make);
    CHECK(ConnectActionOf(document, color, blur, "Image") == nodegraph::ConnectAction::Make);
    CHECK(ConnectActionOf(document, number, blur, "Radius") == nodegraph::ConnectAction::Make);
    CHECK(ConnectActionOf(document, noise, blur, "Radius") == nodegraph::ConnectAction::Deny);
    CHECK(ConnectActionOf(document, number, noise, "Seed") == nodegraph::ConnectAction::Deny);

    // 순환은 형식이 맞아도 거부한다.
    const Guid invert = document.Add("Texture.Invert");
    document.Connect(blur, "Output", invert, "Image");
    CHECK(ConnectActionOf(document, invert, blur, "Image") == nodegraph::ConnectAction::Deny);
}

TEST(TextureGraphSchema_PinValuesKeepTheirRangeAndChoices) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid noise = document.Add("Texture.Noise");
    CHECK(document.SetInteger(noise, "Scale", 16));
    CHECK(!document.SetInteger(noise, "Octaves", 0));
    CHECK(!document.SetInteger(noise, "Kind", 99));
    const nodegraph::GraphSchema& schema =
        *env.nodes.Registry().FindSchema(env.nodes.Catalog().Domain());
    CHECK(!schema.PinValueRejectMessage(document.reject.reasonCode).IsEmpty());
    CHECK(document.SetInteger(noise, "Kind", 2));
    CHECK(!document.SetFloat(noise, "Persistence", 1.5f));
    CHECK(document.SetFloat(noise, "Persistence", 0.25f));
}

TEST(TextureGraphSchema_OutputNodesShowTheirName) {
    TextureToolsEnv env;
    TextureDocument document(env);
    const Guid output = document.Add("Texture.Output");
    const nodegraph::GraphReadView view(document.document, env.nodes.Registry());
    nodegraph::GraphNodeTitle title(env.allocator);
    CHECK(nodegraph::ReadGraphNodeTitle(view, document.Node(output), env.allocator, title));
    CHECK(title.name.View() == StringView("Output"));
    CHECK(document.SetText(output, "Name", "BaseColor"));
    CHECK(nodegraph::ReadGraphNodeTitle(view, document.Node(output), env.allocator, title));
    CHECK(title.name.View() == StringView("BaseColor"));
}

} // namespace texture_graph_schema_tests_file
