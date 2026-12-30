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

// 알림을 세고, 마지막 확실한 쓰기의 객체와 그때의 presses를 남기며, 정한 오류로 거부하는 관찰자다.
class RecordingObserver final : public EditorWriteObserver {
public:
    explicit RecordingObserver(ObjectRegistry& registry) noexcept : registry_(registry) {
    }

    Result<void> OnBeforeWrite(ObjectHandle object,
                               EditorWriteCertainty certainty) noexcept override {
        // 여기서 빌리는 것은 다시 알려지지 않는다(다시 알려지면 끝나지 않는다).
        const int32 presses = PressesOf(registry_, object);
        if (certainty == EditorWriteCertainty::MayWrite) {
            ++mayWrites;
            if (object == watched && watchedPresses < 0) {
                watchedPresses = presses;
            }

            return refuseBorrow == ErrorCode::None ? Result<void>::Success()
                                                   : Result<void>::Failure(refuseBorrow);
        }

        ++writes;
        last = object;
        pressesBefore = presses;
        return refuse == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(refuse);
    }

    Result<void> OnCreated(ObjectHandle object) noexcept override {
        ++creates;
        created = object;
        // 만들어진 객체는 공개된 뒤에 알려지므로 여기서 이미 빌릴 수 있다.
        createdPresses = PressesOf(registry_, object);
        return refuseCreate == ErrorCode::None ? Result<void>::Success()
                                               : Result<void>::Failure(refuseCreate);
    }

