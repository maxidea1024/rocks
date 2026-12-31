#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldBody/WorldBody.h>
#include <WorldTestFixtures/ExpandedReferenceFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 본문 해석 단계 나누기·외부 참조 시험이다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절
// W1–W4 — 프리팹 부분 그래프의 선행). 한 transaction에 올린 두 본문이 서로를 강한·weak import로
// 가리키면 Create 둘 → Apply(상대 handle) → Required 뒤 서로의 새 객체를 가리킨다. 나눈 단계는
// StageWorldBodyObjects와 같은 결과이고 순서 어김은 InvalidArgument로 transaction을 고정한다.
// WorldBody는 World에 기대지 않지만 시험 객체로 World 타입과 WorldTestFixtures를 쓰므로 LevelAssets
// 시험에 둔다.
using namespace rocks;
using world_fixture::ExpandedReferenceProbe;
using world_fixture::NeedyComponent;
using world_fixture::SaveComponent;
namespace world_body_import_tests_file {

namespace {

constexpr ContextId SourceContext{0x574249ull, 1};
constexpr ContextId TargetContext{0x574249ull, 2};

struct BodyTypes {
    BodyTypes() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     RegisterLevelAssetsTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
    }

    ~BodyTypes() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

// 집합 밖 강한 참조 대상이 other에 있으면 Import, 아니면 Reject다. weak(Default 정책에서만
// 묻는다)는 Null이다.
class AdmitOther final : public FieldCodecHooks {
public:
    explicit AdmitOther(Span<const ObjectHandle> other) noexcept : other_(other) {
    }

    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo& info) noexcept override {
        if (info.weak) {
            return Result<ExternalAdmission>::Success(ExternalAdmission::Null);
        }

        for (const ObjectHandle handle : other_) {
            if (handle == info.target) {
                return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
            }
        }

        return Result<ExternalAdmission>::Success(ExternalAdmission::Reject);
    }

private:
    Span<const ObjectHandle> other_;
};

// 시험 본문 한도다(레벨 한도에 외부 참조를 허락한다 — 레벨 본문은 외부 참조 0).
constexpr uint32 TestMaxImports = 16;

ObjectGraphLimits ImportLimits() noexcept {
    ObjectGraphLimits limits = MakeLevelGraphLimits();
    limits.maxExternalReferences = TestMaxImports;
    return limits;
}

// Required 실효 값이 null이면 해석을 실패시킨다(프리팹 spawn의 Required 규칙과 같다).
class RejectRequired final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (diagnostic.kind == FieldDiagnosticKind::RequiredMissing) {
            ++missing;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<void>::Success();
    }

    uint32 missing = 0;
};

// 두 본문 장면이다. A = {actorA, partA, probeA, needyA}, B = {actorB, partB, spareB}. partA.sibling
// → partB(강한), partB.sibling → partA(강한, 반대 방향), probeA.single → spareB(weak 전용),
// needyA.needed → actorB(Required 강한).
struct CrossScene {
    explicit CrossScene(BodyTypes& fixture) noexcept
        : bodyA(fixture.allocator), bodyB(fixture.allocator) {
        ObjectRegistry source(fixture.allocator, fixture.types, SourceContext);
        const ObjectAccessContext access = source.OwnerAccess();
        encoded = Build(fixture, source, access);
        encoded = source.Shutdown(access).IsOk() && encoded;
    }

