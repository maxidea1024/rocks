#pragma once

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 콘솔 시험이 함께 쓰는 설정 문맥이다(ConsoleUi ConsoleSessionTests, EditorFramework
// ConsoleInputTests).
namespace rocks::ui::console_test {

inline constinit CVar<int32> ConsoleTestVar =
    cvar::Var("strata.console_test.amount", 3).Help("Strata console test value");

// Registry 문맥 ID다(시험 전용 고정 값).
inline constexpr ContextId ConsoleTestContext{0x434f4e534f4c4554, 1};
// 기본 영역 테이블에 없는 이름의 첫 마디다.
inline constexpr StringView ConsoleTestRegion = "strata";
inline constexpr StringView ConsoleTestName = "strata.console_test.amount";

// 초기화한 config 문맥 하나다. 소멸 순서: 문맥 → Registry → pool → 형식.
struct ConsoleScene {
    ConsoleScene() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, ConsoleTestContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterConsoleRegion(ConsoleTestRegion));
        REQUIRE(config->Register(ConsoleTestVar));
    }

    ~ConsoleScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

// 한 번 쓴 글을 가진 콘솔 출력이다.
class TextSink final : public config::ConsoleSink {
public:
    explicit TextSink(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

// 그 문맥의 시험 값이 expected인지다(sync 뒤 `<이름>` 출력으로 읽는다).
inline bool AmountIs(ConsoleScene& scene, int32 expected) noexcept {
    auto sink = SharedPtr<TextSink>::TryMake(scene.allocator, scene.allocator);
    StringBuilder<> line(scene.allocator);
    return sink && scene.config->Sync() &&
           scene.config->ExecuteConsoleLine(ConsoleTestName, sink.Value()) &&
           line.TryAppendFormat("{} = {}", ConsoleTestName, expected) &&
           sink.Value()->text.View().Contains(line.View(), StringComparison::CaseSensitive);
}

} // namespace rocks::ui::console_test