    uint32 writes = 0;
    uint32 mayWrites = 0;
    uint32 creates = 0;
    ObjectHandle created{};
    int32 createdPresses = -1;
    ErrorCode refuseCreate = ErrorCode::None;
    ObjectHandle last{};
    int32 pressesBefore = -1;
    ErrorCode refuse = ErrorCode::None;
    ErrorCode refuseBorrow = ErrorCode::None;
    // 처음 빌려질 때의 presses를 볼 객체다.
    ObjectHandle watched{};
    int32 watchedPresses = -1;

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
// 뒤의 거부가 그 오류를 바꾸지 않는다. MayWrite는 실패한 뒤에도 관찰자에게 간다(뒤에 바뀌는 객체도
// 되돌려야 한다). 다음 구간은 깨끗하다.
TEST(EditorWriteObserver_FirstFailureStays) {
    WriteBench bench;
    REQUIRE(bench.registered && !bench.Target().IsNull());
    RecordingObserver observer(bench.registry);
    {
        EditorScriptScope scope(bench.registry, observer);
        observer.refuse = ErrorCode::OutOfMemory;
        CHECK(EditorScriptScope::NoteWrite(bench.registry, bench.Target()).Error() ==
              ErrorCode::OutOfMemory);
        observer.refuse = ErrorCode::None;
        CHECK(EditorScriptScope::NoteWrite(bench.registry, bench.Target()).Error() ==
              ErrorCode::OutOfMemory);
        CHECK(EditorScriptScope::RefuseChange(bench.registry, ErrorCode::Unsupported).Error() ==
              ErrorCode::OutOfMemory);
        observer.refuseBorrow = ErrorCode::NotFound;
        EditorScriptScope::NoteMayWrite(bench.registry, bench.Target());
        observer.refuseBorrow = ErrorCode::None;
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

// 구간 안에서 빌리는 객체는 빌려주기 전에 알려진다: 함수가 스스로 알리지 않고 바꾼 다른 객체의 옛
// 값도 관찰자가 본다. 구간 밖에서 빌리는 것과 빌릴 수 없는 객체는 알리지 않는다.
TEST(EditorWriteObserver_BorrowedObjectsAreTold) {
    WriteBench bench;
    REQUIRE(bench.registered && !bench.Target().IsNull());
    auto made =
        bench.registry.NewObject<EditorButtonTarget>(bench.access, TypeIdOf<EditorButtonTarget>());
    REQUIRE(made);

    // Clear 버튼이 도는 동안 다른 객체의 presses를 바꾼다.
    static ObjectHandle other;
    other = made.Value().Handle();
    REQUIRE(bench.HookClear([](void* context) noexcept {
        auto& registry = *static_cast<ObjectRegistry*>(context);
        auto borrow = registry.ResolveForWrite<EditorButtonTarget>(registry.OwnerAccess(), other);
        auto target =
            borrow ? borrow.Value().Get() : Result<EditorButtonTarget*>::Failure(borrow.Error());
        if (target) {
            target.Value()->presses += 5;
        }
    }));

    RecordingObserver observer(bench.registry);
    observer.watched = other;
    CHECK(bench.Press("Clear").Succeeded());
    CHECK(PressesOf(bench.registry, other) == 5);
    CHECK(observer.mayWrites == 0);
    {
        EditorScriptScope scope(bench.registry, observer);
        CHECK(!bench.registry.Resolve<EditorButtonTarget>(bench.access, ObjectHandle{}));
        CHECK(observer.mayWrites == 0);
        CHECK(bench.Press("Clear").Succeeded());
        CHECK(observer.writes == 1);
        CHECK(observer.last == bench.Target());
        CHECK(observer.watchedPresses == 5);
    }

    CHECK(PressesOf(bench.registry, other) == 10);
}

// 주소까지 한 번에 주는 Resolve와 ResolveMany도 빌려주기 전에 알린다: 관찰자가 저마다의 옛 값을
// 본다. 빌릴 수 없는 칸은 알리지 않고, 거부된 알림은 구간의 실패로 남지만 빌리는 것은 막지 않는다.
TEST(EditorWriteObserver_AddressLoansAreTold) {
    WriteBench bench;
    REQUIRE(bench.registered && !bench.Target().IsNull());
    auto first =
        bench.registry.NewObject<EditorButtonTarget>(bench.access, TypeIdOf<EditorButtonTarget>());
    auto second =
        bench.registry.NewObject<EditorButtonTarget>(bench.access, TypeIdOf<EditorButtonTarget>());
    REQUIRE(first && second);
    const ObjectHandle one = first.Value().Handle();
    const ObjectHandle two = second.Value().Handle();
    const ObjectHandle handles[] = {one, ObjectHandle{}, two};

    RecordingObserver observer(bench.registry);
    {
        EditorScriptScope scope(bench.registry, observer);
        observer.watched = one;
        EditorButtonTarget* target = nullptr;
        CHECK(!bench.registry.Resolve(bench.access, ObjectHandle{}, target));
        CHECK(observer.mayWrites == 0);
        auto borrowed = bench.registry.Resolve(bench.access, one, target);
        REQUIRE(borrowed && target != nullptr);
        target->presses = 3;
        CHECK(observer.mayWrites == 1);
        CHECK(observer.watchedPresses == 0);

        observer.watched = two;
        observer.watchedPresses = -1;
        BorrowBatch<EditorButtonTarget> batch;
        REQUIRE(bench.registry.ResolveMany(bench.access, Span<const ObjectHandle>(handles), batch));
        REQUIRE(batch.At(0) != nullptr && batch.At(1) == nullptr && batch.At(2) != nullptr);
        batch.At(2)->presses = 4;
        CHECK(observer.mayWrites == 3);
        CHECK(observer.watchedPresses == 0);
        CHECK(EditorScriptScope::Failure(bench.registry) == ErrorCode::None);

        observer.refuseBorrow = ErrorCode::NotFound;
        CHECK(bench.registry.Resolve(bench.access, two, target));
        CHECK(EditorScriptScope::Failure(bench.registry) == ErrorCode::NotFound);
    }

    // 구간 밖에서 빌리는 것은 알리지 않는다.
    const uint32 told = observer.mayWrites;
    EditorButtonTarget* outside = nullptr;
    CHECK(bench.registry.Resolve(bench.access, one, outside));
    CHECK(observer.mayWrites == told);
    CHECK(PressesOf(bench.registry, one) == 3);
    CHECK(PressesOf(bench.registry, two) == 4);
}

// 빌리는 객체를 뜨지 못해도 함수는 끝까지 돌지만, 호출은 그 오류로 실패다(부르는 쪽이 되돌린다).
TEST(EditorWriteObserver_FailedBorrowNoteFailsTheCall) {
    WriteBench bench;
    REQUIRE(bench.registered && !bench.Target().IsNull());
    RecordingObserver observer(bench.registry);
    {
        EditorScriptScope scope(bench.registry, observer);
        observer.refuseBorrow = ErrorCode::OutOfMemory;
        const EditorButtonOutcome pressed = bench.Press("Rebuild");
        CHECK(!pressed.finished && pressed.error == ErrorCode::OutOfMemory);
        CHECK(observer.mayWrites > 0);
    }

    CHECK(bench.Press("Rebuild").Succeeded());
}

// 구간 안에서 만든 객체는 공개된 뒤 한 번 알려진다(누군가 빌리기 전이라 MayWrite보다 먼저다). 구간
// 밖에서 만든 객체는 알리지 않는다.
TEST(EditorWriteObserver_CreatedObjectsAreTold) {
    WriteBench bench;
    REQUIRE(bench.registered && !bench.Target().IsNull());
    RecordingObserver observer(bench.registry);
    RootRef<EditorButtonTarget> made;
    const auto create = [&]() noexcept {
        auto created = bench.registry.NewObject<EditorButtonTarget>(bench.access,
                                                                    TypeIdOf<EditorButtonTarget>());
        if (created) {
            made = Move(created.Value());
        }

        return created.IsOk();
    };
    {
        EditorScriptScope scope(bench.registry, observer);
        REQUIRE(create());
        CHECK(observer.creates == 1);
        CHECK(observer.created == made.Handle());
        CHECK(observer.createdPresses == 0);
        CHECK(observer.mayWrites == 0 && observer.writes == 0);
        CHECK(EditorScriptScope::Failure(bench.registry) == ErrorCode::None);
    }

    REQUIRE(create());
    CHECK(observer.creates == 1);
}

// 만들어진 객체를 적지 못한 오류는 객체를 남긴 채 호출을 실패로 만든다.
TEST(EditorWriteObserver_FailedCreateNoteFailsTheCall) {
    WriteBench bench;
    REQUIRE(bench.registered && !bench.Target().IsNull());
    static RootRef<EditorButtonTarget> made;
    REQUIRE(bench.HookClear([](void* context) noexcept {
        auto& registry = *static_cast<ObjectRegistry*>(context);
        auto created = registry.NewObject<EditorButtonTarget>(registry.OwnerAccess(),
                                                              TypeIdOf<EditorButtonTarget>());
        if (created) {
            made = Move(created.Value());
        }
    }));

    RecordingObserver observer(bench.registry);
    observer.refuseCreate = ErrorCode::OutOfMemory;
    {
        EditorScriptScope scope(bench.registry, observer);
        const EditorButtonOutcome pressed = bench.Press("Clear");
        CHECK(!pressed.finished && pressed.error == ErrorCode::OutOfMemory);
        CHECK(observer.creates == 1);
    }

    CHECK(PressesOf(bench.registry, made.Handle()) == 0);
    made = RootRef<EditorButtonTarget>{};
}

} // namespace editor_write_observer_tests_file
#endif
