#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/ReclaimObserver.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// host instance 수명 hook(Docs/Design/ExternalFieldStorage.ko.md XF2 — XF-D6)의 시험이다: attach는
// 생성마다 한 번, release는 attach가 성공한 객체의 소멸 직전 정확히 한 번(GC 회수·생성 되돌리기·
// Registry 종료), 순서는 회수 관찰자 → release → 소멸자, attach 실패는 생성 실패(release 없음,
// 소멸자는 돈다), revision 교체는 붙음 여부와 hook 유무가 같아야 하고 release는 그때의 revision
// hook을 부른다.
using namespace rocks;
namespace external_instance_lifecycle_tests_file {

namespace {

// 가짜 host다(호출 횟수·마지막 handle·사건 순서 기록, attach 실패 주입).
struct HostLog {
    uint32 attaches = 0;
    uint32 releases = 0;
    ObjectHandle lastAttached{};
    ObjectHandle lastReleased{};
    ErrorCode failAttach = ErrorCode::None;
    // 있으면 attach 안에서 이 Registry를 불러 본다(처리 표시 아래 — Busy여야 한다).
    ObjectRegistry* probe = nullptr;
    ErrorCode probed = ErrorCode::None;
    char events[16] = {};
    usize eventCount = 0;

    void Add(char event) noexcept {
        if (eventCount < sizeof(events) - 1) {
            events[eventCount++] = event;
        }
    }

    bool EventsAre(const char* expected) const noexcept {
        usize length = 0;
        while (expected[length] != 0) {
            ++length;
        }

        if (length != eventCount) {
            return false;
        }

        for (usize index = 0; index < length; ++index) {
            if (events[index] != expected[index]) {
                return false;
            }
        }

        return true;
    }
};

HostLog* destructionLog = nullptr;

struct LifeHost final : Object {
    ~LifeHost() noexcept {
        if (destructionLog != nullptr) {
            destructionLog->Add('D');
        }
    }
};

constexpr TypeId LifeHostType{0x584641, 1};

HostLog& LogOf(const RuntimeExternalInstanceOps& self) noexcept {
    return *static_cast<HostLog*>(const_cast<void*>(self.context));
}

Result<void> Attach(const RuntimeExternalInstanceOps& self, ObjectHandle handle, Object&) noexcept {
    HostLog& log = LogOf(self);
    ++log.attaches;
    log.lastAttached = handle;
    log.Add('A');
    if (log.probe != nullptr) {
        auto collected = log.probe->Collect(log.probe->OwnerAccess());
        log.probed = collected ? ErrorCode::None : collected.Error();
    }

    if (log.failAttach != ErrorCode::None) {
        return Result<void>::Failure(log.failAttach);
    }

    return Result<void>::Success();
}

void Release(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
    HostLog& log = LogOf(self);
    ++log.releases;
    log.lastReleased = handle;
    log.Add('R');
}

RuntimeTypeOps LifeOps(HostLog* log) noexcept {
    auto ops = MakeRuntimeTypeOps<LifeHost>();
    if (log != nullptr) {
        ops.externalInstance.context = log;
        ops.externalInstance.attach = &Attach;
        ops.externalInstance.release = &Release;
    }

    return ops;
}

TypeSchema LifeSchema() noexcept {
    return TypeSchema{LifeHostType, 1, {}, {"LifeHost", 8}};
}

struct Observer final : ReclaimObserver {
    HostLog* log = nullptr;

