#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelEmbed.h>
#include <World/LevelScript.generated.h>
#include <World/LevelTransform.h>
#include <World/Private/LevelStripAccess.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <WorldTestFixtures/LevelScriptFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨 인스턴스 굽기의 두 단계 시험이다(Docs/Design/WorldStreaming 3.8절): 바깥 레벨에서 인스턴스
// Actor를 빼며 붙어 있던 Component의 자리를 지키고, 안쪽 레벨의 Actor·배치·행을 편입과 같은 자리
// 규칙으로 바깥 레벨 끝에 합친다. 거부는 두 Level을 그대로 둔다.
namespace rocks::level_embed_tests_file {

using world_fixture::PlainLevelScript;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SavePlacement;

namespace {

// 같은 World에 만든 두 레벨과, 한 임시 Registry에 편입하지 않은 채 읽은 사본이다.
struct EmbedFixture {
    EmbedFixture() noexcept
        : types(allocator), modules(types, allocator),
          scratch(allocator, types, ContextId{0x4c454d42ull, 2}), access(scratch.OwnerAccess()),
          left(allocator) {
        ready = RegisterWorldTypes(modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk() && Open();
    }

    ~EmbedFixture() {
        outer.Reset();
        inner.Reset();
        CHECK(scratch.Shutdown(access));
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Open() noexcept {
        WorldDesc desc;
        desc.name = "LevelEmbed";
        desc.kind = WorldKind::Editor;
        desc.context = {0x4c454d42ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        auto first = world->CreateLevel("Outer");
        auto second = world->CreateLevel("Inner");
        if (!first || !second) {
            return false;
        }

        outerSource = first.Value();
        innerSource = second.Value();
        return true;
    }

    // 점수가 score인 SaveActor를 location에 만들고 그 root를 돌려준다(실패하면 null).
    ObjectHandle Spawn(ObjectHandle level, int32 score, const Vec3d& location) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<SaveActor>(params);
        if (!actor) {
            return {};
        }

        auto root = world->AddComponent<SaveComponent>(actor.Value());
        Transform relative;
        relative.translation = location;
        const bool made =
            root &&
            world->With<SaveActor>(actor.Value(),
                                   [&](SaveActor& value) noexcept {
                                       value.score = score;
                                       return value.SetRootComponent(root.Value());
                                   }) &&
            world->With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
                return value.SetRelativeTransform(relative);
            });
        return made ? root.Value() : ObjectHandle{};
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        return world
            ->With<SceneComponent>(
                child, [&](SceneComponent& value) noexcept { return value.AttachTo(parent); })
            .IsOk();
    }

    bool SetPlacements(ObjectHandle level, int32 first, int32 count) noexcept {
        Array<InstancedStruct<>> placements(allocator);
        for (int32 index = 0; index < count; ++index) {
            InstancedStruct<> element;
            if (!element.Emplace<SavePlacement>(types, allocator)) {
                return false;
            }

            element.Get<SavePlacement>()->value = first + index;
            if (!placements.TryPushBack(Move(element))) {
                return false;
            }
        }

        return world->SetLevelPlacements(level, Move(placements)).IsOk();
    }

    bool Detach() noexcept {
        return DetachOne(outerSource, outer) && DetachOne(innerSource, inner);
    }

    bool DetachOne(ObjectHandle level, RootRef<Object>& out) noexcept {
        auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), level);
        if (!bytes) {
            return false;
        }

        auto loaded = LoadObjectGraph(allocator, scratch, types, access, bytes.Value().View());
        if (!loaded) {
            return false;
        }

        out = Move(loaded.Value());
        return true;
    }

