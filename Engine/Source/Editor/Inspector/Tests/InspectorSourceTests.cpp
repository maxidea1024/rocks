#include "../Private/InspectorSource.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/InspectorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Inspector 원본 시험이다(Docs/Design/RocksStrata 29.5절 ST6b1 — 창 없이 행·읽기): 노출만 행,
// 범주 순서(PrioritizeCategories)·묶음·숨김 범주·고급·DisplayOnly·ReadOnly(setter 없음) 읽기
// 전용·DisplayAfter·struct 펼침·FlattenStruct·범주 없는 필드의 타입 범주·컨테이너 없음, 키 규칙과
// 다시 지은 뒤 같은 키, 공통 조상 기준 타입, 대상 거르기(중복·문서 밖·문서 없음), 읽기(하나·여럿
// 같음·다름 Multiple·struct 멤버·값이 아닌 행·없는 행), 파괴된 대상의 읽기 실패 행.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_source_tests_file {

using editor::FieldHandle;
using editor::InspectorSource;
using editor::InspectorValueState;
using editor::WorldDocument;
using world_fixture::InspectorProbeChildComponent;
using world_fixture::InspectorProbeComponent;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

class InspectorActor final : public Actor {
    ROCKS_NATIVE_TYPE(InspectorActor, Actor, 0x5d0f2a7c94e13b68ull, 0xb2c6e41f08a97d35ull)

public:
    explicit InspectorActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 편집 World 하나와 그 문서다(소멸: 문서 → World → 등록).
struct Fixture {
    Fixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<InspectorActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "InspectorSource";
        desc.context = {0x494e5350ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<WorldDocument>::TryMake(allocator, allocator, *world);
        if (made) {
            document = Move(made.Value());
        }
    }

    ~Fixture() {
        document.Reset();
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && document && world->Initialize().IsOk() &&
               document->Start().IsOk();
    }

    template <class T>
    ObjectHandle MakeProbe() noexcept {
        auto actor = world->SpawnActor<InspectorActor>();
        if (!actor) {
            return {};
        }

        lastActor = actor.Value();
        auto added = world->AddComponent<T>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    template <class Body>
    void WithProbe(ObjectHandle probe, Body&& body) noexcept {
        (void)world->With<InspectorProbeComponent>(probe,
                                                   [&](InspectorProbeComponent& value) noexcept {
                                                       body(value);
                                                       return Result<void>::Success();
                                                   });
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    ObjectHandle lastActor{};
};

ui::PropertyGridItem Describe(const InspectorSource& source, uint64 key) noexcept {
    ui::PropertyGridItem item;
    CHECK(source.Describe(key, item));
    return item;
}

// parent(0이면 루트)의 자식 표시 이름을 차례로 이어 붙인다("a,b,c").
void ChildNames(const InspectorSource& source, uint64 parent, String& out) noexcept {
    out.Clear();
    const uint32 count = parent == 0 ? source.RootCount() : source.ChildCount(parent);
    for (uint32 index = 0; index < count; ++index) {
        const uint64 key = parent == 0 ? source.RootKey(index) : source.ChildKey(parent, index);
        if (index != 0) {
            CHECK(out.TryAppend(",").IsOk());
        }

        CHECK(out.TryAppend(Describe(source, key).displayName).IsOk());
    }
}

// 모든 마디를 돌며 키 규칙(0 아님·고급 비트 없음·유일)을 본다.
void CheckKeys(const InspectorSource& source, uint64 parent, Array<uint64>& seen) noexcept {
    const uint32 count = parent == 0 ? source.RootCount() : source.ChildCount(parent);
    for (uint32 index = 0; index < count; ++index) {
        const uint64 key = parent == 0 ? source.RootKey(index) : source.ChildKey(parent, index);
        CHECK(key != 0);
        CHECK((key & ui::PropertyGridAdvancedKeyBit) == 0);
        for (const uint64 known : seen) {
            CHECK(known != key);
        }

        CHECK(seen.TryPushBack(key).IsOk());
        CheckKeys(source, key, seen);
    }
}

uint64 RootNamed(const InspectorSource& source, StringView name) noexcept {
    for (uint32 index = 0; index < source.RootCount(); ++index) {
        if (Describe(source, source.RootKey(index)).displayName == name) {
            return source.RootKey(index);
        }
    }

    return 0;
}

} // namespace

TEST(InspectorSource_RowsFollowExposureAndCategories) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets({.document = fixture.document.Get(), .objects = targets}).IsOk());
    CHECK(source.HasBaseType());
    CHECK(source.BaseType() == GeneratedType<InspectorProbeComponent>::Id());