    bool Build(BodyTypes& fixture, ObjectRegistry& source,
               const ObjectAccessContext& access) noexcept {
        auto actorA = source.NewObject<Actor>(access, GeneratedType<Actor>::Id());
        auto actorB = source.NewObject<Actor>(access, GeneratedType<Actor>::Id());
        if (!actorA || !actorB) {
            return false;
        }

        auto partA = source.NewObject<SaveComponent>(access, GeneratedType<SaveComponent>::Id(),
                                                     actorA.Value().Handle(), "PartA");
        auto probeA = source.NewObject<ExpandedReferenceProbe>(
            access, GeneratedType<ExpandedReferenceProbe>::Id(), actorA.Value().Handle(), "ProbeA");
        auto needyA = source.NewObject<NeedyComponent>(access, GeneratedType<NeedyComponent>::Id(),
                                                       actorA.Value().Handle(), "NeedyA");
        auto partB = source.NewObject<SaveComponent>(access, GeneratedType<SaveComponent>::Id(),
                                                     actorB.Value().Handle(), "PartB");
        auto spareB = source.NewObject<SaveComponent>(access, GeneratedType<SaveComponent>::Id(),
                                                      actorB.Value().Handle(), "SpareB");
        if (!partA || !probeA || !needyA || !partB || !spareB) {
            return false;
        }

        rootsA[0] = actorA.Value().Handle();
        rootsA[1] = partA.Value().Handle();
        rootsA[2] = probeA.Value().Handle();
        rootsA[3] = needyA.Value().Handle();
        rootsB[0] = actorB.Value().Handle();
        rootsB[1] = partB.Value().Handle();
        rootsB[2] = spareB.Value().Handle();
        bool written = Write<SaveComponent>(source, access, rootsA[1], [&](SaveComponent& part) {
            return source.SetReference(access, rootsA[1], part.sibling, rootsB[1]).IsOk() &&
                   part.values.TryPushBack(7).IsOk();
        });
        written = written && Write<SaveComponent>(source, access, rootsB[1], [&](SaveComponent& p) {
                      return source.SetReference(access, rootsB[1], p.sibling, rootsA[1]).IsOk();
                  });
        written = written && Write<ExpandedReferenceProbe>(
                                 source, access, rootsA[2], [&](ExpandedReferenceProbe& probe) {
                                     probe.single = WeakObjectRef<Object>(rootsB[2]);
                                     return true;
                                 });
        written =
            written && Write<NeedyComponent>(source, access, rootsA[3], [&](NeedyComponent& n) {
                return source.SetReference(access, rootsA[3], n.needed, rootsB[0]).IsOk();
            });
        if (!written) {
            return false;
        }

        AdmitOther admitB(rootsB);
        AdmitOther admitA(rootsA);
        WorldBodyEncodeOptions options;
        options.limits = ImportLimits();
        options.nodes = WorldBodyNodePolicy::Fixed;
        options.weakExternals = GraphWeakExternalPolicy::Import;
        options.hooks = &admitB;
        if (!EncodeWorldBody(fixture.allocator, source, fixture.types, access, rootsA, options,
                             bodyA)) {
            return false;
        }

        options.hooks = &admitA;
        if (!EncodeWorldBody(fixture.allocator, source, fixture.types, access, rootsB, options,
                             bodyB)) {
            return false;
        }

        // 외부 대상 → 상대 집합 위치다(Fixed는 노드 순서 = roots 순서).
        return MapImports(bodyA, rootsB, importsOfA) && MapImports(bodyB, rootsA, importsOfB);
    }

    template <class T, class Fn>
    static bool Write(ObjectRegistry& source, const ObjectAccessContext& access,
                      ObjectHandle handle, Fn&& fn) noexcept {
        auto borrowed = source.ResolveForWrite<T>(access, handle);
        if (!borrowed) {
            return false;
        }

        auto pointer = borrowed.Value().Get();
        return pointer && fn(*pointer.Value());
    }

    static bool MapImports(const WorldBodyEncodeResult& body, Span<const ObjectHandle> other,
                           usize (&out)[4]) noexcept {
        if (body.externals.Size() > 4) {
            return false;
        }

        for (usize slot = 0; slot < body.externals.Size(); ++slot) {
            out[slot] = other.Size();
            for (usize index = 0; index < other.Size(); ++index) {
                if (other[index] == body.externals[slot].target) {
                    out[slot] = index;
                }
            }

            if (out[slot] == other.Size()) {
                return false;
            }
        }

        return true;
    }

    ObjectHandle rootsA[4] = {};
    ObjectHandle rootsB[3] = {};
    WorldBodyEncodeResult bodyA;
    WorldBodyEncodeResult bodyB;
    usize importsOfA[4] = {};
    usize importsOfB[4] = {};
    bool encoded = false;
};

