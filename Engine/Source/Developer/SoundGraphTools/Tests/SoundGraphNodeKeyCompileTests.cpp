#include "SoundGraphToolsTestEnv.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Platform/Fatal.h>
#include <SoundGraphTools/SoundGraphCompiler.h>
#include <TestSupport/Test.h>

// AU10h4a 노드 키 컴파일 시험이다(Docs/Design/AudioSystem 3.60b절): 편집용 컴파일만 키를 남기고,
// 키는 문서 노드마다 다르며 다른 노드를 더해도 바뀌지 않는다.
using namespace rocks;
namespace sound_graph_node_key_compile_tests_file {

using namespace rocks::soundgraph;
using namespace sound_graph_tools_test_env;

namespace {

SharedPtr<const SoundGraphProgram> CompileKeys(SoundDocument& document, bool keep) noexcept {
    nodegraph::GraphDiagnosticList diagnostics(document.env.allocator);
    if (!nodegraph::CanonicalizeGraphDocument(document.document, nullptr, document.env.names,
                                              document.env.allocator)) {
        return {};
    }

    const SoundGraphCompileInput input{document.document,
                                       document.env.registry,
                                       document.env.catalog,
                                       document.env.names,
                                       {},
                                       SoundTestAssetId,
                                       false,
                                       {},
                                       {},
                                       {},
                                       nullptr,
                                       {},
                                       keep};
    auto compiled = CompileSoundGraph(input, document.env.allocator, diagnostics);
    return compiled ? compiled.Value() : SharedPtr<const SoundGraphProgram>{};
}

Array<uint8> VariableRecord(SoundToolsEnv& env, StringView name) noexcept {
    SoundVariableProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph node key test variable was not assigned");
    }

    return env.Save(properties);
}

// 종류가 type인 첫 노드의 키다(없으면 0).
Guid KeyOf(const SoundGraphProgram& program, StringView type) noexcept {
    for (usize index = 0; index < program.NodeKeys().Size(); ++index) {
        if (program.Nodes()[index].type->id == type) {
            return program.NodeKeys()[index];
        }
    }

    return Guid{};
}

} // namespace

TEST(SoundGraphNodeKeys_OnlyWhenAsked) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(sine, "Audio", output, "Out 0");
    REQUIRE(document.ready);

    const SharedPtr<const SoundGraphProgram> cooked = CompileKeys(document, false);
    REQUIRE(cooked);
    CHECK(cooked->NodeKeys().IsEmpty());

    const SharedPtr<const SoundGraphProgram> first = CompileKeys(document, true);
    const SharedPtr<const SoundGraphProgram> again = CompileKeys(document, true);
    REQUIRE(first && again);
    const Span<const Guid> keys = first->NodeKeys();
    REQUIRE(!keys.IsEmpty() && keys.Size() == first->Nodes().Size());
    for (usize index = 0; index < keys.Size(); ++index) {
        CHECK(keys[index] != Guid{} && keys[index] == again->NodeKeys()[index]);
        for (usize other = 0; other < index; ++other) {
            CHECK(keys[index] != keys[other]);
        }
    }
}

// 중간에 노드를 더해 번호가 밀려도 원래 노드의 키는 그대로다.
TEST(SoundGraphNodeKeys_StableAcrossEdits) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid sine = document.Add("Sound.Oscillator.Sine");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(sine, "Audio", output, "Out 0");
    REQUIRE(document.ready);
    const SharedPtr<const SoundGraphProgram> before = CompileKeys(document, true);
    REQUIRE(before);

    document.Graph(SoundMainGraphId).edges.Clear();
    const Guid gain = document.Add("Sound.Gain");
    document.Connect(sine, "Audio", gain, "In");
    document.Connect(gain, "Out", output, "Out 0");
    REQUIRE(document.ready);
    const SharedPtr<const SoundGraphProgram> after = CompileKeys(document, true);
    REQUIRE(after);
    CHECK(after->Nodes().Size() == before->Nodes().Size() + 1);
    CHECK(KeyOf(*before, "Sound.Oscillator") != Guid{});
    CHECK(KeyOf(*before, "Sound.Oscillator") == KeyOf(*after, "Sound.Oscillator"));
    CHECK(KeyOf(*after, "Sound.Gain") != KeyOf(*after, "Sound.Oscillator"));
}

