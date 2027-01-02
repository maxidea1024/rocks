#include "WeakObjectRefGraphTestSupport.h"

// weak 외부 import 시험이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.4절 ST4c1b):
// GraphWeakExternalPolicy::Import 저장은 집합 밖 weak 대상을 살아 있든 죽었든 handle 그대로
// import로 쓰고(hook 질의·진단 없음, 죽은 대상은 타입 없는 import), 로드는 weak 전용 import에 죽은
// handle(슬롯 hold의 Held 포함)을 받아 그대로 쓴다. 강한 값은 지금처럼 생존 대상만 받는다.
using namespace rocks;
namespace weak_external_import_graph_tests_file {

using namespace rocks::test::weak;

namespace {

Result<ObjectGraphSaveResult> SaveImporting(Allocator& allocator, ObjectRegistry& objects,
                                            ObjectHandle holder, FieldCodecHooks* hooks) noexcept {
    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Admit;
    options.weakExternals = GraphWeakExternalPolicy::Import;
    options.hooks = hooks;
    options.writeNodeTable = true;
    const ObjectHandle set[] = {holder};
    return SaveObjectGraphSet(allocator, objects, objects.OwnerAccess(),
                              Span<const ObjectHandle>(set, 1), options);
}

// 저장 결과의 외부 대상 handle 목록(slot 순)이다.
Array<ObjectHandle> TargetsOf(Allocator& allocator, const ObjectGraphSaveResult& saved) noexcept {
    Array<ObjectHandle> targets(allocator);
    for (const GraphExternal& external : saved.Externals()) {
        if (!targets.TryPushBack(external.target)) {
            platform::Fatal("test import list allocation failed");
        }
    }

    return targets;
}

// 단계형 복원으로 bytes를 읽어 노드 1 handle을 out에 둔다(실패 오류를 돌려준다).
ErrorCode StageLoad(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                    Span<const uint8> bytes, Span<const TypeId> importTypes,
                    Span<const ObjectHandle> imports, RootRef<Object>& out) noexcept {
    ObjectGraphLoadOptions options;
    ObjectGraphStage stage(allocator, objects, types, objects.OwnerAccess(), options);
    ObjectGraphInput input;
    input.bytes = bytes;
    input.importTypes = importTypes;
    if (auto valid = stage.Validate(input); !valid) {
        return valid.Error();
    }

    ConstructionContext transaction(objects, objects.OwnerAccess());
    if (auto created = stage.CreateObjects(transaction); !created) {
        return created.Error();
    }

    if (auto applied = stage.ApplyFields(transaction, imports); !applied) {
        return applied.Error();
    }

    if (auto checked = stage.CheckRequired(transaction); !checked) {
        return checked.Error();
    }

    auto committed = transaction.Commit();
    if (!committed) {
        return committed.Error();
    }

    out = Move(committed.Value());
    return ErrorCode::None;
}

void Kill(ObjectRegistry& objects, RootRef<WeakTarget>& root) noexcept {
    const ObjectHandle handle = root.Handle();
    root.Reset();
    REQUIRE(objects.RequestDestroy(objects.OwnerAccess(), handle));
    REQUIRE(objects.Collect(objects.OwnerAccess()));
}

} // namespace

// 집합 밖 weak 대상(산 것·회수된 것·hold에 붙잡힌 것)이 hook 질의·진단 없이 import로 쓰이고, 산
// 대상은 실제 타입, 죽은 대상은 빈 TypeId다(모두 weakOnly). 편의 복원은 죽은 import를 타입 없는
// import로 받아 그 handle을 그대로 쓰고, 붙잡힌 대상을 되살리면 복원한 weak가 풀린다.
TEST(WeakExternalImport_SavesAliveAndDeadTargetsAndLoadsHandles) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x574549, 1});
        const auto access = objects.OwnerAccess();
        RootRef<WeakHolder> holder = New<WeakHolder>(objects);
        RootRef<WeakTarget> alive = New<WeakTarget>(objects);
        RootRef<WeakTarget> gone = New<WeakTarget>(objects);
        auto heldMade =
            objects.NewObject<WeakTarget>(access, TypeIdOf<WeakTarget>(), ObjectHandle{}, "Held");
        REQUIRE(heldMade);
        RootRef<WeakTarget> held = Move(heldMade.Value());
        const ObjectHandle aliveHandle = alive.Handle();
        const ObjectHandle goneHandle = gone.Handle();
        const ObjectHandle heldHandle = held.Handle();
        With(objects, holder.Handle(), [&](WeakHolder& value) noexcept {
            value.target = WeakObjectRef<WeakTarget>(aliveHandle);
            value.any = WeakObjectRef<>(goneHandle);
            REQUIRE(value.targets.TryPushBack(WeakObjectRef<WeakTarget>(heldHandle)));
            REQUIRE(value.targets.TryPushBack(WeakObjectRef<WeakTarget>(aliveHandle)));
        });

        Kill(objects, gone);
        CHECK(objects.InspectLifecycle(access, goneHandle).Error() == ErrorCode::StaleHandle);
        const ObjectHandle holdHandles[] = {heldHandle};
        auto hold = objects.HoldSlots(access, Span<const ObjectHandle>(holdHandles, 1));
        REQUIRE(hold);
        Kill(objects, held);
        CHECK(objects.Stats().heldSlots == 1);

        Recorder recorder;
        auto saved = SaveImporting(allocator, objects, holder.Handle(), &recorder);
        REQUIRE(saved);
        CHECK(recorder.askedCount == 0);
        CHECK(recorder.count == 0);
        const Span<const GraphExternal> externals = saved.Value().Externals();
        REQUIRE(externals.Size() == 3);
        // slot 순서는 encode 순서를 따르므로 대상 handle로 찾는다.
        const auto find = [&](ObjectHandle target) noexcept -> const GraphExternal* {
            for (const GraphExternal& external : externals) {
                if (external.target == target) {
                    return &external;
                }
            }

            return nullptr;
        };
        const GraphExternal* aliveImport = find(aliveHandle);
        const GraphExternal* goneImport = find(goneHandle);
        const GraphExternal* heldImport = find(heldHandle);
        REQUIRE(aliveImport != nullptr && goneImport != nullptr && heldImport != nullptr);
        CHECK(aliveImport->type == TypeIdOf<WeakTarget>());
        CHECK(aliveImport->occurrences == 2);
        CHECK(goneImport->type == TypeId{});
        CHECK(heldImport->type == TypeId{});
        for (const GraphExternal& external : externals) {
            CHECK(external.weakOnly);
            CHECK(!external.required);
        }

        Array<ObjectHandle> imports = TargetsOf(allocator, saved.Value());
        ObjectGraphLoadOptions options;
        options.imports = imports.View();
        auto loaded =
            LoadObjectGraph(allocator, objects, types, access, saved.Value().Bytes(), options);
        REQUIRE(loaded);
        const ObjectHandle copy = loaded.Value().Handle();
        With(objects, copy, [&](WeakHolder& value) noexcept {
            CHECK(value.target.Handle() == aliveHandle);
            CHECK(value.any.Handle() == goneHandle);
            REQUIRE(value.targets.Size() == 2);
            CHECK(value.targets[0].Handle() == heldHandle);
            CHECK(value.targets[1].Handle() == aliveHandle);
            CHECK(!value.targets[0].TryPin(objects, access));
        });

        // 붙잡힌 대상을 되살리면 복원한 weak가 그 객체로 풀린다.
        ConstructionContext transaction(objects, access);
        REQUIRE(transaction.ReviveFrom(hold.Value()));
        auto revived =
            transaction.Create<WeakTarget>(TypeIdOf<WeakTarget>(), ObjectHandle{}, "Held");
        REQUIRE(revived);
        CHECK(revived.Value() == heldHandle);
        auto revivedRoot = transaction.Commit();
        REQUIRE(revivedRoot);
        With(objects, copy,
             [&](WeakHolder& value) noexcept { CHECK(value.targets[0].TryPin(objects, access)); });
    }

    CHECK(types.Shutdown());
    CHECK(allocator.Stats().liveAllocations == 0);
}