// 외부 참조 없는 본문이다(Default 정책): Actor + SaveComponent(values {3, 4}) + probe(single → 집합
// 밖 Actor weak — Null이라 0). encode 결과 externals는 빈다.
bool EncodeLonely(BodyTypes& fixture, WorldBodyEncodeResult& out) noexcept {
    ObjectRegistry source(fixture.allocator, fixture.types, SourceContext);
    const ObjectAccessContext access = source.OwnerAccess();
    bool encoded = false;
    {
        auto actor = source.NewObject<Actor>(access, GeneratedType<Actor>::Id());
        auto other = source.NewObject<Actor>(access, GeneratedType<Actor>::Id());
        if (actor && other) {
            auto part = source.NewObject<SaveComponent>(access, GeneratedType<SaveComponent>::Id(),
                                                        actor.Value().Handle(), "Part");
            auto probe = source.NewObject<ExpandedReferenceProbe>(
                access, GeneratedType<ExpandedReferenceProbe>::Id(), actor.Value().Handle(),
                "Probe");
            const ObjectHandle outside = other.Value().Handle();
            encoded =
                part && probe &&
                CrossScene::Write<SaveComponent>(source, access, part.Value().Handle(),
                                                 [&](SaveComponent& value) {
                                                     return value.values.TryPushBack(3).IsOk() &&
                                                            value.values.TryPushBack(4).IsOk();
                                                 }) &&
                CrossScene::Write<ExpandedReferenceProbe>(
                    source, access, probe.Value().Handle(), [&](ExpandedReferenceProbe& value) {
                        value.single = WeakObjectRef<Object>(outside);
                        return true;
                    });
            if (encoded) {
                const ObjectHandle roots[] = {actor.Value().Handle(), part.Value().Handle(),
                                              probe.Value().Handle()};
                AdmitOther admit({});
                WorldBodyEncodeOptions options;
                options.limits = ImportLimits();
                options.nodes = WorldBodyNodePolicy::Fixed;
                options.hooks = &admit;
                encoded = EncodeWorldBody(fixture.allocator, source, fixture.types, access, roots,
                                          options, out)
                              .IsOk();
            }
        }
    }

    return source.Shutdown(access).IsOk() && encoded;
}

// 외부 대상 선언 타입이다(encode 결과 externals 순).
Array<TypeId> ImportTypes(Allocator& allocator, const WorldBodyEncodeResult& body) noexcept {
    Array<TypeId> out(allocator);
    for (const GraphExternal& external : body.externals) {
        CHECK(out.TryPushBack(external.type).IsOk());
    }

    return out;
}

WorldBodyLoadOptions LoadOptions(Span<const TypeId> importTypes,
                                 FieldCodecHooks* hooks = nullptr) noexcept {
    WorldBodyLoadOptions options;
    options.limits = ImportLimits();
    options.configuration = ClassDefaultsConfiguration::Editor;
    options.importTypes = importTypes;
    options.hooks = hooks;
    return options;
}

Result<UniquePtr<WorldBodyStage>> BeginValidated(BodyTypes& fixture, ObjectRegistry& target,
                                                 const WorldBodyEncodeResult& body,
                                                 const WorldBodyLoadOptions& options) noexcept {
    const WorldBodyTables tables{body.description.types.View(), body.description.subobjects.View()};
    auto stage = BeginWorldBody(fixture.allocator, target, fixture.types, target.OwnerAccess(),
                                body.bytes.View(), tables, options);
    if (!stage) {
        return stage;
    }

    if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
        return Result<UniquePtr<WorldBodyStage>>::Failure(valid.Error());
    }

    return stage;
}

// 결과가 그 오류의 실패인지다.
bool FailsWith(const Result<void>& result, ErrorCode error) noexcept {
    return !result && result.Error() == error;
}

// afterApply 자리에서 실패한다(실패한 단계 뒤의 단계 거부 시험).
Result<void> FailAfterApply(ConstructionContext&, Span<const ObjectHandle>, void*) noexcept {
    return Result<void>::Failure(ErrorCode::Cancelled);
}

template <class T>
T* Read(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<T>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return nullptr;
    }

    auto pointer = borrow.Value().Get();
    return pointer ? pointer.Value() : nullptr;
}

} // namespace