    template <class T>
    T* Get(ObjectHandle handle) noexcept {
        auto borrowed = scratch.Resolve<T>(access, handle);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // level에서 점수가 score인 Actor다.
    ObjectHandle ActorOf(ObjectHandle level, int32 score) noexcept {
        ObjectAccessScope scope(access);
        const Level* value = Get<Level>(level);
        for (const ObjectHandle actor : value->Actors()) {
            const SaveActor* saved = Get<SaveActor>(actor);
            if (saved != nullptr && saved->score == score) {
                return actor;
            }
        }

        return {};
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        ObjectAccessScope scope(access);
        const Actor* value = Get<Actor>(actor);
        return value != nullptr ? detail::LevelStripAccess::Root(*value) : ObjectHandle{};
    }

    // actor root의 저장 자리다.
    Transform RelativeOf(ObjectHandle actor) noexcept {
        ObjectAccessScope scope(access);
        const SceneComponent* root = Get<SceneComponent>(RootOf(actor));
        return root != nullptr ? detail::LevelStripAccess::Relative(*root) : Transform{};
    }

    bool HasParent(ObjectHandle actor) noexcept {
        ObjectAccessScope scope(access);
        const SceneComponent* root = Get<SceneComponent>(RootOf(actor));
        return root != nullptr && !detail::LevelStripAccess::AttachParent(*root).IsNull();
    }

    // level의 SaveActor 점수가 순서대로 expected이고 배치 값이 순서대로 placements인지다.
    bool Holds(ObjectHandle level, Span<const int32> expected,
               Span<const int32> placements) noexcept {
        ObjectAccessScope scope(access);
        const Level* value = Get<Level>(level);
        usize at = 0;
        for (const ObjectHandle actor : value->Actors()) {
            const SaveActor* saved = Get<SaveActor>(actor);
            if (saved == nullptr) {
                continue;
            }

            if (at >= expected.Size() || saved->score != expected[at]) {
                return false;
            }

            ++at;
        }

        if (at != expected.Size() || value->Placements().Size() != placements.Size()) {
            return false;
        }

        for (usize index = 0; index < placements.Size(); ++index) {
            if (value->Placements()[index].Get<SavePlacement>()->value != placements[index]) {
                return false;
            }
        }

        return true;
    }

    bool AddRow(ObjectHandle level, ObjectHandle referrer) noexcept {
        ObjectAccessScope scope(access);
        LevelExpandedReference row(allocator);
        row.referrer = WeakObjectRef<Object>(referrer);
        return detail::LevelStripAccess::References(*Get<Level>(level))
            .TryPushBack(Move(row))
            .IsOk();
    }

    // level의 행이 참조하는 객체가 순서대로 expected인지다.
    bool HasRows(ObjectHandle level, Span<const ObjectHandle> expected) noexcept {
        ObjectAccessScope scope(access);
        const Span<const LevelExpandedReference> rows = Get<Level>(level)->ExpandedReferences();
        if (rows.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < rows.Size(); ++index) {
            if (!(rows[index].referrer.Handle() == expected[index])) {
                return false;
            }
        }

        return true;
    }

    Result<void> Remove(Span<const EmbeddedLevelActor> actors) noexcept {
        return RemoveEmbeddedLevelActors(scratch, access, outer.Handle(), actors);
    }

    Result<void> Merge(const Transform& transform) noexcept {
        return MergeEmbeddedLevel(scratch, access, outer.Handle(), inner.Handle(), transform, left);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    ObjectHandle outerSource;
    ObjectHandle innerSource;
    ObjectRegistry scratch;
    const ObjectAccessContext access;
    RootRef<Object> outer;
    RootRef<Object> inner;
    // 합치기가 옮기지 않은 Actor다.
    Array<ObjectHandle> left;
    bool ready = false;
};

// 성분이 bit까지 같은지다(합치기는 편입과 같은 함수를 한 번 부르므로 오차가 없다).
bool Same(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

// 회전과 비균등 scale이 함께 있는 자리다(행렬 곱이면 결과가 다르다).
Transform TiltedPlace() noexcept {
    Transform place;
    place.translation = Vec3d(1000.0, -200.0, 50.0);
    place.rotation = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>);
    place.scale = Vec3d(2.0, 1.0, 0.5);
    return place;
}

} // namespace

// 안쪽 레벨의 Actor·배치·행이 순서대로 바깥 레벨 끝에 든다. 부모 없는 Component는 모든 성분이,
// 부모 있는 Component는 absolute 성분만 옮겨진다. WorldSettings와 레벨 스크립트는 남고 left에 든다.
TEST(LevelEmbed_MergesLevelAtTransform) {
    EmbedFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.Spawn(fixture.outerSource, 1, Vec3d(5.0, 0.0, 0.0)).IsNull());
    const ObjectHandle parent = fixture.Spawn(fixture.innerSource, 11, Vec3d(100.0, 20.0, 0.0));
    const ObjectHandle child = fixture.Spawn(fixture.innerSource, 12, Vec3d(10.0, 0.0, 0.0));
    const ObjectHandle fixedChild = fixture.Spawn(fixture.innerSource, 13, Vec3d(7.0, 0.0, 0.0));
    REQUIRE(!parent.IsNull() && !child.IsNull() && !fixedChild.IsNull());
    REQUIRE(fixture.Attach(child, parent) && fixture.Attach(fixedChild, parent));
    REQUIRE(fixture.world->With<SceneComponent>(fixedChild, [](SceneComponent& value) noexcept {
        return value.SetAbsolute(true, false, false);
    }));
    REQUIRE(fixture.world->SetLevelScript(fixture.innerSource,
                                          ClassRef<LevelScript>::Of<LevelScript>()));
    REQUIRE(fixture.SetPlacements(fixture.outerSource, 1, 1) &&
            fixture.SetPlacements(fixture.innerSource, 21, 2));
    REQUIRE(fixture.Detach());
    const ObjectHandle outer = fixture.outer.Handle();
    const ObjectHandle inner = fixture.inner.Handle();
    const ObjectHandle outerActor = fixture.ActorOf(outer, 1);
    const ObjectHandle first = fixture.ActorOf(inner, 11);
    const ObjectHandle second = fixture.ActorOf(inner, 12);
    const ObjectHandle third = fixture.ActorOf(inner, 13);
    REQUIRE(!outerActor.IsNull() && !first.IsNull() && !second.IsNull() && !third.IsNull());
    ObjectHandle script;
    {
        ObjectAccessScope scope(fixture.access);
        script = fixture.Get<Level>(inner)->LevelScriptActor();
    }

