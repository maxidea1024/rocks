#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 본문 해석의 노드 삭제 표지와 적용 뒤 콜백 시험이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.5절
// PF4b — WorldBodyLoadOptions::skipNodes·afterApply). 건너뛴 Component는 소유 Actor 목록에 null로
// 남지 않고(RestoreDeclaredSubobjectList가 뺀다 — World 편입의 null 정리 0개), 그것을 가리키던 값은
// null이다. afterApply는 필드 적용 뒤·Required 검사 전에 staged 객체로 불리고(콜백이 채운
// Required 값은 진단되지 않는다) 실패하면 그 오류로 해석이 실패한다.
using namespace rocks;
using world_fixture::NeedyActor;
using world_fixture::NeedyComponent;
using world_fixture::SaveComponent;
namespace world_body_skip_nodes_tests_file {

namespace {

// RequiredMissing 진단을 센다(실패로 바꾸지 않는다).
class RequiredCounter final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        missing += diagnostic.kind == FieldDiagnosticKind::RequiredMissing ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 missing = 0;
};

// 시험 타입을 등록한 World 하나다.
struct SkipWorld {
    explicit SkipWorld(uint64 context) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     RegisterLevelAssetsTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "WorldBodySkipNodes";
        desc.context = {0x57534bull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        ready = registered && world.Get() != nullptr && world->Initialize().IsOk();
    }

    ~SkipWorld() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // owner의 ObjectRef 필드 member를 target으로 둔다.
    template <class T, class Target>
    bool SetLink(ObjectHandle owner, ObjectRef<Target> T::* member, ObjectHandle target) noexcept {
        ObjectRegistry& registry = world->Objects();
        const ObjectAccessContext access = world->Access();
        auto borrowed = registry.ResolveForWrite<T>(access, owner);
        if (!borrowed) {
            return false;
        }

        auto pointer = borrowed.Value().Get();
        return pointer &&
               registry.SetReference(access, owner, pointer.Value()->*member, target).IsOk();
    }

    // body의 마지막 SaveComponent 노드 번호다(graph 요약 — 없으면 objectCount).
    usize LastSaveComponent(const LevelBodyEncodeResult& body) noexcept {
        return LastNode(body, TypeIdOf<SaveComponent>(), false);
    }

    // body에서 타입이 type이고 선언 subobject 여부가 declared인 마지막 노드 번호다(graph 요약 —
    // 없으면 objectCount).
    usize LastNode(const LevelBodyEncodeResult& body, TypeId type, bool declared) noexcept {
        ObjectGraphLoadOptions options;
        options.limits = MakeLevelGraphLimits();
        ObjectGraphStage stage(allocator, world->Objects(), types, world->Access(), options);
        ObjectGraphInput input;
        input.bytes = body.bytes.View();
        if (!stage.Validate(input)) {
            return body.description.objectCount;
        }

        usize found = body.description.objectCount;
        for (usize node = 0; node < stage.NodeCount(); ++node) {
            auto summary = stage.NodeSummary(node);
            if (summary && summary.Value().type == type &&
                summary.Value().declaredSubobject == declared) {
                found = node;
            }
        }

        return found;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    bool ready = false;
    UniquePtr<World> world;
};

WorldBodyTables Tables(const LevelBodyEncodeResult& body) noexcept {
    return WorldBodyTables{body.description.types.View(), body.description.subobjects.View()};
}

// target에 body를 skip 표지·options로 편입한다.
Result<LevelAdoption> Adopt(SkipWorld& target, const LevelBodyEncodeResult& body,
                            WorldBodyLoadOptions options) noexcept {
    options.configuration = ClassDefaultsConfiguration::Editor;
    auto stage = BeginLevelBody(target.allocator, target.world->Objects(), target.types,
                                target.world->Access(), body.bytes.View(), Tables(body), options);
    if (!stage) {
        return Result<LevelAdoption>::Failure(stage.Error());
    }

    if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
        return Result<LevelAdoption>::Failure(valid.Error());
    }