// 두 본문이 서로를 가리킨다: 강한(양방향)·weak 전용·Required 강한 import가 같은 transaction의 상대
// 새 객체로 풀린다. externals는 slot 순 대상이고 weak 전용 대상만 weakOnly다. Required 자리에 null
// import를 주면 Required 거부로 transaction이 고정되고 아무것도 공개되지 않는다.
TEST(WorldBody_CrossGraphImports) {
    BodyTypes fixture;
    REQUIRE(fixture.registered);
    CrossScene scene(fixture);
    REQUIRE(scene.encoded);
    REQUIRE(scene.bodyA.externals.Size() == 3);
    REQUIRE(scene.bodyB.externals.Size() == 1);
    for (usize slot = 0; slot < scene.bodyA.externals.Size(); ++slot) {
        // spareB(위치 2)만 weak 전용이다.
        CHECK(scene.bodyA.externals[slot].weakOnly == (scene.importsOfA[slot] == 2));
    }

    CHECK(scene.importsOfB[0] == 1);
    const Array<TypeId> typesA = ImportTypes(fixture.allocator, scene.bodyA);
    const Array<TypeId> typesB = ImportTypes(fixture.allocator, scene.bodyB);
    {
        ObjectRegistry target(fixture.allocator, fixture.types, TargetContext);
        auto a = BeginValidated(fixture, target, scene.bodyA, LoadOptions(typesA.View()));
        auto b = BeginValidated(fixture, target, scene.bodyB, LoadOptions(typesB.View()));
        REQUIRE(a && b);
        ObjectHandle nodesA[4] = {};
        ObjectHandle nodesB[3] = {};
        RootRef<Object> held[2];
        {
            ConstructionContext transaction(target, target.OwnerAccess());
            auto createdA = CreateWorldBodyObjects(*a.Value(), transaction);
            auto createdB = CreateWorldBodyObjects(*b.Value(), transaction);
            REQUIRE(createdA && createdB);
            REQUIRE(createdA.Value().Size() == 4 && createdB.Value().Size() == 3);
            for (usize node = 0; node < 4; ++node) {
                nodesA[node] = createdA.Value()[node];
            }

            for (usize node = 0; node < 3; ++node) {
                nodesB[node] = createdB.Value()[node];
            }

            ObjectHandle importsA[3] = {};
            for (usize slot = 0; slot < 3; ++slot) {
                importsA[slot] = nodesB[scene.importsOfA[slot]];
            }

            const ObjectHandle importsB[] = {nodesA[scene.importsOfB[0]]};
            REQUIRE(ApplyWorldBodyFields(*a.Value(), transaction, importsA));
            REQUIRE(ApplyWorldBodyFields(*b.Value(), transaction, importsB));
            REQUIRE(CheckWorldBodyRequired(*a.Value(), transaction));
            REQUIRE(CheckWorldBodyRequired(*b.Value(), transaction));
            const ObjectHandle roots[] = {nodesA[0], nodesB[0]};
            REQUIRE(transaction.Commit(roots, Span<RootRef<Object>>(held, 2)));
        }

        REQUIRE(FinishWorldBodyCommit(*a.Value()));
        REQUIRE(FinishWorldBodyCommit(*b.Value()));
        SaveComponent* partA = Read<SaveComponent>(target, nodesA[1]);
        SaveComponent* partB = Read<SaveComponent>(target, nodesB[1]);
        ExpandedReferenceProbe* probeA = Read<ExpandedReferenceProbe>(target, nodesA[2]);
        NeedyComponent* needyA = Read<NeedyComponent>(target, nodesA[3]);
        REQUIRE(partA != nullptr && partB != nullptr && probeA != nullptr && needyA != nullptr);
        CHECK(partA->sibling.Handle() == nodesB[1]);
        CHECK(partB->sibling.Handle() == nodesA[1]);
        CHECK(probeA->single.Handle() == nodesB[2]);
        CHECK(needyA->needed.Handle() == nodesB[0]);
        REQUIRE(partA->values.Size() == 1);
        CHECK(partA->values[0] == 7);
        held[0].Reset();
        held[1].Reset();
        a.Value().Reset();
        b.Value().Reset();
        CHECK(target.Shutdown(target.OwnerAccess()));
    }

    {
        // Required 자리(needyA.needed → actorB)의 import를 null로 준다.
        ObjectRegistry target(fixture.allocator, fixture.types, TargetContext);
        RejectRequired reject;
        auto a = BeginValidated(fixture, target, scene.bodyA, LoadOptions(typesA.View(), &reject));
        REQUIRE(a);
        ConstructionContext transaction(target, target.OwnerAccess());
        auto created = CreateWorldBodyObjects(*a.Value(), transaction);
        REQUIRE(created);
        // 모든 import를 null(미해결)로 준다: 강한 sibling·weak는 null로 쓰이고 Required는 거부된다.
        ObjectHandle imports[3] = {};
        REQUIRE(ApplyWorldBodyFields(*a.Value(), transaction, imports));
        auto checked = CheckWorldBodyRequired(*a.Value(), transaction);
        CHECK(!checked);
        CHECK(reject.missing == 1);
        CHECK(!transaction.Commit());
        transaction.Rollback();
        a.Value().Reset();
        CHECK(target.Shutdown(target.OwnerAccess()));
    }
}