// weak import로만 들어온 slot을 강한 값이 처음 쓰면 Admit hook에 그 slot으로 묻는다(Import면 강한
// 출현이 되어 weakOnly가 꺼지고, Null이면 그 값만 null + 진단 value 1이고 slot은 weak 전용으로
// 남는다). weak 값은 묻지 않는다.
TEST(WeakExternalImport_StrongUseOfWeakSlotAsksAdmit) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x574549, 2});
        RootRef<WeakHolder> holder = New<WeakHolder>(objects);
        RootRef<WeakTarget> target = New<WeakTarget>(objects);
        With(objects, holder.Handle(), [&](WeakHolder& value) noexcept {
            value.target = WeakObjectRef<WeakTarget>(target.Handle());
        });
        SetStrong(objects, holder.Handle(), &WeakHolder::strong, target.Handle());

        const ExternalAdmission answers[] = {ExternalAdmission::Import, ExternalAdmission::Null};
        for (const ExternalAdmission answer : answers) {
            Recorder recorder;
            recorder.strongAnswer = answer;
            auto saved = SaveImporting(allocator, objects, holder.Handle(), &recorder);
            REQUIRE(saved);
            REQUIRE(recorder.askedCount == 1);
            CHECK(recorder.asked[0].target == target.Handle());
            CHECK(recorder.asked[0].slot == 1);
            CHECK(!recorder.asked[0].weak);
            const Span<const GraphExternal> externals = saved.Value().Externals();
            REQUIRE(externals.Size() == 1);
            if (answer == ExternalAdmission::Import) {
                CHECK(!externals[0].weakOnly);
                CHECK(externals[0].occurrences == 2);
                CHECK(recorder.count == 0);
            } else {
                CHECK(externals[0].weakOnly);
                CHECK(externals[0].occurrences == 1);
                CHECK(recorder.Count(FieldDiagnosticKind::ExternalReference, 1) == 1);
            }
        }
    }

    CHECK(types.Shutdown());
    CHECK(allocator.Stats().liveAllocations == 0);
}