    REQUIRE(!script.IsNull());
    const ObjectHandle firstRoot = fixture.RootOf(first);
    REQUIRE(fixture.AddRow(outer, outerActor) && fixture.AddRow(inner, firstRoot) &&
            fixture.AddRow(inner, script) && fixture.AddRow(inner, second));
    const Transform outerBefore = fixture.RelativeOf(outerActor);
    const Transform firstBefore = fixture.RelativeOf(first);
    const Transform secondBefore = fixture.RelativeOf(second);
    const Transform thirdBefore = fixture.RelativeOf(third);

    const Transform place = TiltedPlace();
    REQUIRE(fixture.Merge(place));
    const int32 scores[] = {1, 11, 12, 13};
    const int32 placements[] = {1, 21, 22};
    CHECK(fixture.Holds(outer, scores, placements));
    CHECK(fixture.Holds(inner, {}, {}));
    const ObjectHandle rows[] = {outerActor, firstRoot, second};
    CHECK(fixture.HasRows(outer, rows));
    CHECK(fixture.HasRows(inner, {}));
    CHECK(Same(fixture.RelativeOf(outerActor), outerBefore));
    CHECK(Same(fixture.RelativeOf(first),
               ApplyLevelTransformTo(place, firstBefore, LevelTransformParts::All())));
    CHECK(Same(fixture.RelativeOf(second), secondBefore));
    CHECK(Same(fixture.RelativeOf(third),
               ApplyLevelTransformTo(place, thirdBefore, LevelTransformParts{true, false, false})));
    CHECK(fixture.HasParent(second) && fixture.HasParent(third));
    // 안쪽 레벨의 WorldSettings와 스크립트다.
    REQUIRE(fixture.left.Size() == 2);
    CHECK(fixture.left[0] == script || fixture.left[1] == script);
}