// 나눈 단계(Create → Apply → Required)는 StageWorldBodyObjects와 같은 객체·값이다. 순서 어김·두 번
// 부름은 InvalidArgument이고 transaction을 고정한다(Commit도 실패). 한 단계가 실패하면(imports 수
// 틀림·afterApply 실패) 그 뒤의 Required·Finish도 InvalidArgument다.
TEST(WorldBody_SplitStageMatchesStage) {
    BodyTypes fixture;
    REQUIRE(fixture.registered);
    CrossScene scene(fixture);
    REQUIRE(scene.encoded);
    // 외부 참조 없는 본문을 두 길에 올린다(StageWorldBodyObjects는 imports를 주지 않는다).
    WorldBodyEncodeResult lonely(fixture.allocator);
    REQUIRE(EncodeLonely(fixture, lonely));
    REQUIRE(lonely.externals.IsEmpty());
    const Array<TypeId> typesB = ImportTypes(fixture.allocator, scene.bodyB);
    ObjectRegistry target(fixture.allocator, fixture.types, TargetContext);
    {
        auto whole = BeginValidated(fixture, target, lonely, LoadOptions({}));
        auto split = BeginValidated(fixture, target, lonely, LoadOptions({}));
        REQUIRE(whole && split);
        RootRef<Object> held[2];
        ObjectHandle wholeNodes[3] = {};
        ObjectHandle splitNodes[3] = {};
        {
            ConstructionContext transaction(target, target.OwnerAccess());
            auto staged = StageWorldBodyObjects(*whole.Value(), transaction);
            REQUIRE(staged);
            auto created = CreateWorldBodyObjects(*split.Value(), transaction);
            REQUIRE(created);
            REQUIRE(ApplyWorldBodyFields(*split.Value(), transaction, {}));
            REQUIRE(CheckWorldBodyRequired(*split.Value(), transaction));
            for (usize node = 0; node < 3; ++node) {
                wholeNodes[node] = staged.Value()[node];
                splitNodes[node] = created.Value()[node];
            }

            const ObjectHandle roots[] = {wholeNodes[0], splitNodes[0]};
            REQUIRE(transaction.Commit(roots, Span<RootRef<Object>>(held, 2)));
        }

        REQUIRE(FinishWorldBodyCommit(*whole.Value()));
        REQUIRE(FinishWorldBodyCommit(*split.Value()));
        // 노드: 0 Actor, 1 Part(values {3, 4}), 2 Probe(single null).
        SaveComponent* left = Read<SaveComponent>(target, wholeNodes[1]);
        SaveComponent* right = Read<SaveComponent>(target, splitNodes[1]);
        REQUIRE(left != nullptr && right != nullptr);
        REQUIRE(left->values.Size() == 2 && right->values.Size() == 2);
        CHECK(left->values[0] == right->values[0] && left->values[1] == right->values[1]);
        CHECK(right->values[1] == 4);
        ExpandedReferenceProbe* leftProbe = Read<ExpandedReferenceProbe>(target, wholeNodes[2]);
        ExpandedReferenceProbe* rightProbe = Read<ExpandedReferenceProbe>(target, splitNodes[2]);
        REQUIRE(leftProbe != nullptr && rightProbe != nullptr);
        CHECK(leftProbe->single.Handle().IsNull() && rightProbe->single.Handle().IsNull());

        held[0].Reset();
        held[1].Reset();
    }

    // 순서 어김: Create 전 Apply·Required, Create 두 번, Apply 두 번, Required 두 번, Required 전
    // Finish.
    enum class Misuse : uint8 {
        ApplyFirst,
        RequiredFirst,
        CreateTwice,
        ApplyTwice,
        RequiredTwice
    };
    const Misuse cases[] = {Misuse::ApplyFirst, Misuse::RequiredFirst, Misuse::CreateTwice,
                            Misuse::ApplyTwice, Misuse::RequiredTwice};
    for (const Misuse misuse : cases) {
        auto stage = BeginValidated(fixture, target, scene.bodyB, LoadOptions(typesB.View()));
        REQUIRE(stage);
        WorldBodyStage& body = *stage.Value();
        const ObjectHandle none[] = {ObjectHandle{}};
        ConstructionContext transaction(target, target.OwnerAccess());
        Result<void> wrong = Result<void>::Success();
        switch (misuse) {
        case Misuse::ApplyFirst:
            wrong = ApplyWorldBodyFields(body, transaction, none);
            break;
        case Misuse::RequiredFirst:
            CHECK(!FinishWorldBodyCommit(body));
            wrong = CheckWorldBodyRequired(body, transaction);
            break;
        case Misuse::CreateTwice:
            REQUIRE(CreateWorldBodyObjects(body, transaction));
            wrong = Result<void>::Failure(CreateWorldBodyObjects(body, transaction).Error());
            break;
        case Misuse::ApplyTwice:
            REQUIRE(CreateWorldBodyObjects(body, transaction));
            REQUIRE(ApplyWorldBodyFields(body, transaction, none));
            CHECK(!FinishWorldBodyCommit(body));
            wrong = ApplyWorldBodyFields(body, transaction, none);
            break;
        case Misuse::RequiredTwice:
            REQUIRE(CreateWorldBodyObjects(body, transaction));
            REQUIRE(ApplyWorldBodyFields(body, transaction, none));
            REQUIRE(CheckWorldBodyRequired(body, transaction));
            wrong = CheckWorldBodyRequired(body, transaction);
            break;
        }

        CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
        CHECK(!transaction.Commit());
        transaction.Rollback();
    }

    {
        // Apply 실패(imports 수가 외부 수와 다름) 뒤의 Required·Finish.
        auto stage = BeginValidated(fixture, target, scene.bodyB, LoadOptions(typesB.View()));
        REQUIRE(stage);
        ConstructionContext transaction(target, target.OwnerAccess());
        REQUIRE(CreateWorldBodyObjects(*stage.Value(), transaction));
        CHECK(FailsWith(ApplyWorldBodyFields(*stage.Value(), transaction, {}),
                        ErrorCode::InvalidArgument));
        CHECK(FailsWith(CheckWorldBodyRequired(*stage.Value(), transaction),
                        ErrorCode::InvalidArgument));
        CHECK(FailsWith(FinishWorldBodyCommit(*stage.Value()), ErrorCode::InvalidArgument));
        CHECK(!transaction.Commit());
        transaction.Rollback();
    }

    {
        // afterApply 실패 뒤: graph 단계는 이미 Applied지만 Required·Finish는 거부된다.
        WorldBodyLoadOptions options = LoadOptions({});
        options.afterApply = FailAfterApply;
        auto stage = BeginValidated(fixture, target, lonely, options);
        REQUIRE(stage);
        ConstructionContext transaction(target, target.OwnerAccess());
        REQUIRE(CreateWorldBodyObjects(*stage.Value(), transaction));
        CHECK(
            FailsWith(ApplyWorldBodyFields(*stage.Value(), transaction, {}), ErrorCode::Cancelled));
        CHECK(FailsWith(CheckWorldBodyRequired(*stage.Value(), transaction),
                        ErrorCode::InvalidArgument));
        CHECK(FailsWith(FinishWorldBodyCommit(*stage.Value()), ErrorCode::InvalidArgument));
        CHECK(!transaction.Commit());
        transaction.Rollback();
    }

    CHECK(target.Shutdown(target.OwnerAccess()));
}