    // PrioritizeCategories의 Behavior가 첫 범주다. 숨김 범주 Internal·파생 범주 Child는 없다.
    REQUIRE(source.RootCount() > 0u);
    const uint64 behavior = source.RootKey(0);
    const ui::PropertyGridItem behaviorItem = Describe(source, behavior);
    CHECK(behaviorItem.kind == ui::PropertyGridItemKind::Category);
    CHECK(behaviorItem.displayName == StringView("Behavior"));
    CHECK(behaviorItem.persistId == StringView("InspectorProbeComponent/Behavior"));
    CHECK(RootNamed(source, "Internal") == 0);
    CHECK(RootNamed(source, "Child") == 0);
    const uint64 rendering = RootNamed(source, "Rendering");
    const uint64 typeCategory = RootNamed(source, "Inspector Probe Component");
    REQUIRE(rendering != 0);
    REQUIRE(typeCategory != 0);

    // 범주 안: 선언 순서와 DisplayAfter(acceleration은 speed 뒤), 컨테이너 values는 아직 없다, 묶음
    // Limits는 첫 필드 자리.
    String names(fixture.allocator);
    ChildNames(source, behavior, names);
    CHECK(names.View() == StringView("Speed,Acceleration,Verbose,Fixed Limit,Limits"));
    CHECK(Describe(source, source.ChildKey(behavior, 2)).advanced);
    CHECK(!Describe(source, source.ChildKey(behavior, 0)).advanced);
    CHECK(Describe(source, source.ChildKey(behavior, 3)).readOnly);
    CHECK(!Describe(source, source.ChildKey(behavior, 0)).readOnly);

    // 묶음 → struct 펼침 마디 → 멤버(노출만, DisplayAfter로 step이 low 뒤, DisplayOnly 멤버 읽기
    // 전용).
    const uint64 limits = source.ChildKey(behavior, 4);
    CHECK(Describe(source, limits).kind == ui::PropertyGridItemKind::Group);
    CHECK(Describe(source, limits).persistId ==
          StringView("InspectorProbeComponent/Behavior|Limits"));
    REQUIRE(source.ChildCount(limits) == 1u);
    const uint64 range = source.ChildKey(limits, 0);
    CHECK(Describe(source, range).kind == ui::PropertyGridItemKind::Property);
    ChildNames(source, range, names);
    CHECK(names.View() == StringView("Low,Step,High,Ratio"));
    CHECK(Describe(source, source.ChildKey(range, 3)).readOnly);
    CHECK(!Describe(source, source.ChildKey(range, 0)).readOnly);
    CHECK(!Describe(source, source.ChildKey(range, 0)).advanced);
    CHECK(source.FindKey("InspectorProbeComponent/Behavior|Limits/range/low") ==
          source.ChildKey(range, 0));

    // Rendering: DisplayOnly 읽기 전용, FlattenStruct 멤버가 바깥 마디 없이 범주에.
    ChildNames(source, rendering, names);
    CHECK(names.View() == StringView("Brightness,Draw Count,Red,Green"));
    CHECK(Describe(source, source.ChildKey(rendering, 1)).readOnly);
    CHECK(Describe(source, source.ChildKey(rendering, 2)).persistId ==
          StringView("InspectorProbeComponent/Rendering/tint/red"));
    CHECK(source.FindKey("InspectorProbeComponent/Rendering/tint") == 0);