// Import는 Include(weak 지연 덮어쓰기)·referencesOnly와 함께 InvalidArgument다.
TEST(WeakExternalImport_RejectsIncludeAndReferencesOnly) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x574549, 3});
        RootRef<WeakHolder> holder = New<WeakHolder>(objects);
        const ObjectHandle set[] = {holder.Handle()};
        ObjectGraphSaveOptions include;
        include.externals = GraphExternalPolicy::Include;
        include.weakExternals = GraphWeakExternalPolicy::Import;
        CHECK(SaveObjectGraphSet(allocator, objects, objects.OwnerAccess(),
                                 Span<const ObjectHandle>(set, 1), include)
                  .Error() == ErrorCode::InvalidArgument);
        ObjectGraphSaveOptions references;
        references.externals = GraphExternalPolicy::Admit;
        references.weakExternals = GraphWeakExternalPolicy::Import;
        references.referencesOnly = true;
        CHECK(SaveObjectGraphSet(allocator, objects, objects.OwnerAccess(),
                                 Span<const ObjectHandle>(set, 1), references)
                  .Error() == ErrorCode::InvalidArgument);
    }

    CHECK(types.Shutdown());
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 단계형 2b: weak 전용 import는 죽은 handle을 받아 그대로 쓰고, 강한 값이 쓰는 import는 생존
// 대상이어야 한다(StaleHandle). 다른 Registry의 handle은 weak 전용이어도 WrongContext다. 강한 값이
// 쓰는 타입 없는 import는 1단계 StaleHandle이다.
TEST(WeakExternalImport_StageAcceptsDeadWeakOnlyImports) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x574549, 4});
        ObjectRegistry other(allocator, types, {0x574549, 5});
        RootRef<WeakHolder> holder = New<WeakHolder>(objects);
        RootRef<WeakTarget> weakTarget = New<WeakTarget>(objects);
        RootRef<WeakTarget> strongTarget = New<WeakTarget>(objects);
        RootRef<WeakTarget> foreign = New<WeakTarget>(other);
        const ObjectHandle weakHandle = weakTarget.Handle();
        With(objects, holder.Handle(), [&](WeakHolder& value) noexcept {
            value.target = WeakObjectRef<WeakTarget>(weakHandle);
        });
        SetStrong(objects, holder.Handle(), &WeakHolder::strong, strongTarget.Handle());
        Recorder recorder;
        auto saved = SaveImporting(allocator, objects, holder.Handle(), &recorder);
        REQUIRE(saved);
        const Span<const GraphExternal> externals = saved.Value().Externals();
        REQUIRE(externals.Size() == 2);
        // slot 순서는 encode 순서를 따르므로 대상 handle로 weak 전용 slot을 찾는다.
        const usize weakSlot = externals[0].target == weakHandle ? 0 : 1;
        const usize strongSlot = 1 - weakSlot;
        REQUIRE(externals[weakSlot].target == weakHandle);
        REQUIRE(externals[strongSlot].target == strongTarget.Handle());
        CHECK(externals[weakSlot].weakOnly);
        CHECK(!externals[strongSlot].weakOnly);
        const TypeId importTypes[] = {externals[0].type, externals[1].type};
        Kill(objects, weakTarget);

        // imports는 slot 순서다(weak 전용 slot엔 handle, 강한 slot엔 대상).
        const auto ordered = [&](ObjectHandle weak, ObjectHandle strong, ObjectHandle(&out)[2]) {
            out[weakSlot] = weak;
            out[strongSlot] = strong;
        };
        RootRef<Object> loaded;
        ObjectHandle deadWeak[2];
        ordered(weakHandle, strongTarget.Handle(), deadWeak);
        REQUIRE(StageLoad(allocator, objects, types, saved.Value().Bytes(), importTypes, deadWeak,
                          loaded) == ErrorCode::None);
        With(objects, loaded.Handle(),
             [&](WeakHolder& value) noexcept { CHECK(value.target.Handle() == weakHandle); });

        ObjectHandle deadStrong[2];
        ordered(holder.Handle(), weakHandle, deadStrong);
        RootRef<Object> unused;
        CHECK(StageLoad(allocator, objects, types, saved.Value().Bytes(), importTypes, deadStrong,
                        unused) == ErrorCode::StaleHandle);
        ObjectHandle foreignWeak[2];
        ordered(foreign.Handle(), strongTarget.Handle(), foreignWeak);
        CHECK(StageLoad(allocator, objects, types, saved.Value().Bytes(), importTypes, foreignWeak,
                        unused) == ErrorCode::WrongContext);
        // 편의 복원도 같은 코드다(죽은 handle과 구별한다).
        ObjectGraphLoadOptions convenience;
        convenience.imports = Span<const ObjectHandle>(foreignWeak, 2);
        auto foreignLoad = LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(),
                                           saved.Value().Bytes(), Move(convenience));
        CHECK(foreignLoad.Error() == ErrorCode::WrongContext);
        TypeId untypedStrong[2];
        untypedStrong[weakSlot] = externals[weakSlot].type;
        untypedStrong[strongSlot] = TypeId{};
        CHECK(StageLoad(allocator, objects, types, saved.Value().Bytes(), untypedStrong, deadWeak,
                        unused) == ErrorCode::StaleHandle);
    }

    CHECK(types.Shutdown());
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 편의 복원의 importTypes(Docs/Design/Prefab/40-Pf10cPropagation.ko.md "import의 형"): 형을 준 null
// import는 빈 참조로 읽는다. 강한 값이 쓰는 자리는 필드와 맞는 형이 있어야 하고, weak만 쓰는 자리는
// 비워도 된다. null이 아닌 자리의 형은 보지 않는다. 수가 다르면 InvalidArgument다.
TEST(WeakExternalImport_TypedNullImportsLoadAsNull) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x574549, 6});
        RootRef<WeakHolder> holder = New<WeakHolder>(objects);
        RootRef<WeakTarget> weakTarget = New<WeakTarget>(objects);
        RootRef<WeakTarget> strongTarget = New<WeakTarget>(objects);
        const ObjectHandle weakHandle = weakTarget.Handle();
        const ObjectHandle strongHandle = strongTarget.Handle();
        With(objects, holder.Handle(), [&](WeakHolder& value) noexcept {
            value.target = WeakObjectRef<WeakTarget>(weakHandle);
        });
        SetStrong(objects, holder.Handle(), &WeakHolder::strong, strongHandle);
        Recorder recorder;
        auto saved = SaveImporting(allocator, objects, holder.Handle(), &recorder);
        REQUIRE(saved);
        const Span<const GraphExternal> externals = saved.Value().Externals();
        REQUIRE(externals.Size() == 2);
        const usize weakSlot = externals[0].target == weakHandle ? 0 : 1;
        const usize strongSlot = 1 - weakSlot;
        REQUIRE(externals[weakSlot].target == weakHandle);
        REQUIRE(externals[strongSlot].target == strongHandle);

        const TypeId known = TypeIdOf<WeakTarget>();
        const TypeId other = TypeIdOf<WeakOther>();
        const TypeId unregistered{0x6f3a91c5d2e84b07ull, 0x9c5e27b1a4d8f360ull};
        struct Example {
            ObjectHandle weak;
            ObjectHandle strong;
            TypeId weakType;
            TypeId strongType;
            ErrorCode expected;
        };
        const Example examples[] = {
            // 둘 다 비움, weak만 비움, strong만 비움.
            {{}, {}, known, known, ErrorCode::None},
            {{}, strongHandle, known, known, ErrorCode::None},
            {weakHandle, {}, known, known, ErrorCode::None},
            // weak만 쓰는 자리는 형이 없어도 된다.
            {{}, {}, TypeId{}, known, ErrorCode::None},
            // 산 대상의 자리에 준 형은 보지 않는다.
            {weakHandle, strongHandle, other, unregistered, ErrorCode::None},
            // 강한 값이 쓰는 자리는 형이 있어야 하고, 필드와 맞고 등록된 것이어야 한다.
            {{}, {}, known, TypeId{}, ErrorCode::StaleHandle},
            {{}, {}, known, other, ErrorCode::TypeMismatch},
            {{}, {}, known, unregistered, ErrorCode::NotFound},
        };
        for (const Example& example : examples) {
            ObjectHandle imports[2];
            imports[weakSlot] = example.weak;
            imports[strongSlot] = example.strong;
            TypeId importTypes[2];
            importTypes[weakSlot] = example.weakType;
            importTypes[strongSlot] = example.strongType;
            ObjectGraphLoadOptions options;
            options.imports = imports;
            options.importTypes = importTypes;
            auto loaded = LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(),
                                          saved.Value().Bytes(), Move(options));
            if (example.expected != ErrorCode::None) {
                CHECK(loaded.Error() == example.expected);
                continue;
            }

            REQUIRE(loaded);
            With(objects, loaded.Value().Handle(), [&](WeakHolder& value) noexcept {
                CHECK(value.target.Handle() == example.weak);
                CHECK(value.strong.Handle() == example.strong);
            });
        }

        // 수가 다르면 내용을 보기 전에 거부한다. 형을 주지 않은 null import는 오류다.
        const ObjectHandle nulls[2] = {};
        const TypeId single[] = {known};
        ObjectGraphLoadOptions mismatched;
        mismatched.imports = nulls;
        mismatched.importTypes = single;
        CHECK(LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(),
                              saved.Value().Bytes(), Move(mismatched))
                  .Error() == ErrorCode::InvalidArgument);
        ObjectGraphLoadOptions untyped;
        untyped.imports = nulls;
        CHECK(!LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(),
                               saved.Value().Bytes(), Move(untyped)));
    }

    CHECK(types.Shutdown());
    CHECK(allocator.Stats().liveAllocations == 0);
}

