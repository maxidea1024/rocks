#pragma once

#include <Config/ConfigContext.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <TestSupport/Test.h>
#include <World/CheatSystem.h>
#include <World/World.h>
#include <WorldTestFixtures/CheatFixture.h>
#include <stdio.h>
#include <string.h>

// 치트 집합·객체 콘솔 시험이 함께 쓰는 도우미다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md
// 24.7절 — CheatSystemTests·ObjectConsoleTests).
namespace rocks::test::cheat_test_support {

// WorldTestFixtures 모듈 타입을 modules에 등록한다(생성 헤더는 CheatTestSupport.cpp만 본다).
// 오류: 이미 등록됨·할당 실패 등 등록 오류 그대로다.
Result<void> RegisterCheatFixtureTypes(ModuleRegistration& modules) noexcept;

using rocks::config::ConfigContext;
using rocks::config::ConsoleLineResult;

constexpr double TickSeconds = 1.0 / 60.0;
// 시험 World의 문맥 번호다(World마다 다르다).
constexpr uint64 FirstWorldContext = 0x43484541ull;
constexpr uint64 SecondWorldContext = 0x43484542ull;

// 콘솔 출력을 모으는 sink다.
struct ConsoleText final : rocks::config::ConsoleSink {
    explicit ConsoleText(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView line) noexcept override {
        return text.TryAppend(line);
    }

    String text;
};

inline bool Contains(StringView text, const char* needle) noexcept {
    const usize length = strlen(needle);
    for (usize at = 0; at + length <= text.ByteCount(); ++at) {
        if (memcmp(text.Data() + at, needle, length) == 0) {
            return true;
        }
    }

    printf("  missing \"%s\" in:\n%.*s\n", needle, static_cast<int>(text.ByteCount()), text.Data());
    return false;
}

inline bool Lacks(StringView text, const char* needle) noexcept {
    const usize length = strlen(needle);
    for (usize at = 0; at + length <= text.ByteCount(); ++at) {
        if (memcmp(text.Data() + at, needle, length) == 0) {
            printf("  unexpected \"%s\" in:\n%.*s\n", needle, static_cast<int>(text.ByteCount()),
                   text.Data());
            return false;
        }
    }

    return true;
}

// 시험 하나의 타입 등록·NamePool·World 생성 도우미다. 설정 문맥(ConfigFixture)보다 늦게 만들고
// 먼저 없앤다(World가 처리기를 뺀 뒤 문맥이 없어진다).
struct CheatScene {
    CheatScene() noexcept : types(allocator), modules(types, allocator), names(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterCheatFixtureTypes(modules).IsOk();
        subsystemTypes[0] = CheatSystem::Type();
        world_fixture::ResetCheatRecord();
    }

    ~CheatScene() {
        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    CheatScene(const CheatScene&) = delete;
    CheatScene& operator=(const CheatScene&) = delete;

    // 치트 Subsystem을 가진 Game World를 만들고 초기화한다(실패하면 빈 포인터).
    UniquePtr<World> MakeWorld(StringView name, uint64 context, ConfigContext* settings) noexcept {
        return MakeWorldOfKind(name, context, settings, WorldKind::Game);
    }

    // 치트 Subsystem을 목록에 넣은 kind World를 만들고 초기화한다(실패하면 빈 포인터).
    UniquePtr<World> MakeWorldOfKind(StringView name, uint64 context, ConfigContext* settings,
                                     WorldKind kind) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.context = {context, 1};
        desc.timeStep = {TickSeconds, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        desc.settings = settings;
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created || !created.Value()->Initialize().IsOk()) {
            return {};
        }

        return Move(created.Value());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    bool registered = false;
    WorldSubsystemType subsystemTypes[1];
};

// 콘솔 줄 하나를 넣고 Sync한다(출력은 console에 새로 모인다). 반환은 넣기 결과다.
inline ConsoleLineResult Run(ConfigContext& settings, const SharedPtr<ConsoleText>& console,
                             StringView line) noexcept {
    console->text.Clear();
    auto queued = settings.ExecuteConsoleLine(line, console);
    CHECK(queued);
    CHECK(settings.Sync());
    return queued ? queued.Value() : ConsoleLineResult::Rejected;
}

} // namespace rocks::test::cheat_test_support
