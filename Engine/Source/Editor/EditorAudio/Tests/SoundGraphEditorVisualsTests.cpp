#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/SoundGraphEditorVisuals.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphVisualRegistry.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <TestSupport/Test.h>

// SoundGraph 그래프 색 시험이다(Docs/Design/AudioSystem 3.60a.4절): 값 타입마다 핀 색이 있고 배열은
// 원소 색이다. 문서 노드 종류마다 역할의 제목색이 테이블에 있다.
namespace sound_graph_editor_visuals_tests_file {

using namespace rocks;
using soundgraph::SoundDocumentRole;
using soundgraph::SoundPinType;

TEST(EditorAudio_SoundGraphColors) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    soundgraph::SoundGraphNodeRegistry nodes(allocator, names);
    REQUIRE(nodes.Initialize());
    auto made = editor::MakeSoundGraphEditorVisuals(allocator, nodes);
    REQUIRE(made);
    const editor::GraphVisualRegistry& visuals = *made.Value();
    const Name domain = nodes.Catalog().Domain();

    CHECK(editor::SoundGraphPinColor(SoundPinType::Audio) == LinearColor(1.0f, 0.3f, 1.0f, 1.0f));
    CHECK(editor::SoundGraphPinColor(SoundPinType::Trigger) == LinearColor(1.0f, 1.0f, 1.0f, 1.0f));
    CHECK(editor::SoundGraphPinColor(SoundPinType::Bool) == LinearColor(0.3f, 0.0f, 0.0f, 1.0f));
    for (uint32 index = 0; index < soundgraph::SoundPinTypeCount; ++index) {
        const auto type = static_cast<SoundPinType>(index);
        const LinearColor color = editor::SoundGraphPinColor(type);
        CHECK(color != editor::GraphDefaultPinColor);
        CHECK(color == editor::SoundGraphPinColor(soundgraph::SoundArrayElementType(type)));
        const auto pin = static_cast<nodegraph::PinTypeId>(index);
        CHECK(visuals.PinColor(domain, nodegraph::PinKind::Data, pin) == color);
        CHECK(visuals.WireColor(domain, nodegraph::PinKind::Data, pin, pin) == color);
    }

    // 배열이 아닌 타입끼리는 색이 다르다. WaveTable과 bank만 같다.
    for (uint32 left = 0; left < soundgraph::SoundPinTypeCount; ++left) {
        for (uint32 right = left + 1; right < soundgraph::SoundPinTypeCount; ++right) {
            const auto a = static_cast<SoundPinType>(left);
            const auto b = static_cast<SoundPinType>(right);
            if (soundgraph::IsSoundArrayType(a) || soundgraph::IsSoundArrayType(b) ||
                (a == SoundPinType::WaveTable && b == SoundPinType::WaveTableBank)) {
                continue;
            }

            CHECK(editor::SoundGraphPinColor(a) != editor::SoundGraphPinColor(b));
        }
    }

    const LinearColor plain = editor::SoundGraphTitleColor(SoundDocumentRole::Runtime);
    const LinearColor input = editor::SoundGraphTitleColor(SoundDocumentRole::Input);
    const LinearColor output = editor::SoundGraphTitleColor(SoundDocumentRole::Output);
    const LinearColor variable = editor::SoundGraphTitleColor(SoundDocumentRole::VariableGet);
    const LinearColor patch = editor::SoundGraphTitleColor(SoundDocumentRole::Patch);
    CHECK(plain != input && plain != output && plain != variable && plain != patch);
    CHECK(input != output && input != variable && input != patch);
    CHECK(output != variable && output != patch && variable != patch);
    CHECK(editor::SoundGraphTitleColor(SoundDocumentRole::OnPlay) == input);
    CHECK(editor::SoundGraphTitleColor(SoundDocumentRole::StartTime) == input);
    CHECK(editor::SoundGraphTitleColor(SoundDocumentRole::InputFormat) == input);
    CHECK(editor::SoundGraphTitleColor(SoundDocumentRole::ValueOutput) == output);
    CHECK(editor::SoundGraphTitleColor(SoundDocumentRole::VariableSet) == variable);
    CHECK(editor::SoundGraphTitleColor(SoundDocumentRole::VariableGetDelayed) == variable);
    CHECK(editor::SoundGraphTitleColor(SoundDocumentRole::Constant) == plain);
    for (const soundgraph::SoundDocumentNodeType& type : soundgraph::SoundDocumentNodeTypes()) {
        auto name = names.TryFind(type.type);
        REQUIRE(name);
        CHECK(visuals.NodeTitleColor(domain, name.Value()) ==
              editor::SoundGraphTitleColor(type.role));
    }
}

} // namespace sound_graph_editor_visuals_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
