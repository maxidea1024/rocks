#include <Base/Compiler.h>

#include <PlumeTestFixtures/PlumeScriptTestEnv.h>

#include <Base/InitializerList.h>
#include <Meta/GeneratedType.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <PlumeTools/PlumeSystemAssembly.h>
#include <TestSupport/Test.h>

// PU6e2 시스템 에셋 조립 함수 시험이다(Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md
// 10.20.3절 PUD452): inner 이미터·버전·렌더러를 찾거나 만들고(다시 부르면 같은 객체), 렌더러
// 목록과 슬롯을 통째로 바꾸고, 잘못된 설명은 슬롯을 건드리지 않는다.
namespace rocks::plume_tools_test {

namespace {

namespace pct = plume_compiler_test;

constexpr Guid AssemblyVersionId{0x504c41534d424c59ull, 1};
constexpr Guid AssemblySlotA{0x504c41534d424c59ull, 0x10};
constexpr Guid AssemblySlotB{0x504c41534d424c59ull, 0x11};

template <class T>
T& AssemblyAt(pct::ScriptEnv& env, ObjectHandle handle) noexcept {
    auto borrow = env.objects.Resolve<T>(env.objects.OwnerAccess(), handle);
    pct::Need(static_cast<bool>(borrow), "object was not resolved");
    auto pointer = borrow.Value().Get();
    pct::Need(static_cast<bool>(pointer), "object was not read");
    return *pointer.Value();
}

} // namespace

// 이미터·버전을 만들고 버전 목록·노출 버전·버전 id를 둔다. 다시 부르면 같은 객체를 쓴다.
TEST(PlumeSystemAssembly_InnerEmitter) {
    pct::ScriptEnv env;
    const auto access = env.objects.OwnerAccess();
    auto system = env.objects.NewObject<PlumeSystem>(access, TypeIdOf<PlumeSystem>());
    REQUIRE(system);
    const ObjectHandle systemHandle = system.Value().Handle();
    const auto none =
        EnsurePlumeInnerEmitter(env.objects, access, systemHandle, "Sprites", "V1", Guid{});
    CHECK((!none && none.Error() == ErrorCode::InvalidArgument));
    auto first = EnsurePlumeInnerEmitter(env.objects, access, systemHandle, "Sprites", "V1",
                                         AssemblyVersionId);
    REQUIRE(first);
    const PlumeEmitter& emitter = AssemblyAt<PlumeEmitter>(env, first.Value().emitter);
    REQUIRE(emitter.versions.Size() == 1);
    CHECK(emitter.versions[0] == first.Value().version);
    CHECK(emitter.exposedVersion == AssemblyVersionId);
    CHECK(AssemblyAt<PlumeEmitterVersion>(env, first.Value().version).version.id ==
          AssemblyVersionId);
    auto again = EnsurePlumeInnerEmitter(env.objects, access, systemHandle, "Sprites", "V1",
                                         AssemblyVersionId);
    REQUIRE(again);
    CHECK(again.Value().emitter == first.Value().emitter);
    CHECK(again.Value().version == first.Value().version);
    CHECK(AssemblyAt<PlumeEmitter>(env, first.Value().emitter).versions.Size() == 1);
}

// 렌더러는 이름으로 찾거나 만들고, 다른 타입의 같은 이름은 TypeMismatch, 목록은 차례대로 바뀐다.
TEST(PlumeSystemAssembly_Renderers) {
    pct::ScriptEnv env;
    const auto access = env.objects.OwnerAccess();
    auto system = env.objects.NewObject<PlumeSystem>(access, TypeIdOf<PlumeSystem>());
    REQUIRE(system);
    auto objects = EnsurePlumeInnerEmitter(env.objects, access, system.Value().Handle(), "Sprites",
                                           "V1", AssemblyVersionId);
    REQUIRE(objects);
    const ObjectHandle version = objects.Value().version;
    auto sprite = EnsurePlumeRenderer(env.objects, access, version,
                                      TypeIdOf<PlumeSpriteRendererProperties>(), "Sprite");
    auto mesh = EnsurePlumeRenderer(env.objects, access, version,
                                    TypeIdOf<PlumeMeshRendererProperties>(), "Mesh");
    REQUIRE((sprite && mesh));
    auto same = EnsurePlumeRenderer(env.objects, access, version,
                                    TypeIdOf<PlumeSpriteRendererProperties>(), "Sprite");
    REQUIRE(same);
    CHECK(same.Value() == sprite.Value());
    const auto wrong = EnsurePlumeRenderer(env.objects, access, version,
                                           TypeIdOf<PlumeMeshRendererProperties>(), "Sprite");
    CHECK((!wrong && wrong.Error() == ErrorCode::TypeMismatch));
    const auto notRenderer =
        EnsurePlumeRenderer(env.objects, access, version, TypeIdOf<PlumeEmitter>(), "Other");
    CHECK(!notRenderer);

    const ObjectHandle order[] = {mesh.Value(), sprite.Value()};
    REQUIRE(AssignPlumeRenderers(env.objects, access, version, Span<const ObjectHandle>(order)));
    const PlumeEmitterVersion& value = AssemblyAt<PlumeEmitterVersion>(env, version);
    REQUIRE(value.renderers.Size() == 2);
    CHECK(value.renderers[0] == mesh.Value());
    CHECK(value.renderers[1] == sprite.Value());
    const ObjectHandle single[] = {sprite.Value()};
    REQUIRE(AssignPlumeRenderers(env.objects, access, version, Span<const ObjectHandle>(single)));
    CHECK(AssemblyAt<PlumeEmitterVersion>(env, version).renderers.Size() == 1);
}

// 슬롯은 통째로 바뀌고, 빈 이름·null id·같은 id 둘은 InvalidArgument이며 슬롯이 그대로다.
TEST(PlumeSystemAssembly_Slots) {
    pct::ScriptEnv env;
    const auto access = env.objects.OwnerAccess();
    auto system = env.objects.NewObject<PlumeSystem>(access, TypeIdOf<PlumeSystem>());
    REQUIRE(system);
    const ObjectHandle systemHandle = system.Value().Handle();
    auto a =
        EnsurePlumeInnerEmitter(env.objects, access, systemHandle, "A", "V1", AssemblyVersionId);
    auto b =
        EnsurePlumeInnerEmitter(env.objects, access, systemHandle, "B", "V1", AssemblyVersionId);
    REQUIRE((a && b));
    const PlumeEmitterSlotSpec two[] = {{AssemblySlotA, "A", a.Value().emitter, AssemblyVersionId},
                                        {AssemblySlotB, "B", b.Value().emitter, Guid{}}};
    REQUIRE(AssignPlumeEmitterSlots(env.objects, access, env.names, systemHandle,
                                    Span<const PlumeEmitterSlotSpec>(two)));
    {
        const PlumeSystem& value = AssemblyAt<PlumeSystem>(env, systemHandle);
        REQUIRE(value.emitters.Size() == 2);
        CHECK(value.emitters[0].id == AssemblySlotA);
        CHECK(value.emitters[0].name == env.Intern("A"));
        CHECK(value.emitters[0].emitter.Handle() == a.Value().emitter);
        CHECK(value.emitters[0].emitterVersion == AssemblyVersionId);
        CHECK(value.emitters[0].enabled);
        CHECK(value.emitters[1].emitter.Handle() == b.Value().emitter);
        CHECK(value.emitters[1].emitterVersion == Guid{});
    }

    const PlumeEmitterSlotSpec twice[] = {{AssemblySlotA, "A", a.Value().emitter, Guid{}},
                                          {AssemblySlotA, "B", b.Value().emitter, Guid{}}};
    const PlumeEmitterSlotSpec unnamed[] = {{AssemblySlotA, "", a.Value().emitter, Guid{}}};
    const PlumeEmitterSlotSpec noId[] = {{Guid{}, "A", a.Value().emitter, Guid{}}};
    for (const Span<const PlumeEmitterSlotSpec> bad :
         {Span<const PlumeEmitterSlotSpec>(twice), Span<const PlumeEmitterSlotSpec>(unnamed),
          Span<const PlumeEmitterSlotSpec>(noId)}) {
        const auto rejected =
            AssignPlumeEmitterSlots(env.objects, access, env.names, systemHandle, bad);
        CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));
        CHECK(AssemblyAt<PlumeSystem>(env, systemHandle).emitters.Size() == 2);
    }

    const PlumeEmitterSlotSpec one[] = {{AssemblySlotB, "B", b.Value().emitter, Guid{}}};
    REQUIRE(AssignPlumeEmitterSlots(env.objects, access, env.names, systemHandle,
                                    Span<const PlumeEmitterSlotSpec>(one)));
    const PlumeSystem& value = AssemblyAt<PlumeSystem>(env, systemHandle);
    REQUIRE(value.emitters.Size() == 1);
    CHECK(value.emitters[0].id == AssemblySlotB);
}

} // namespace rocks::plume_tools_test
