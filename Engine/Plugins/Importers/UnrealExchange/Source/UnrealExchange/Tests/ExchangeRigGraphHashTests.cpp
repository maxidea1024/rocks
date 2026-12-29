#include "../Private/ExchangeRigGraphHash.h"
#include "ExchangeRigGraphTestSupport.h"

// 재임포트가 그래프를 고쳤는지 볼 때 쓰는 해시의 시험이다(Docs/Design/UnrealExchange 27.5절).
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_graph_hash_tests_file {

namespace {

bool Fill(RigGraphScene& scene, StringView value) noexcept {
    scene.text.Event();
    scene.text.LogValue(value);
    return scene.Import();
}

ContentHash HashOf(RigGraphScene& scene) noexcept {
    const auto hash =
        exchange_detail::HashRigGraph(scene.Rig().document, scene.Rig().layout, scene.names);
    CHECK(hash.IsOk());
    return hash ? hash.Value() : ContentHash{};
}

} // namespace

// 이름은 그 철자다. 이름 pool이 먼저 본 다른 철자에는 흔들리지 않는다.
TEST(UnrealExchangeRigGraphHash_SeesTheSpellingOfNames) {
    RigGraphScene scene;
    REQUIRE(scene.ready && Fill(scene, "1"));
    RigGraphScene other;
    REQUIRE(other.ready);
    (void)other.Text("EXECUTE");
    REQUIRE(Fill(other, "1"));
    const ContentHash hash = HashOf(other);
    CHECK(HashOf(scene) == hash);

    nodegraph::Graph& graph = other.Rig().document.graphs[0];
    REQUIRE(!graph.edges.IsEmpty());
    const Name pin = graph.edges[0].toPin;
    graph.edges[0].toPin = other.Text("EXECUTE");
    REQUIRE(graph.edges[0].toPin == pin);
    CHECK(HashOf(other) != hash);
}

TEST(UnrealExchangeRigGraphHash_SeesEveryEdit) {
    RigGraphScene scene;
    REQUIRE(scene.ready && Fill(scene, "1"));
    const ContentHash first = HashOf(scene);
    CHECK(HashOf(scene) == first);
    nodegraph::Graph& graph = scene.Rig().document.graphs[0];
    nodegraph::GraphLayout& layout = scene.Rig().layout.graphs[0];
    REQUIRE(!graph.nodes.IsEmpty() && !graph.edges.IsEmpty() && !layout.nodes.IsEmpty());

    layout.nodes[0].position.x += 1.0f;
    CHECK(HashOf(scene) != first);
    layout.nodes[0].position.x -= 1.0f;
    CHECK(HashOf(scene) == first);

    graph.nodes[0].enableState = nodegraph::NodeEnableState::Disabled;
    CHECK(HashOf(scene) != first);
    graph.nodes[0].enableState = nodegraph::NodeEnableState::Enabled;

    REQUIRE(layout.title.TryAppend("x"));
    CHECK(HashOf(scene) != first);
    layout.title.Clear();
    REQUIRE(layout.comments.TryPushBack(nodegraph::CommentBox(scene.allocator)));
    CHECK(HashOf(scene) != first);
    layout.comments.Clear();
    REQUIRE(layout.bookmarks.TryPushBack(nodegraph::Bookmark{}));
    CHECK(HashOf(scene) != first);
    layout.bookmarks.Clear();

    REQUIRE(graph.edges.TryPopBack());
    CHECK(HashOf(scene) != first);

    // 노드의 값이다.
    RigGraphScene other;
    REQUIRE(other.ready && Fill(other, "2"));
    CHECK(HashOf(other) != first);
}

} // namespace exchange_rig_graph_hash_tests_file