// 인스턴스 Actor를 빼면 root에 붙어 있던 Component가 레벨 좌표의 자리를 지키며 떨어지고, 그 Actor
// 아래의 행이 사라진다. absolute 성분은 이미 레벨 값이라 그대로다. 나머지 부착은 그대로다.
TEST(LevelEmbed_RemovesInstanceActors) {
    EmbedFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle instance = fixture.Spawn(fixture.outerSource, 1, Vec3d(50.0, 0.0, 0.0));
    const ObjectHandle child = fixture.Spawn(fixture.outerSource, 2, Vec3d(10.0, 0.0, 0.0));
    const ObjectHandle fixedChild = fixture.Spawn(fixture.outerSource, 3, Vec3d(7.0, 8.0, 0.0));
    const ObjectHandle grandChild = fixture.Spawn(fixture.outerSource, 4, Vec3d(1.0, 0.0, 0.0));
    REQUIRE(!instance.IsNull() && !child.IsNull() && !fixedChild.IsNull() && !grandChild.IsNull());
    REQUIRE(fixture.Attach(child, instance) && fixture.Attach(fixedChild, instance) &&
            fixture.Attach(grandChild, child));
    REQUIRE(fixture.world->With<SceneComponent>(fixedChild, [](SceneComponent& value) noexcept {
        return value.SetAbsolute(true, false, false);
    }));
    REQUIRE(fixture.world->With<SceneComponent>(instance, [](SceneComponent& value) noexcept {
        return value.SetRelativeTransform(TiltedPlace());
    }));
    REQUIRE(fixture.SetPlacements(fixture.outerSource, 1, 2) && fixture.Detach());
    const ObjectHandle outer = fixture.outer.Handle();
    const ObjectHandle removed = fixture.ActorOf(outer, 1);
    const ObjectHandle second = fixture.ActorOf(outer, 2);
    const ObjectHandle third = fixture.ActorOf(outer, 3);
    const ObjectHandle fourth = fixture.ActorOf(outer, 4);
    REQUIRE(fixture.AddRow(outer, fixture.RootOf(removed)) && fixture.AddRow(outer, third));
    const Transform secondBefore = fixture.RelativeOf(second);
    const Transform thirdBefore = fixture.RelativeOf(third);
    const Transform fourthBefore = fixture.RelativeOf(fourth);

    const EmbeddedLevelActor placed[] = {{removed, TiltedPlace()}};
    REQUIRE(fixture.Remove(placed));
    const int32 scores[] = {2, 3, 4};
    const int32 placements[] = {1, 2};
    CHECK(fixture.Holds(outer, scores, placements));
    const ObjectHandle rows[] = {third};
    CHECK(fixture.HasRows(outer, rows));
    CHECK(!fixture.HasParent(second) && !fixture.HasParent(third) && fixture.HasParent(fourth));
    CHECK(Same(fixture.RelativeOf(second),
               ApplyLevelTransformTo(TiltedPlace(), secondBefore, LevelTransformParts::All())));
    CHECK(Same(
        fixture.RelativeOf(third),
        ApplyLevelTransformTo(TiltedPlace(), thirdBefore, LevelTransformParts{false, true, true})));
    CHECK(Same(fixture.RelativeOf(fourth), fourthBefore));

    // 뺄 것이 없으면 아무것도 바뀌지 않는다.
    REQUIRE(fixture.Remove({}));
    CHECK(fixture.Holds(outer, scores, placements));
    CHECK(fixture.HasRows(outer, rows));
}

// 거부는 레벨을 그대로 둔다.
// 안쪽 레벨 스크립트에 붙은 Component는 자리를 줄 곳이 없어 합치기를 거부한다. 두 Level은 그대로다.
TEST(LevelEmbed_RefusesAttachmentToInnerScript) {
    EmbedFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle child = fixture.Spawn(fixture.innerSource, 11, Vec3d(10.0, 0.0, 0.0));
    REQUIRE(!child.IsNull());
    auto script = fixture.world->SetLevelScript(fixture.innerSource,
                                                ClassRef<LevelScript>::Of<PlainLevelScript>());
    REQUIRE(script);
    auto root = fixture.world->AddComponent<SaveComponent>(script.Value());
    REQUIRE(root);
    REQUIRE(fixture.world->With<Actor>(script.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(root.Value());
    }));
    REQUIRE(fixture.Attach(child, root.Value()));
    REQUIRE(fixture.Detach());
    const ObjectHandle actor = fixture.ActorOf(fixture.inner.Handle(), 11);
    REQUIRE(!actor.IsNull());
    const Transform before = fixture.RelativeOf(actor);
    CHECK(fixture.Merge(TiltedPlace()).Error() == ErrorCode::Unsupported);
    CHECK(fixture.left.IsEmpty());
    CHECK(fixture.ActorOf(fixture.inner.Handle(), 11) == actor);
    CHECK(fixture.ActorOf(fixture.outer.Handle(), 11).IsNull());
    CHECK(Same(fixture.RelativeOf(actor), before));
}