    return AdoptLevelBody(target.allocator, *target.world, *stage.Value());
}

// afterApply 기록이다.
struct AfterApplyRecord {
    usize removedNode = 0;
    bool removedWasNull = false;
    uint32 calls = 0;
    bool fail = false;
};

// staged NeedyComponent의 needed를 자기 자신으로 채운다(fail이면 Unsupported).
Result<void> FillNeeded(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                        void* user) noexcept {
    auto& record = *static_cast<AfterApplyRecord*>(user);
    ++record.calls;
    record.removedWasNull = record.removedNode < nodes.Size() && nodes[record.removedNode].IsNull();
    if (record.fail) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (const ObjectHandle node : nodes) {
        if (node.IsNull()) {
            continue;
        }

        auto component = transaction.GetForWrite<NeedyComponent>(node);
        if (!component) {
            continue;
        }

        // 필드 적용이 끝났으므로 저장된 값(삭제한 노드 — null)이 이미 들어 있다.
        if (!component.Value()->needed.Handle().IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return transaction.SetReference(node, component.Value()->needed, node);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace

// 건너뛴 Component(Actor의 둘째 SaveComponent)는 소유 목록에 null로 남지 않는다: 편입의 null 정리가
// 0개이고 남은 Component는 하나이며, 서로 가리키던 sibling은 null이다. 길이가 다른 표지는
// InvalidArgument다.
TEST(WorldBody_SkippedComponentLeavesNoNullInList) {
    SkipWorld source(1);
    REQUIRE(source.ready);
    auto level = source.world->CreateLevel("Prune");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto actor = source.world->SpawnActor<Actor>(params);
    REQUIRE(actor);
    auto first = source.world->AddComponent<SaveComponent>(actor.Value());
    auto second = source.world->AddComponent<SaveComponent>(actor.Value());
    REQUIRE(first && second);
    REQUIRE(source.SetLink(first.Value(), &SaveComponent::sibling, second.Value()));
    REQUIRE(source.SetLink(second.Value(), &SaveComponent::sibling, first.Value()));
    LevelBodyEncodeResult body(source.allocator);
    REQUIRE(EncodeLevelBody(source.allocator, source.world->Objects(), source.types,
                            source.world->Access(), level.Value(), LevelSaveConfig::Editor, body));
    const usize removed = source.LastSaveComponent(body);
    REQUIRE(removed < body.description.objectCount);

    Array<uint8> skip(source.allocator);
    REQUIRE(skip.TryResize(body.description.objectCount));
    skip[removed] = 1;

    // 길이가 노드 수와 다르면 InvalidArgument다.
    {
        SkipWorld target(2);
        REQUIRE(target.ready);
        WorldBodyLoadOptions options;
        options.skipNodes = skip.View().Left(skip.Size() - 1);
        CHECK(Adopt(target, body, options).Error() == ErrorCode::InvalidArgument);
    }

    SkipWorld target(3);
    REQUIRE(target.ready);
    RequiredCounter counter;
    WorldBodyLoadOptions options;
    options.skipNodes = skip.View();
    options.hooks = &counter;
    auto adopted = Adopt(target, body, options);
    REQUIRE(adopted);
    CHECK(adopted.Value().actors == 1 && adopted.Value().droppedEntries == 0);
    CHECK(counter.missing == 0);
    usize components = 0;
    ObjectHandle kept{};
    target.world->ForEachActor([&](ObjectHandle each) noexcept {
        (void)target.world->With<Actor>(each, [&](Actor& value) noexcept {
            components = value.Components().Size();
            kept = components == 1 ? value.Components()[0] : ObjectHandle{};
            return true;
        });
    });
    CHECK(components == 1);
    REQUIRE(!kept.IsNull());
    auto unlinked = target.world->With<SaveComponent>(
        kept, [](SaveComponent& value) noexcept { return value.sibling.Handle().IsNull(); });
    CHECK(unlinked && unlinked.Value());
}

// afterApply: 삭제한 Component를 Required로 가리키던 선언 Component는 적용 뒤 null이고, 콜백이
// 채우면 Required 진단이 없다(콜백 없이는 하나). 콜백이 받은 노드의 삭제 자리는 null이고, 콜백이
// 실패하면 그 오류로 편입이 실패한다.
TEST(WorldBody_AfterApplyBeforeRequiredCheck) {
    SkipWorld source(4);
    REQUIRE(source.ready);
    auto level = source.world->CreateLevel("Needy");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto needy = source.world->SpawnActor<NeedyActor>(params);
    REQUIRE(needy);
    auto extra = source.world->AddComponent<SaveComponent>(needy.Value());
    REQUIRE(extra);
    ObjectHandle component{};
    REQUIRE(source.world->With<NeedyActor>(needy.Value(), [&](NeedyActor& value) noexcept {
        component = value.needy.Handle();
        return true;
    }));
    REQUIRE(!component.IsNull());
    REQUIRE(source.SetLink(component, &NeedyComponent::needed, extra.Value()));
    LevelBodyEncodeResult body(source.allocator);
    REQUIRE(EncodeLevelBody(source.allocator, source.world->Objects(), source.types,
                            source.world->Access(), level.Value(), LevelSaveConfig::Editor, body));
    const usize removed = source.LastSaveComponent(body);
    REQUIRE(removed < body.description.objectCount);
    Array<uint8> skip(source.allocator);
    REQUIRE(skip.TryResize(body.description.objectCount));
    skip[removed] = 1;

    // 콜백 없이: 삭제는 Required로 번지지 않아 NeedyActor가 남고 needed null이 진단된다.
    {
        SkipWorld target(5);
        REQUIRE(target.ready);
        RequiredCounter counter;
        WorldBodyLoadOptions options;
        options.skipNodes = skip.View();
        options.hooks = &counter;
        auto adopted = Adopt(target, body, options);
        REQUIRE(adopted);
        CHECK(adopted.Value().actors == 1);
        CHECK(counter.missing == 1);
    }

    // 콜백이 채우면 진단이 없고 값이 남는다.
    {
        SkipWorld target(6);
        REQUIRE(target.ready);
        RequiredCounter counter;
        AfterApplyRecord record;
        record.removedNode = removed;
        WorldBodyLoadOptions options;
        options.skipNodes = skip.View();
        options.hooks = &counter;
        options.afterApply = &FillNeeded;
        options.afterApplyUser = &record;
        auto adopted = Adopt(target, body, options);
        REQUIRE(adopted);
        CHECK(record.calls == 1 && record.removedWasNull);
        CHECK(counter.missing == 0);
        ObjectHandle part{};
        target.world->ForEachActor([&](ObjectHandle each) noexcept {
            (void)target.world->With<NeedyActor>(each, [&](NeedyActor& value) noexcept {
                part = value.needy.Handle();
                return true;
            });
        });
        REQUIRE(!part.IsNull());
        auto filled = target.world->With<NeedyComponent>(
            part, [&](NeedyComponent& value) noexcept { return value.needed.Handle() == part; });
        CHECK(filled && filled.Value());
    }

    // 콜백 실패는 그 오류다.
    {
        SkipWorld target(7);
        REQUIRE(target.ready);
        AfterApplyRecord record;
        record.removedNode = removed;
        record.fail = true;
        WorldBodyLoadOptions options;
        options.skipNodes = skip.View();
        options.afterApply = &FillNeeded;
        options.afterApplyUser = &record;
        CHECK(Adopt(target, body, options).Error() == ErrorCode::Unsupported);
        CHECK(record.calls == 1);
    }

    // 선언 subobject를 가진 NeedyActor를 지우면 그 선언 Component(Outer 자손 — 타입 표 행은 쓰이지
    // 않는다)와 추가 Component도 빠지고 본문은 손상 없이 열린다. 선언 Component 노드를 직접
    // 표지하면 본문 손상이 아니라 InvalidArgument다.
    const usize actorNode = source.LastNode(body, TypeIdOf<NeedyActor>(), false);
    const usize declaredNode = source.LastNode(body, TypeIdOf<NeedyComponent>(), true);
    REQUIRE(actorNode < body.description.objectCount &&
            declaredNode < body.description.objectCount);
    {
        Array<uint8> owner(source.allocator);
        REQUIRE(owner.TryResize(body.description.objectCount));
        owner[actorNode] = 1;
        SkipWorld target(8);
        REQUIRE(target.ready);
        AssetDiagnosticCode diagnostic = AssetDiagnosticCode::None;
        WorldBodyLoadOptions options;
        options.skipNodes = owner.View();
        options.diagnostic = &diagnostic;
        auto adopted = Adopt(target, body, options);
        REQUIRE(adopted);
        CHECK(adopted.Value().actors == 0 && diagnostic == AssetDiagnosticCode::None);
    }

    {
        Array<uint8> direct(source.allocator);
        REQUIRE(direct.TryResize(body.description.objectCount));
        direct[declaredNode] = 1;
        SkipWorld target(9);
        REQUIRE(target.ready);
        AssetDiagnosticCode diagnostic = AssetDiagnosticCode::None;
        WorldBodyLoadOptions options;
        options.skipNodes = direct.View();
        options.diagnostic = &diagnostic;
        CHECK(Adopt(target, body, options).Error() == ErrorCode::InvalidArgument);
        CHECK(diagnostic == AssetDiagnosticCode::None);
    }
}

} // namespace world_body_skip_nodes_tests_file