// import 타입: import 있는 본문은 importTypes가 없거나 길이가 다르면 Validate가 본문 손상
// (CorruptData·CorruptPackage)이고, 맞으면 지난다. 강한 값이 쓰는 import에 빈 TypeId(타입 없는
// import — weak 전용)를 주면 graph 계약대로 StaleHandle이다. import 수가 외부 수와 다르면 Apply가
// InvalidArgument다.
TEST(WorldBody_ImportTypesValidate) {
    BodyTypes fixture;
    REQUIRE(fixture.registered);
    CrossScene scene(fixture);
    REQUIRE(scene.encoded);
    const Array<TypeId> typesB = ImportTypes(fixture.allocator, scene.bodyB);
    ObjectRegistry target(fixture.allocator, fixture.types, TargetContext);
    {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyLoadOptions missing = LoadOptions({});
        missing.diagnostic = &code;
        auto stage = BeginValidated(fixture, target, scene.bodyB, missing);
        CHECK(!stage && stage.Error() == ErrorCode::CorruptData);
        CHECK(code == AssetDiagnosticCode::CorruptPackage);
        const TypeId two[] = {typesB[0], typesB[0]};
        AssetDiagnosticCode twoCode = AssetDiagnosticCode::None;
        WorldBodyLoadOptions twoOptions = LoadOptions(two);
        twoOptions.diagnostic = &twoCode;
        auto twoStage = BeginValidated(fixture, target, scene.bodyB, twoOptions);
        CHECK(!twoStage && twoStage.Error() == ErrorCode::CorruptData);
        CHECK(twoCode == AssetDiagnosticCode::CorruptPackage);
        const TypeId untyped[] = {TypeId{}};
        auto untypedStage = BeginValidated(fixture, target, scene.bodyB, LoadOptions(untyped));
        CHECK(!untypedStage && untypedStage.Error() == ErrorCode::StaleHandle);
    }

    {
        auto stage = BeginValidated(fixture, target, scene.bodyB, LoadOptions(typesB.View()));
        REQUIRE(stage);
        ConstructionContext transaction(target, target.OwnerAccess());
        REQUIRE(CreateWorldBodyObjects(*stage.Value(), transaction));
        auto applied = ApplyWorldBodyFields(*stage.Value(), transaction, {});
        CHECK(!applied && applied.Error() == ErrorCode::InvalidArgument);
        transaction.Rollback();
    }

    CHECK(target.Shutdown(target.OwnerAccess()));
}