    void OnObjectReclaimed(ObjectHandle, Object&) noexcept override {
        log->Add('O');
    }
};

} // namespace

// GC 회수: attach 한 번, 회수 관찰자 → release → 소멸자 순서로 release 한 번(같은 handle). 다시
// 수집해도 더 부르지 않는다.
TEST(ExternalInstance_ReleaseOnceOnReclaim) {
    SystemAllocator allocator;
    HostLog log;
    destructionLog = &log;
    {
        TypeRegistry types(allocator);
        REQUIRE(types.Register(LifeSchema(), LifeOps(&log)));
        ObjectRegistry registry(allocator, types, {0x584641, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        Observer observer;
        observer.log = &log;
        REQUIRE(registry.SetReclaimObserver(access, &observer));
        ObjectHandle handle{};
        {
            auto object = registry.NewObject<LifeHost>(access, LifeHostType);
            REQUIRE(object);
            handle = object.Value().Handle();
            CHECK(log.attaches == 1);
            CHECK(log.lastAttached == handle);
            REQUIRE(registry.WatchReclaim(access, handle));
        }

        REQUIRE(registry.Collect(access));
        CHECK(log.releases == 1);
        CHECK(log.lastReleased == handle);
        CHECK(log.EventsAre("AORD"));
        REQUIRE(registry.Collect(access));
        CHECK(log.releases == 1);
        REQUIRE(registry.SetReclaimObserver(access, nullptr));
        REQUIRE(registry.Shutdown(access));
        REQUIRE(types.Shutdown());
    }

    destructionLog = nullptr;
}

// attach 실패는 그 생성의 실패다: release는 부르지 않고 객체는 소멸하며 슬롯은 다시 쓸 수 있다.
TEST(ExternalInstance_AttachFailureFailsCreation) {
    SystemAllocator allocator;
    HostLog log;
    destructionLog = &log;
    {
        TypeRegistry types(allocator);
        REQUIRE(types.Register(LifeSchema(), LifeOps(&log)));
        ObjectRegistry registry(allocator, types, {0x584642, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        log.failAttach = ErrorCode::OutOfMemory;
        CHECK(registry.NewObject<LifeHost>(access, LifeHostType).Error() == ErrorCode::OutOfMemory);
        CHECK(log.attaches == 1);
        CHECK(log.releases == 0);
        CHECK(log.EventsAre("AD"));
        CHECK(registry.Stats().liveObjects == 0);

        log.failAttach = ErrorCode::None;
        {
            auto object = registry.NewObject<LifeHost>(access, LifeHostType);
            REQUIRE(object);
        }

        REQUIRE(registry.Shutdown(access));
        CHECK(log.attaches == 2);
        CHECK(log.releases == 1);
        REQUIRE(types.Shutdown());
    }

    destructionLog = nullptr;
}

// 생성 되돌리기(공개하지 않은 ConstructionContext)와 Registry 종료도 release를 한 번 부른다.
TEST(ExternalInstance_ReleaseOnRollbackAndShutdown) {
    SystemAllocator allocator;
    HostLog log;
    {
        TypeRegistry types(allocator);
        REQUIRE(types.Register(LifeSchema(), LifeOps(&log)));
        ObjectRegistry registry(allocator, types, {0x584643, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            ConstructionContext construction(registry, access);
            auto staged = construction.Create<LifeHost>(LifeHostType);
            REQUIRE(staged);
            CHECK(log.attaches == 1);
        }

        CHECK(log.releases == 1);

        // 루트로 쥔 채 종료해도 회수가 release를 부른다.
        auto kept = registry.NewObject<LifeHost>(access, LifeHostType);
        REQUIRE(kept);
        const ObjectHandle handle = kept.Value().Handle();
        kept.Value().Reset();
        REQUIRE(registry.Shutdown(access));
        CHECK(log.attaches == 2);
        CHECK(log.releases == 2);
        CHECK(log.lastReleased == handle);
        REQUIRE(types.Shutdown());
    }
}

// revision 교체: 붙은 객체는 hook 없는 revision으로 바꿀 수 없고(TypeMismatch), hook 있는
// revision으로 바꾸면 attach를 다시 부르지 않으며 release는 새 revision의 hook(새 context)이
// 부른다.
TEST(ExternalInstance_ReplaceRevisionKeepsAttachment) {
    SystemAllocator allocator;
    HostLog first;
    HostLog second;
    {
        TypeRegistry types(allocator);
        auto token = types.Register(LifeSchema(), LifeOps(&first));
        REQUIRE(token);
        ObjectRegistry registry(allocator, types, {0x584644, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        auto object = registry.NewObject<LifeHost>(access, LifeHostType);
        REQUIRE(object);
        const ObjectHandle handle = object.Value().Handle();

        auto bare = types.RegisterRevision(token.Value(), LifeSchema(), LifeOps(nullptr));
        REQUIRE(bare);
        {
            auto revision = types.Acquire(LifeHostType);
            REQUIRE(revision);
            CHECK(registry.ReplaceRevision(access, handle, revision.Value()).Error() ==
                  ErrorCode::TypeMismatch);
        }

        auto hooked = types.RegisterRevision(bare.Value(), LifeSchema(), LifeOps(&second));
        REQUIRE(hooked);
        {
            auto revision = types.Acquire(LifeHostType);
            REQUIRE(revision);
            REQUIRE(registry.ReplaceRevision(access, handle, revision.Value()));
        }

        CHECK(first.attaches == 1);
        CHECK(second.attaches == 0);
        object.Value().Reset();
        REQUIRE(registry.Collect(access));
        CHECK(first.releases == 0);
        CHECK(second.releases == 1);
        CHECK(second.lastReleased == handle);
        REQUIRE(registry.Shutdown(access));
        static_cast<void>(types.CollectRetired());
        REQUIRE(types.Shutdown());
    }
}

// attach 실패 정리는 이름 색인·부모 고리·상태 계수를 되돌린다: 같은 부모·이름으로 다시 만들 수 있고
// Reserved·Retired 객체가 남지 않는다.
TEST(ExternalInstance_AttachFailureRestoresIdentity) {
    SystemAllocator allocator;
    HostLog log;
    {
        TypeRegistry types(allocator);
        REQUIRE(types.Register(LifeSchema(), LifeOps(&log)));
        ObjectRegistry registry(allocator, types, {0x584645, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        auto parent = registry.NewObject<LifeHost>(access, LifeHostType);
        REQUIRE(parent);
        log.failAttach = ErrorCode::OutOfMemory;
        CHECK(registry.NewObject<LifeHost>(access, LifeHostType, parent.Value().Handle(), "Child")
                  .Error() == ErrorCode::OutOfMemory);
        CHECK(registry.Stats().reservedObjects == 0);
        CHECK(registry.Stats().retiredObjects == 0);
        CHECK(registry.Stats().liveObjects == 1);

        log.failAttach = ErrorCode::None;
        auto child =
            registry.NewObject<LifeHost>(access, LifeHostType, parent.Value().Handle(), "Child");
        REQUIRE(child);
        CHECK(log.attaches == 3);
        CHECK(log.releases == 0);
        child.Value().Reset();
        parent.Value().Reset();
        REQUIRE(registry.Shutdown(access));
        CHECK(log.releases == 2);
        REQUIRE(types.Shutdown());
    }
}

// 트랜잭션 안 둘째 객체의 attach 실패는 트랜잭션을 실패로 고정하고, 되돌리기는 붙은 첫 객체만
// release한다.
TEST(ExternalInstance_AttachFailureInsideTransaction) {
    SystemAllocator allocator;
    HostLog log;
    {
        TypeRegistry types(allocator);
        REQUIRE(types.Register(LifeSchema(), LifeOps(&log)));
        ObjectRegistry registry(allocator, types, {0x584646, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        {
            ConstructionContext construction(registry, access);
            REQUIRE(construction.Create<LifeHost>(LifeHostType));
            log.failAttach = ErrorCode::OutOfMemory;
            CHECK(construction.Create<LifeHost>(LifeHostType).Error() == ErrorCode::OutOfMemory);
            log.failAttach = ErrorCode::None;
            CHECK(!construction.Commit());
        }

        CHECK(log.attaches == 2);
        CHECK(log.releases == 1);
        CHECK(registry.Stats().liveObjects == 0);
        REQUIRE(registry.Shutdown(access));
        REQUIRE(types.Shutdown());
    }
}

// attach 안의 Registry 호출은 Busy다(처리 표시 아래 — 생성은 그대로 성공한다).
TEST(ExternalInstance_AttachCannotReenterRegistry) {
    SystemAllocator allocator;
    HostLog log;
    {
        TypeRegistry types(allocator);
        REQUIRE(types.Register(LifeSchema(), LifeOps(&log)));
        ObjectRegistry registry(allocator, types, {0x584647, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        log.probe = &registry;
        {
            auto object = registry.NewObject<LifeHost>(access, LifeHostType);
            REQUIRE(object);
        }

        CHECK(log.probed == ErrorCode::Busy);
        log.probe = nullptr;
        REQUIRE(registry.Shutdown(access));
        REQUIRE(types.Shutdown());
    }
}

// Shutdown 없이 Registry가 소멸해도 회수가 release를 부른다(host 문맥은 Registry보다 오래 산다).
TEST(ExternalInstance_ReleaseOnRegistryDestruction) {
    SystemAllocator allocator;
    HostLog log;
    {
        TypeRegistry types(allocator);
        REQUIRE(types.Register(LifeSchema(), LifeOps(&log)));
        {
            ObjectRegistry registry(allocator, types, {0x584648, 1});
            auto object = registry.NewObject<LifeHost>(registry.OwnerAccess(), LifeHostType);
            REQUIRE(object);
            object.Value().Reset();
        }

        CHECK(log.attaches == 1);
        CHECK(log.releases == 1);
        REQUIRE(types.Shutdown());
    }
}

// 붙지 않은 객체는 hook 있는 revision으로 바꿀 수 없다(교체는 attach를 부르지 않는다).
TEST(ExternalInstance_ReplaceRevisionRejectsNewAttachment) {
    SystemAllocator allocator;
    HostLog log;
    {
        TypeRegistry types(allocator);
        auto token = types.Register(LifeSchema(), LifeOps(nullptr));
        REQUIRE(token);
        ObjectRegistry registry(allocator, types, {0x584649, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        auto object = registry.NewObject<LifeHost>(access, LifeHostType);
        REQUIRE(object);
        auto hooked = types.RegisterRevision(token.Value(), LifeSchema(), LifeOps(&log));
        REQUIRE(hooked);
        {
            auto revision = types.Acquire(LifeHostType);
            REQUIRE(revision);
            CHECK(registry.ReplaceRevision(access, object.Value().Handle(), revision.Value())
                      .Error() == ErrorCode::TypeMismatch);
        }

        object.Value().Reset();
        REQUIRE(registry.Shutdown(access));
        CHECK(log.attaches == 0);
        CHECK(log.releases == 0);
        static_cast<void>(types.CollectRetired());
        REQUIRE(types.Shutdown());
    }
}

// 수명 통로 칸(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1a): hook 비트는 통로 함수와
// attach·release가 함께여야 한다. 범위 밖 비트·비트 없는 통로 함수·통로 함수 없는 비트·instance
// hook 없는 비트는 InvalidArgument이고, 다 갖춘 표는 받는다.
Result<ExternalLifecycleOutcome> NoopLifecycle(const RuntimeExternalInstanceOps&, ObjectHandle,
                                               const ExternalLifecycleCall&) noexcept {
    return Result<ExternalLifecycleOutcome>::Success(ExternalLifecycleOutcome::Done);
}

TEST(ExternalInstance_LifecycleSlotRegistration) {
    SystemAllocator allocator;
    HostLog log;
    TypeRegistry types(allocator);
    auto attempt = [&](uint32 hooks, bool lifecycle, bool instance) noexcept {
        RuntimeTypeOps ops = LifeOps(instance ? &log : nullptr);
        ops.externalInstance.lifecycleHooks = hooks;
        ops.externalInstance.lifecycle = lifecycle ? &NoopLifecycle : nullptr;
        return types.Register(LifeSchema(), Move(ops));
    };

    const uint32 awake = ExternalLifecycleHookBit(ExternalLifecycleHook::Awake);
    const uint32 outside = ExternalLifecycleAllHooks + 1;
    CHECK((outside & ExternalLifecycleAllHooks) != outside);
    CHECK(attempt(awake | outside, true, true).Error() == ErrorCode::InvalidArgument);
    CHECK(attempt(0, true, true).Error() == ErrorCode::InvalidArgument);
    CHECK(attempt(awake, false, true).Error() == ErrorCode::InvalidArgument);
    CHECK(attempt(awake, true, false).Error() == ErrorCode::InvalidArgument);
    auto accepted = attempt(ExternalLifecycleAllHooks, true, true);
    REQUIRE(accepted);
    {
        auto lease = types.Acquire(LifeHostType);
        REQUIRE(lease);
        CHECK(lease.Value().Ops().externalInstance.lifecycleHooks == ExternalLifecycleAllHooks);
        CHECK(lease.Value().Ops().externalInstance.lifecycle == &NoopLifecycle);
    }

    REQUIRE(types.Unregister(accepted.Value()));
    REQUIRE(types.Shutdown());
}

} // namespace external_instance_lifecycle_tests_file
