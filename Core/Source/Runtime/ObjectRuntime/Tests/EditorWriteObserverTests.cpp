#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <ReflectionTestFixtures/EditorButtonFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditorButtons.h>
#include <Object/EditorScriptScope.h>
#include <Object/EditorWriteObserver.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 편집 호출 구간의 쓰기 관찰자(EditorWriteObserver — Docs/Design/ScriptRuntime/55-EI13.ko.md
// 55.4절 EI13b2a) 시험이다: 알림이 관찰자에게 가는 구간, 처음 실패가 구간 끝까지 남는 규칙, C++
// 버튼의 대상 객체를 부르기 전에 알리는 순서, 막힌 변경이 호출 결과를 실패로 바꾸는 규칙.
using namespace rocks;
using reflection_fixture::EditorButtonTarget;
namespace editor_write_observer_tests_file {

namespace {

// EditorButtonTarget이 선언한 함수의 ID다(없으면 빈 ID).
Guid WriteFunctionId(StringView name) noexcept {
    for (const FunctionSchema& function : GeneratedType<EditorButtonTarget>::Schema().functions) {
        if (StringView(function.name.Data(), function.name.Size()) == name) {
            return function.id;
        }
    }

    return Guid{};
}

int32 PressesOf(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<EditorButtonTarget>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return -1;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value()->presses : -1;
}

// 알림을 세고, 알릴 때의 presses를 남기며, refuse가 None이 아니면 그 오류로 거부하는 관찰자다.
class RecordingObserver final : public EditorWriteObserver {
public:
    explicit RecordingObserver(ObjectRegistry& registry) noexcept : registry_(registry) {
    }

    Result<void> OnBeforeWrite(ObjectHandle object,
                               EditorWriteCertainty certainty) noexcept override {
        ++(certainty == EditorWriteCertainty::Writes ? writes : mayWrites);
        last = object;
        pressesBefore = PressesOf(registry_, object);
        return refuse == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(refuse);
    }

    uint32 writes = 0;
    uint32 mayWrites = 0;
    ObjectHandle last{};
    int32 pressesBefore = -1;
    ErrorCode refuse = ErrorCode::None;

private:
    ObjectRegistry& registry_;
};

// 타입과 Registry, 객체 하나다.
struct WriteBench {
    WriteBench() noexcept
        : types(allocator), registered(GeneratedType<EditorButtonTarget>::Register(types).IsOk()),
          registry(allocator, types, {0x45574f31, 1}), access(registry.OwnerAccess()) {
        auto made = registry.NewObject<EditorButtonTarget>(access, TypeIdOf<EditorButtonTarget>());
        if (made) {
            root = Move(made.Value());
        }
    }

    ObjectHandle Target() const noexcept {
        return root.Handle();
    }

    EditorButtonOutcome Press(StringView function) noexcept {
        return CallEditorButton(registry, access, Target(), WriteFunctionId(function));
    }