TEST(LevelEmbed_Refusals) {
    EmbedFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle instance = fixture.Spawn(fixture.outerSource, 1, Vec3d(50.0, 0.0, 0.0));
    const ObjectHandle child = fixture.Spawn(fixture.outerSource, 2, Vec3d(10.0, 0.0, 0.0));
    REQUIRE(!instance.IsNull() && !child.IsNull());
    REQUIRE(fixture.world->With<SceneComponent>(child, [&](SceneComponent& value) noexcept {
        return value.AttachTo(instance, AttachmentRules::KeepRelativeTransform(), "Hand");
    }));
    REQUIRE(fixture.world->SetLevelScript(fixture.outerSource,
                                          ClassRef<LevelScript>::Of<LevelScript>()));
    REQUIRE(!fixture.Spawn(fixture.innerSource, 11, Vec3d(1.0, 0.0, 0.0)).IsNull());
    REQUIRE(fixture.Detach());
    const ObjectHandle outer = fixture.outer.Handle();
    const ObjectHandle inner = fixture.inner.Handle();
    const ObjectHandle first = fixture.ActorOf(outer, 1);
    const ObjectHandle second = fixture.ActorOf(outer, 2);
    ObjectHandle script;
    {
        ObjectAccessScope scope(fixture.access);
        script = fixture.Get<Level>(outer)->LevelScriptActor();
    }

    Transform flat;
    flat.scale = Vec3d(1.0, 1.0, 0.0);
    const Transform place = TiltedPlace();
    const EmbeddedLevelActor nullActor[] = {{ObjectHandle{}, place}};
    const EmbeddedLevelActor scriptActor[] = {{script, place}};
    const EmbeddedLevelActor otherLevel[] = {{fixture.ActorOf(inner, 11), place}};
    const EmbeddedLevelActor twice[] = {{second, place}, {second, place}};
    const EmbeddedLevelActor flatActor[] = {{second, flat}};
    const Span<const EmbeddedLevelActor> invalid[] = {nullActor, scriptActor, otherLevel, twice,
                                                      flatActor};
    for (const Span<const EmbeddedLevelActor>& actors : invalid) {
        CHECK(fixture.Remove(actors).Error() == ErrorCode::InvalidArgument);
    }

    // socket에 붙은 Component의 자리는 쿠킹이 계산할 수 없다.
    Transform own;
    own.translation = Vec3d(50.0, 0.0, 0.0);
    const EmbeddedLevelActor held[] = {{first, own}};
    CHECK(fixture.Remove(held).Error() == ErrorCode::Unsupported);
    // 부모 없는 root의 자리가 저장이 적은 값과 다르다(낡은 행).
    const EmbeddedLevelActor moved[] = {{first, place}};
    CHECK(fixture.Remove(moved).Error() == ErrorCode::CorruptData);
    const int32 outerScores[] = {1, 2};
    const int32 innerScores[] = {11};
    CHECK(fixture.Holds(outer, outerScores, {}));
    CHECK(fixture.HasParent(second));

    CHECK(fixture.Merge(flat).Error() == ErrorCode::InvalidArgument);
    CHECK(MergeEmbeddedLevel(fixture.scratch, fixture.access, outer, outer, place, fixture.left)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(MergeEmbeddedLevel(fixture.scratch, fixture.access, outer, first, place, fixture.left)
              .Error() == ErrorCode::TypeMismatch);
    CHECK(MergeEmbeddedLevel(fixture.world->Objects(), fixture.world->Access(), fixture.outerSource,
                             fixture.innerSource, place, fixture.left)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.left.IsEmpty());
    CHECK(fixture.Holds(outer, outerScores, {}));
    CHECK(fixture.Holds(inner, innerScores, {}));
}

} // namespace rocks::level_embed_tests_file