// import 참조 수(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 W3): 노드 값 가운데 mask가
// 켠 외부 참조를 가리키는 값(강한·weak·배열 원소마다)을 센다. Validate 전·범위 밖 노드·길이 다른
// mask는 InvalidArgument다.
TEST(ObjectGraph_CountImportReferences) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x574549, 5});
        RootRef<WeakHolder> holder = New<WeakHolder>(objects);
        RootRef<WeakTarget> first = New<WeakTarget>(objects);
        RootRef<WeakTarget> second = New<WeakTarget>(objects);
        const ObjectHandle firstHandle = first.Handle();
        const ObjectHandle secondHandle = second.Handle();
        With(objects, holder.Handle(), [&](WeakHolder& value) noexcept {
            value.target = WeakObjectRef<WeakTarget>(firstHandle);
            value.any = WeakObjectRef<>(secondHandle);
            REQUIRE(value.targets.TryPushBack(WeakObjectRef<WeakTarget>(secondHandle)));
            REQUIRE(value.targets.TryPushBack(WeakObjectRef<WeakTarget>(firstHandle)));
        });
        SetStrong(objects, holder.Handle(), &WeakHolder::strong, firstHandle);

        Recorder recorder;
        recorder.strongAnswer = ExternalAdmission::Import;
        auto saved = SaveImporting(allocator, objects, holder.Handle(), &recorder);
        REQUIRE(saved);
        const Span<const GraphExternal> externals = saved.Value().Externals();
        REQUIRE(externals.Size() == 2);
        const usize firstSlot = externals[0].target == firstHandle ? 0 : 1;
        const usize secondSlot = 1 - firstSlot;
        REQUIRE(externals[secondSlot].target == secondHandle);
        const TypeId importTypes[] = {externals[0].type, externals[1].type};

        ObjectGraphLoadOptions options;
        ObjectGraphStage stage(allocator, objects, types, objects.OwnerAccess(), options);
        const uint8 none[] = {0, 0};
        CHECK(stage.CountImportReferences(0, none).Error() == ErrorCode::InvalidArgument);
        ObjectGraphInput input;
        input.bytes = saved.Value().Bytes();
        input.importTypes = importTypes;
        REQUIRE(stage.Validate(input));

        uint8 firstOnly[2] = {};
        firstOnly[firstSlot] = 1;
        uint8 secondOnly[2] = {};
        secondOnly[secondSlot] = 1;
        const uint8 both[] = {1, 1};
        // first: 강한 strong·weak target·targets[1], second: weak any·targets[0].
        CHECK(stage.CountImportReferences(0, none).Value() == 0);
        CHECK(stage.CountImportReferences(0, firstOnly).Value() == 3);
        CHECK(stage.CountImportReferences(0, secondOnly).Value() == 2);
        CHECK(stage.CountImportReferences(0, both).Value() == 5);
        const uint8 shortMask[] = {1};
        CHECK(stage.CountImportReferences(0, shortMask).Error() == ErrorCode::InvalidArgument);
        CHECK(stage.CountImportReferences(1, both).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(types.Shutdown());
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 외부 참조 수 읽기(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 W5): header의 import
// slot 수를 registry 없이 낸다. 외부가 없으면 0, 잘린 byte는 CorruptData, 외부 수 상한을 넘으면
// CapacityExceeded, 상한 자체가 형식 한도를 넘으면 InvalidArgument다.
TEST(ObjectGraph_ReadExternalCount) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x574549, 6});
        RootRef<WeakHolder> holder = New<WeakHolder>(objects);
        RootRef<WeakTarget> first = New<WeakTarget>(objects);
        RootRef<WeakTarget> second = New<WeakTarget>(objects);
        const ObjectHandle firstHandle = first.Handle();
        const ObjectHandle secondHandle = second.Handle();
        With(objects, holder.Handle(), [&](WeakHolder& value) noexcept {
            value.target = WeakObjectRef<WeakTarget>(firstHandle);
            value.any = WeakObjectRef<>(secondHandle);
        });

        Recorder recorder;
        auto saved = SaveImporting(allocator, objects, holder.Handle(), &recorder);
        REQUIRE(saved);
        REQUIRE(saved.Value().Externals().Size() == 2);
        const Span<const uint8> bytes = saved.Value().Bytes();
        const ObjectGraphLimits limits;
        auto counted = ReadGraphExternalCount(allocator, bytes, limits);
        REQUIRE(counted);
        CHECK(counted.Value() == 2);

        CHECK(ReadGraphExternalCount(allocator, bytes.Slice(0, bytes.Size() - 1), limits).Error() ==
              ErrorCode::CorruptData);
        ObjectGraphLimits tight = limits;
        tight.maxExternalReferences = 1;
        CHECK(ReadGraphExternalCount(allocator, bytes, tight).Error() ==
              ErrorCode::CapacityExceeded);
        ObjectGraphLimits wide = limits;
        wide.maxExternalReferences = GraphExternalReferenceBit;
        CHECK(ReadGraphExternalCount(allocator, bytes, wide).Error() == ErrorCode::InvalidArgument);

        // 외부 없는 graph는 0이다.
        With(objects, holder.Handle(), [&](WeakHolder& value) noexcept {
            value.target = WeakObjectRef<WeakTarget>();
            value.any = WeakObjectRef<>();
        });
        auto plain = SaveImporting(allocator, objects, holder.Handle(), &recorder);
        REQUIRE(plain);
        auto none = ReadGraphExternalCount(allocator, plain.Value().Bytes(), limits);
        REQUIRE(none);
        CHECK(none.Value() == 0);
    }

    CHECK(types.Shutdown());
    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace weak_external_import_graph_tests_file
