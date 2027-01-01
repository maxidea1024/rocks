#include "../Private/AgentChatSelection.h"

#include <Base/Compiler.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorAgent/AgentChatUserSettings.generated.h>
#include <EditorAgent/AgentChatUserSettings.h>
#include <EditorAgent/EditorAgent.module.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 에이전트 목록과 고른 것의 시험이다: 처음부터 있는 것, 사용자가 더한 것, 프로젝트가 정한 것.
namespace agent_chat_selection_tests_file {

using editor::AgentChatSelection;

namespace {

constexpr StringView CustomAgents =
    R"({"AIAgent":{"customAgents":[{"name":"Mine, \"too\"","command":"mine acp"},{"name":"Codex","command":"codex-here"},{"name":"Unfinished"}]}})";

// 파일 없는 설정 문맥이다.
struct SettingsScene {
    SettingsScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {0x41434853, 1}, OptionsOf(names)) {
        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorAgent::RegisterModuleTypes(registration));
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterSettings<editor::AgentChatUserSettings>());
        REQUIRE(config->Sync());
    }

    ~SettingsScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions OptionsOf(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    bool Set(config::ConfigLayer layer, StringView text) noexcept {
        return config->AddLayerText(layer, "test", "Editor", "<test>", text) && config->Sync();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

usize IndexOf(const AgentChatSelection& agents, StringView name) noexcept {
    for (usize index = 0; index < agents.Agents().Size(); ++index) {
        if (agents.Agents()[index].name.View() == name) {
            return index;
        }
    }

    return IndexNone;
}

} // namespace

TEST(AgentChatSelection_ChoosesAgent) {
    SystemAllocator allocator;
    AgentChatSelection agents(allocator);
    CHECK(agents.Chosen().name.View() == "Claude Code");
    CHECK(agents.Chosen().command.IsEmpty());
    CHECK(!agents.Update(nullptr));

    const usize gemini = IndexOf(agents, "Gemini CLI");
    REQUIRE(gemini != IndexNone);
    agents.Choose(gemini);
    CHECK(agents.Update(nullptr));
    CHECK(agents.ChosenIndex() == gemini);
    CHECK(agents.Chosen().command.View() == "gemini --acp");
    CHECK(!agents.Update(nullptr));
}

TEST(AgentChatSelection_ListsUserAgents) {
    SettingsScene scene;
    AgentChatSelection agents(scene.allocator);
    const usize builtIn = agents.Agents().Size();
    REQUIRE(scene.Set(config::ConfigLayer::User, CustomAgents));
    CHECK(!agents.Update(scene.config.Get()));
    // 이름이 같으면 대신하고 덜 적은 것은 건너뛴다.
    CHECK(agents.Agents().Size() == builtIn + 1);
    const usize codex = IndexOf(agents, "Codex");
    REQUIRE(codex != IndexNone);
    CHECK(agents.Agents()[codex].command.View() == "codex-here");

    agents.Choose(IndexOf(agents, "Mine, \"too\""));
    CHECK(agents.Update(scene.config.Get()));
    CHECK(agents.Chosen().command.View() == "mine acp");
    // 다시 띄운 에디터도 같은 것을 고른다.
    AgentChatSelection later(scene.allocator);
    CHECK(later.Update(scene.config.Get()));
    CHECK(later.Chosen().name.View() == "Mine, \"too\"");
}

TEST(AgentChatSelection_TellsHowToSignIn) {
    SystemAllocator allocator;
    const auto shows = [&](StringView name, StringView command, StringView program,
                           StringView expected) noexcept {
        StringBuilder<256> out(allocator);
        AgentChatSelection::WriteSignIn(name, command, program, out);
        return out.View() == expected;
    };
    CHECK(shows("Claude Code", "", "/bin/claude", "/bin/claude auth login"));
    CHECK(shows("Claude Code", "", "", "claude auth login"));
    // 빈칸이 든 경로는 PowerShell에서 &로 부른다.
    CHECK(shows("Claude Code", "", "\"C:/a b/claude.exe\"",
                ROCKS_PLATFORM_WINDOWS ? "& \"C:/a b/claude.exe\" auth login"
                                       : "\"C:/a b/claude.exe\" auth login"));
    // 명령을 바꾼 에이전트와 모르는 에이전트에는 아는 척하지 않는다.
    CHECK(shows("Codex", "codex-here", "codex-here", ""));
    CHECK(shows("Mine", "mine --acp", "mine", ""));
    AgentChatSelection agents(allocator);
    const usize codex = IndexOf(agents, "Codex");
    CHECK(
        shows("Codex", agents.Agents()[codex].command.View(), "npx", "npx -y @openai/codex login"));
}

TEST(AgentChatSelection_IgnoresProjectAgents) {
    SettingsScene scene;
    AgentChatSelection agents(scene.allocator);
    const usize builtIn = agents.Agents().Size();
    REQUIRE(scene.Set(config::ConfigLayer::Project, CustomAgents));
    CHECK(!agents.Update(scene.config.Get()));
    CHECK(agents.Agents().Size() == builtIn);
    CHECK(agents.Agents()[IndexOf(agents, "Codex")].command.View() != "codex-here");
}

} // namespace agent_chat_selection_tests_file