// 인코딩 외부: Default 정책의 집합 밖 weak는 0으로 쓰여 외부가 없고(hook에 묻는 강한 Reject 대상이
// 없을 때), import 참조 수는 mask가 켠 외부를 가리키는 값을 센다.
TEST(WorldBody_EncodeExternalsInSlotOrder) {
    BodyTypes fixture;
    REQUIRE(fixture.registered);
    CrossScene scene(fixture);
    REQUIRE(scene.encoded);
    // A의 slot마다 대상 위치는 B 집합 안 서로 다른 노드다.
    CHECK(scene.importsOfA[0] != scene.importsOfA[1]);
    CHECK(scene.importsOfA[1] != scene.importsOfA[2]);
    CHECK(scene.importsOfA[0] != scene.importsOfA[2]);
    const Array<TypeId> typesA = ImportTypes(fixture.allocator, scene.bodyA);
    ObjectRegistry target(fixture.allocator, fixture.types, TargetContext);
    {
        auto stage = BeginValidated(fixture, target, scene.bodyA, LoadOptions(typesA.View()));
        REQUIRE(stage);
        // 노드: 0 actorA, 1 partA(→ partB), 2 probeA(→ spareB weak), 3 needyA(→ actorB).
        for (usize slot = 0; slot < 3; ++slot) {
            uint8 mask[3] = {};
            mask[slot] = 1;
            const usize referrer = scene.importsOfA[slot] == 1   ? 1
                                   : scene.importsOfA[slot] == 2 ? 2
                                                                 : 3;
            for (usize node = 0; node < 4; ++node) {
                auto count = CountWorldBodyImportReferences(*stage.Value(), node, mask);
                REQUIRE(count);
                CHECK(count.Value() == (node == referrer ? 1u : 0u));
            }
        }

        const uint8 shortMask[] = {1};
        CHECK(CountWorldBodyImportReferences(*stage.Value(), 1, shortMask).Error() ==
              ErrorCode::InvalidArgument);
    }

    // Default 정책: 집합 밖 weak(probe.single → 집합 밖 Actor)는 0이고 외부가 아니다.
    WorldBodyEncodeResult lonely(fixture.allocator);
    REQUIRE(EncodeLonely(fixture, lonely));
    CHECK(lonely.externals.IsEmpty());

    CHECK(target.Shutdown(target.OwnerAccess()));
}