    // 범주 없는 필드는 선언 타입의 표시 이름 범주다.
    ChildNames(source, typeCategory, names);
    CHECK(names.View() == StringView("Note,Tag"));
    const ui::PropertyGridItem note = Describe(source, source.ChildKey(typeCategory, 0));
    CHECK(note.internalName == StringView("note"));
    CHECK(note.persistId == StringView("InspectorProbeComponent/Inspector Probe Component/note"));

    // 노출 없는 필드·숨김 범주 필드·컨테이너는 행이 없다.
    CHECK(source.FindKey("InspectorProbeComponent/Inspector Probe Component/notShown") == 0);
    CHECK(source.FindKey("InspectorProbeComponent/Internal/secret") == 0);
    CHECK(source.FindKey("InspectorProbeComponent/Behavior/values") == 0);

    Array<uint64> seen(fixture.allocator);
    CheckKeys(source, 0, seen);

    // 다시 지어도 같은 자리는 같은 키다(펼침이 이어진다 — 29.4절 2).
    const uint64 brightness = source.ChildKey(rendering, 0);
    REQUIRE(source.SetTargets({.document = fixture.document.Get(), .objects = targets}).IsOk());
    CHECK(source.FindKey("InspectorProbeComponent/Rendering/brightness") == brightness);
    CHECK(RootNamed(source, "Rendering") == rendering);
}

TEST(InspectorSource_CommonBaseAndTargetFilter) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle child = fixture.MakeProbe<InspectorProbeChildComponent>();
    REQUIRE(!parent.IsNull());
    REQUIRE(!child.IsNull());

    InspectorSource source(fixture.allocator);
    // 자식만이면 자식 타입이 기준이고 파생 범주가 보인다.
    const ObjectHandle childOnly[] = {child};
    REQUIRE(source.SetTargets({.document = fixture.document.Get(), .objects = childOnly}).IsOk());
    CHECK(source.BaseType() == GeneratedType<InspectorProbeChildComponent>::Id());
    CHECK(RootNamed(source, "Child") != 0);
    CHECK(source.FindKey("InspectorProbeChildComponent/Child/extra") != 0);

    // 자식·부모(그리고 중복·null)면 기준은 공통 조상(부모)이고 파생 필드는 없다.
    const ObjectHandle mixed[] = {child, parent, child, ObjectHandle{}};
    REQUIRE(source.SetTargets({.document = fixture.document.Get(), .objects = mixed}).IsOk());
    CHECK(source.Targets().Size() == 2u);
    CHECK(source.Targets()[0] == child);
    CHECK(source.Targets()[1] == parent);
    CHECK(source.BaseType() == GeneratedType<InspectorProbeComponent>::Id());
    CHECK(RootNamed(source, "Child") == 0);
    CHECK(source.FindKey("InspectorProbeComponent/Behavior/speed") != 0);

    // 문서가 없거나 남은 대상이 없으면 빈 원본이다.
    REQUIRE(source.SetTargets({.document = nullptr, .objects = mixed}).IsOk());
    CHECK(source.RootCount() == 0u);
    CHECK(!source.HasBaseType());
    const ObjectHandle none[] = {ObjectHandle{}};
    REQUIRE(source.SetTargets({.document = fixture.document.Get(), .objects = none}).IsOk());
    CHECK(source.RootCount() == 0u);
    CHECK(source.Targets().IsEmpty());
}