// 속성을 바꾼 노드는 키가 바뀌고(처음 상태로 시작한다) 다른 노드는 그대로다.
TEST(SoundGraphNodeKeys_PropertiesChangeKey) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const auto compile = [&](float seconds) noexcept {
        SoundDocument document(env);
        SoundDelayProperties properties;
        properties.maxDelayTime = seconds;
        const Guid sine = document.Add("Sound.Oscillator.Sine");
        const Guid delay = document.Add("Sound.Delay", env.Save(properties));
        const Guid output = document.Add("Sound.Output.Mono");
        document.Connect(sine, "Audio", delay, "In");
        document.Connect(delay, "Out", output, "Out 0");
        CHECK(document.ready);
        return CompileKeys(document, true);
    };

    const SharedPtr<const SoundGraphProgram> before = compile(1.0f);
    const SharedPtr<const SoundGraphProgram> after = compile(2.0f);
    REQUIRE(before && after);
    CHECK(KeyOf(*before, "Sound.Delay") != KeyOf(*after, "Sound.Delay"));
    CHECK(KeyOf(*before, "Sound.Oscillator") == KeyOf(*after, "Sound.Oscillator"));
}

// Clip Player의 속성은 런타임 설정이 된다. 속성 Record가 없는 노드는 컴파일하지 않는다.
TEST(SoundGraphNodeKeys_ClipPlayerSyncSetting) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const auto setting = [&](bool stored, bool sync) noexcept {
        SoundDocument document(env);
        SoundClipPlayerProperties properties;
        properties.maintainAudioSync = sync;
        const Guid play = document.Add("Sound.OnPlay");
        const Guid player =
            document.AddRecord(SoundMainGraphId, "Sound.ClipPlayer.Mono",
                               stored ? env.Save(properties) : Array<uint8>(env.allocator));
        const Guid output = document.Add("Sound.Output.Mono");
        document.Connect(play, "On Play", player, "Play");
        document.Connect(player, "Out 0", output, "Out 0");
        CHECK(document.ready);
        const SharedPtr<const SoundGraphProgram> program = CompileKeys(document, true);
        int32 found = -1;
        if (program) {
            for (const SoundGraphNodeRecord& node : program->Nodes()) {
                found =
                    node.type->id == StringView("Sound.ClipPlayer") ? node.settings.ints[1] : found;
            }
        }

        return found;
    };

    CHECK(setting(false, false) == -1);
    CHECK(setting(true, false) == 0);
    CHECK(setting(true, true) == 1);
}

// 변수가 만든 노드의 키는 변수의 것이다: 같은 변수의 Get Delayed를 하나 지워도 그대로고, 이름이
// 다른 변수는 다르다.
TEST(SoundGraphNodeKeys_VariableOwnsDelayedNodes) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const auto compile = [&](uint32 skip, StringView name) noexcept {
        SoundDocument document(env);
        const Guid set = document.Add("Sound.VariableSet.Float", VariableRecord(env, name));
        const Guid one = document.AddInput("Sound.Input.Float", "One", 1.0f);
        document.Connect(one, "Value", set, "Value");
        Guid sum = one;
        for (uint32 index = 0; index < 2; ++index) {
            const Guid delayed =
                document.Add("Sound.VariableGetDelayed.Float", VariableRecord(env, name));
            const Guid add = document.Add("Sound.Add.Float");
            document.Connect(sum, sum == one ? "Value" : "Out", add, "A");
            if (index != skip) {
                document.Connect(delayed, "Value", add, "B");
            }

            sum = add;
        }

        const Guid gain = document.Add("Sound.Gain");
        const Guid output = document.Add("Sound.Output.Mono");
        document.Connect(sum, "Out", gain, "In");
        document.Connect(gain, "Out", output, "Out 0");
        CHECK(document.ready);
        return CompileKeys(document, true);
    };

    const SharedPtr<const SoundGraphProgram> both = compile(2, "acc");
    const SharedPtr<const SoundGraphProgram> second = compile(0, "acc");
    const SharedPtr<const SoundGraphProgram> renamed = compile(2, "other");
    REQUIRE(both && second && renamed);
    for (const StringView type :
         {StringView("Sound.VariableStore"), StringView("Sound.VariableDelayed")}) {
        CHECK(KeyOf(*both, type) != Guid{});
        CHECK(KeyOf(*both, type) == KeyOf(*second, type));
        CHECK(KeyOf(*both, type) != KeyOf(*renamed, type));
    }
}

} // namespace sound_graph_node_key_compile_tests_file