// 인코딩 전에 회수된 weak 대상은 빈 TypeId·weakOnly 외부가 된다(E4 PrefabGraphImportNone이 기대는
// 경로). 그 본문은 Describe·Validate를 지나고, null import로 올리면 그 값이 null이다. Include
// 정책과 weak Import를 함께 주면 InvalidArgument다.
TEST(WorldBody_DeadWeakImport) {
    BodyTypes fixture;
    REQUIRE(fixture.registered);
    WorldBodyEncodeResult body(fixture.allocator);
    {
        ObjectRegistry source(fixture.allocator, fixture.types, SourceContext);
        const ObjectAccessContext access = source.OwnerAccess();
        {
            auto actor = source.NewObject<Actor>(access, GeneratedType<Actor>::Id());
            auto victim = source.NewObject<Actor>(access, GeneratedType<Actor>::Id());
            REQUIRE(actor && victim);
            auto probe = source.NewObject<ExpandedReferenceProbe>(
                access, GeneratedType<ExpandedReferenceProbe>::Id(), actor.Value().Handle(),
                "Probe");
            REQUIRE(probe);
            const ObjectHandle victimHandle = victim.Value().Handle();
            REQUIRE(CrossScene::Write<ExpandedReferenceProbe>(
                source, access, probe.Value().Handle(), [&](ExpandedReferenceProbe& value) {
                    value.single = WeakObjectRef<Object>(victimHandle);
                    return true;
                }));
            const ObjectHandle roots[] = {actor.Value().Handle(), probe.Value().Handle()};
            AdmitOther admit({});
            WorldBodyEncodeOptions options;
            options.limits = ImportLimits();
            options.nodes = WorldBodyNodePolicy::Include;
            options.weakExternals = GraphWeakExternalPolicy::Import;
            options.hooks = &admit;
            WorldBodyEncodeResult included(fixture.allocator);
            CHECK(FailsWith(EncodeWorldBody(fixture.allocator, source, fixture.types, access,
                                            Span<const ObjectHandle>(roots, 1), options, included),
                            ErrorCode::InvalidArgument));

            victim.Value().Reset();
            REQUIRE(source.RequestDestroy(access, victimHandle));
            REQUIRE(source.Collect(access));
            options.nodes = WorldBodyNodePolicy::Fixed;
            REQUIRE(EncodeWorldBody(fixture.allocator, source, fixture.types, access, roots,
                                    options, body));
        }

        CHECK(source.Shutdown(access));
    }

    REQUIRE(body.externals.Size() == 1);
    CHECK(body.externals[0].type == TypeId{});
    CHECK(body.externals[0].weakOnly);
    const TypeId importTypes[] = {TypeId{}};
    ObjectRegistry target(fixture.allocator, fixture.types, TargetContext);
    {
        auto stage = BeginValidated(fixture, target, body, LoadOptions(importTypes));
        REQUIRE(stage);
        ObjectHandle nodes[2] = {};
        RootRef<Object> held;
        {
            ConstructionContext transaction(target, target.OwnerAccess());
            auto created = CreateWorldBodyObjects(*stage.Value(), transaction);
            REQUIRE(created);
            REQUIRE(created.Value().Size() == 2);
            nodes[0] = created.Value()[0];
            nodes[1] = created.Value()[1];
            const ObjectHandle imports[] = {ObjectHandle{}};
            REQUIRE(ApplyWorldBodyFields(*stage.Value(), transaction, imports));
            REQUIRE(CheckWorldBodyRequired(*stage.Value(), transaction));
            const ObjectHandle roots[] = {nodes[0]};
            REQUIRE(transaction.Commit(roots, Span<RootRef<Object>>(&held, 1)));
        }

        REQUIRE(FinishWorldBodyCommit(*stage.Value()));
        ExpandedReferenceProbe* probe = Read<ExpandedReferenceProbe>(target, nodes[1]);
        REQUIRE(probe != nullptr);
        CHECK(probe->single.Handle().IsNull());
        held.Reset();
        stage.Value().Reset();
    }

    CHECK(target.Shutdown(target.OwnerAccess()));
}

} // namespace world_body_import_tests_file