TEST(InspectorSource_ReadsSingleAndMultipleValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    fixture.WithProbe(first, [](InspectorProbeComponent& probe) noexcept {
        probe.speed = 7;
        probe.range.low = 5;
    });
    fixture.WithProbe(second, [](InspectorProbeComponent& probe) noexcept {
        probe.speed = 9;
        probe.range.low = 5;
    });

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {first};
    REQUIRE(source.SetTargets({.document = fixture.document.Get(), .objects = one}).IsOk());
    const uint64 speed = source.FindKey("InspectorProbeComponent/Behavior/speed");
    REQUIRE(speed != 0);
    FieldValue value(fixture.allocator);
    FieldHandle handle = source.Handle(speed);
    CHECK(handle.IsValid());
    REQUIRE(handle.Field() != nullptr);
    CHECK(handle.Field()->value.kind == ValueKind::Int32);
    auto read = handle.Read(value);
    REQUIRE(read.IsOk());
    CHECK(read.Value() == InspectorValueState::Single);
    CHECK(value.signedInteger == 7);
    CHECK(!Describe(source, speed).undetermined);

    // 두 대상: speed는 다르고(Multiple — 값은 첫 대상) range.low는 같다.
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets({.document = fixture.document.Get(), .objects = both}).IsOk());
    CHECK(Describe(source, speed).undetermined);
    read = source.Handle(speed).Read(value);
    REQUIRE(read.IsOk());
    CHECK(read.Value() == InspectorValueState::Multiple);
    CHECK(value.signedInteger == 7);
    const uint64 low = source.FindKey("InspectorProbeComponent/Behavior|Limits/range/low");
    REQUIRE(low != 0);
    CHECK(!Describe(source, low).undetermined);
    read = source.Handle(low).Read(value);
    REQUIRE(read.IsOk());
    CHECK(read.Value() == InspectorValueState::Single);
    CHECK(value.signedInteger == 5);

    // 값이 같아지면 ReadValues가 다름을 지운다.
    fixture.WithProbe(second, [](InspectorProbeComponent& probe) noexcept { probe.speed = 7; });
    source.ReadValues();
    CHECK(!Describe(source, speed).undetermined);

    // 값이 아닌 행(범주·struct)은 Unsupported, 없는 행은 NotFound다.
    const uint64 range = source.FindKey("InspectorProbeComponent/Behavior|Limits/range");
    REQUIRE(range != 0);
    CHECK(source.Handle(range).IsValid());
    CHECK(source.Handle(range).Read(value).Error() == ErrorCode::Unsupported);
    const uint64 behavior = RootNamed(source, "Behavior");
    CHECK(!source.Handle(behavior).IsValid());
    CHECK(source.Handle(behavior).Read(value).Error() == ErrorCode::Unsupported);
    CHECK(!source.Handle(1).IsValid());
    CHECK(source.Handle(1).Read(value).Error() == ErrorCode::NotFound);
    CHECK(FieldHandle().Read(value).Error() == ErrorCode::NotFound);
}

TEST(InspectorSource_DestroyedTargetRowIsReadOnly) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets({.document = fixture.document.Get(), .objects = both}).IsOk());
    const uint64 speed = source.FindKey("InspectorProbeComponent/Behavior/speed");
    REQUIRE(speed != 0);
    CHECK(!Describe(source, speed).readOnly);

    // 대상 하나를 파괴하고 프레임을 넘기면 그 대상을 읽지 못한다 — 행은 읽기 전용이다(29.4절 3).
    REQUIRE(fixture.world->DestroyActor(fixture.lastActor).IsOk());
    REQUIRE(fixture.world->Tick(FrameSeconds).IsOk());
    source.ReadValues();
    CHECK(Describe(source, speed).readOnly);
    FieldValue value(fixture.allocator);
    CHECK(!source.Handle(speed).Read(value).IsOk());

    // 다시 고르면 파괴된 대상은 빠지고 읽기 전용이 풀린다.
    REQUIRE(source.SetTargets({.document = fixture.document.Get(), .objects = both}).IsOk());
    CHECK(source.Targets().Size() == 1u);
    CHECK(!Describe(source, source.FindKey("InspectorProbeComponent/Behavior/speed")).readOnly);
}

} // namespace inspector_source_tests_file

#endif