    // Clear 버튼이 도는 동안 부를 일을 단다.
    bool HookClear(EditorButtonTarget::Hook hook) noexcept {
        auto borrow = registry.ResolveForWrite<EditorButtonTarget>(access, Target());
        if (!borrow) {
            return false;
        }

        auto target = borrow.Value().Get();
        if (!target) {
            return false;
        }

        target.Value()->hook = hook;
        target.Value()->hookContext = &registry;
        return true;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    bool registered;
    ObjectRegistry registry;
    ObjectAccessContext access;
    RootRef<EditorButtonTarget> root;
};

} // namespace

// 관찰자가 없으면(구간 밖, 관찰자 없는 구간) 알림도 거부도 일이 없는 성공이다. 관찰하는 구간
// 안에서 연 구간은 바깥 관찰자에게 알리고, 바깥이 닫히면 관찰이 끝난다.
TEST(EditorWriteObserver_ScopeDecidesWhoIsTold) {
    WriteBench bench;
    REQUIRE(bench.registered && !bench.Target().IsNull());
    CHECK(!bench.registry.ObservesEditorWrites());
    CHECK(EditorScriptScope::NoteWrite(bench.registry, bench.Target()));
    CHECK(EditorScriptScope::RefuseChange(bench.registry, ErrorCode::Unsupported));
    CHECK(EditorScriptScope::Failure(bench.registry) == ErrorCode::None);

    RecordingObserver observer(bench.registry);
    {
        EditorScriptScope plain(bench.registry);
        CHECK(!bench.registry.ObservesEditorWrites());
        CHECK(EditorScriptScope::NoteWrite(bench.registry, bench.Target()));
        CHECK(EditorScriptScope::RefuseChange(bench.registry, ErrorCode::Unsupported));
        CHECK(EditorScriptScope::Failure(bench.registry) == ErrorCode::None);
        EditorScriptScope::NoteMayWrite(bench.registry, bench.Target());

        // 관찰자 없는 구간 안에서도 관찰하는 구간을 열 수 있다.
        EditorScriptScope observing(bench.registry, observer);
        CHECK(bench.registry.ObservesEditorWrites());
        {
            EditorScriptScope nested(bench.registry);
            CHECK(EditorScriptScope::NoteWrite(bench.registry, bench.Target()));
        }

        CHECK(bench.registry.ObservesEditorWrites());
        EditorScriptScope::NoteMayWrite(bench.registry, bench.Target());
        CHECK(observer.writes == 1);
        CHECK(observer.mayWrites == 1);
        CHECK(observer.last == bench.Target());
    }

    CHECK(!bench.registry.ObservesEditorWrites());
    CHECK(!bench.registry.InEditorScriptScope());
    CHECK(EditorScriptScope::NoteWrite(bench.registry, bench.Target()));
    CHECK(observer.writes == 1);
}

// 처음 실패한 오류가 구간이 닫힐 때까지 남는다: 뒤의 알림은 관찰자에게 가지 않고 같은 오류이며,
// 뒤의 거부가 그 오류를 바꾸지 않는다. MayWrite의 실패는 남지 않는다. 다음 구간은 깨끗하다.
TEST(EditorWriteObserver_FirstFailureStays) {
    WriteBench bench;
    REQUIRE(bench.registered && !bench.Target().IsNull());
    RecordingObserver observer(bench.registry);
    {
        EditorScriptScope scope(bench.registry, observer);
        observer.refuse = ErrorCode::NotFound;
        EditorScriptScope::NoteMayWrite(bench.registry, bench.Target());
        CHECK(observer.mayWrites == 1);
        CHECK(EditorScriptScope::Failure(bench.registry) == ErrorCode::None);

        observer.refuse = ErrorCode::OutOfMemory;
        CHECK(EditorScriptScope::NoteWrite(bench.registry, bench.Target()).Error() ==
              ErrorCode::OutOfMemory);
        observer.refuse = ErrorCode::None;
        CHECK(EditorScriptScope::NoteWrite(bench.registry, bench.Target()).Error() ==
              ErrorCode::OutOfMemory);
        CHECK(EditorScriptScope::RefuseChange(bench.registry, ErrorCode::Unsupported).Error() ==
              ErrorCode::OutOfMemory);
        EditorScriptScope::NoteMayWrite(bench.registry, bench.Target());
        CHECK(observer.writes == 1);
        CHECK(observer.mayWrites == 1);
        CHECK(EditorScriptScope::Failure(bench.registry) == ErrorCode::OutOfMemory);
    }

    CHECK(EditorScriptScope::Failure(bench.registry) == ErrorCode::None);
    {
        EditorScriptScope scope(bench.registry, observer);
        CHECK(EditorScriptScope::Failure(bench.registry) == ErrorCode::None);
        CHECK(EditorScriptScope::NoteWrite(bench.registry, bench.Target()));
        CHECK(observer.writes == 2);
        CHECK(EditorScriptScope::RefuseChange(bench.registry, ErrorCode::Unsupported).Error() ==
              ErrorCode::Unsupported);
        CHECK(EditorScriptScope::Failure(bench.registry) == ErrorCode::Unsupported);
    }
}

// C++ 버튼은 대상 객체를 함수가 돌기 전에 한 번 알린다(관찰자가 옛 값을 본다). 뜨지 못한 객체의
// 함수는 부르지 않는다. 버튼이 아닌 함수는 알리지 않는다.
TEST(EditorWriteObserver_NativeButtonNotesTargetFirst) {
    WriteBench bench;
    REQUIRE(bench.registered && !bench.Target().IsNull());
    RecordingObserver observer(bench.registry);
    {
        EditorScriptScope scope(bench.registry, observer);
        CHECK(bench.Press("Rebuild").Succeeded());
        CHECK(observer.writes == 1);
        CHECK(observer.last == bench.Target());
        CHECK(observer.pressesBefore == 0);
        CHECK(PressesOf(bench.registry, bench.Target()) == 1);

        CHECK(bench.Press("Plain").error == ErrorCode::NotFound);
        CHECK(observer.writes == 1);

        observer.refuse = ErrorCode::Unsupported;
        const EditorButtonOutcome refused = bench.Press("Rebuild");
        CHECK(!refused.finished && refused.error == ErrorCode::Unsupported);
        CHECK(observer.writes == 2);
        CHECK(PressesOf(bench.registry, bench.Target()) == 1);
    }

    // 관찰하지 않는 호출은 관찰자를 거치지 않는다.
    CHECK(bench.Press("Rebuild").Succeeded());
    CHECK(observer.writes == 2);
    CHECK(PressesOf(bench.registry, bench.Target()) == 2);
}

// 함수가 도는 동안 막힌 변경이 있으면, 함수가 끝까지 돌았어도 그 오류로 끝나지 못한 호출이다.
// 관찰하지 않는 호출에서는 같은 함수가 성공한다.
TEST(EditorWriteObserver_RefusedChangeFailsTheCall) {
    WriteBench bench;
    REQUIRE(bench.registered && !bench.Target().IsNull());
    REQUIRE(bench.HookClear([](void* context) noexcept {
        static_cast<void>(EditorScriptScope::RefuseChange(*static_cast<ObjectRegistry*>(context),
                                                          ErrorCode::Unsupported));
    }));
    CHECK(bench.Press("Clear").Succeeded());

    RecordingObserver observer(bench.registry);
    {
        EditorScriptScope scope(bench.registry, observer);
        const EditorButtonOutcome pressed = bench.Press("Clear");
        CHECK(!pressed.finished && pressed.error == ErrorCode::Unsupported);
        CHECK(observer.writes == 1);
    }

    CHECK(bench.Press("Clear").Succeeded());
}

} // namespace editor_write_observer_tests_file
#endif
