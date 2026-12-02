#include <ScriptRuntime/ScriptRuntime.h>

#include <Platform/Fatal.h>

// Sparks 실행 묶음(host·모듈·session)이다(Docs/Design/ScriptRuntime.ko.md SR-D2·4절 EI2b).
namespace rocks {

ScriptRuntime::ScriptRuntime(Allocator& allocator, ObjectRegistry& registry,
                             const ObjectAccessContext& access) noexcept
    : allocator_(&allocator), host_(allocator, registry, access), modules_(allocator),
      session_(allocator, &host_) {
}

ScriptRuntime::~ScriptRuntime() noexcept {
    // 종료 순서(SR-D2): 스크립트 클래스 객체를 먼저 회수해 release가 instance를 떼야 한다. 남은
    // instance는 엔진 객체 쪽 attach 표지가 남은 것이라 뒤의 회수가 해제된 문맥으로 release를
    // 부른다.
    if (session_.AttachedCount() != 0) {
        platform::Fatal("ScriptRuntime destroyed while script instances are attached");
    }

    // session(마지막 멤버)이 먼저 소멸하고 모듈은 그 뒤에 놓인다.
}

Result<const sparks::VmLinkedModule*> ScriptRuntime::AddModule(const sparks::BytecodeModule& module,
                                                               StringBuilderBase& reason) noexcept {
    using Out = Result<const sparks::VmLinkedModule*>;
    auto linked = UniquePtr<sparks::VmLinkedModule>::TryMake(*allocator_, *allocator_);
    if (!linked) {
        return Out::Failure(linked.Error());
    }

    // 실패하면 이 모듈이 더한 host 묶음을 되돌린다.
    const usize bindings = host_.BindingCount();
    const auto fail = [&](ErrorCode error) noexcept {
        host_.TruncateBindings(bindings);
        return Out::Failure(error);
    };
    if (auto bound = sparks::LinkModule(module, &host_, *linked.Value(), reason); !bound) {
        return fail(bound.Error());
    }

    if (auto reserved = modules_.TryReserve(modules_.Size() + 1); !reserved) {
        return fail(reserved.Error());
    }

    // 새 모듈의 다른 모듈 참조만 새 모듈과 지금까지의 모듈 안에서 푼다(앞선 모듈은 바꾸지 않는다 —
    // 실패한 새 모듈을 놓아도 그것을 가리키는 import가 남지 않는다).
    Array<const sparks::VmLinkedModule*> targets(*allocator_);
    if (auto reserved = targets.TryReserve(modules_.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const UniquePtr<sparks::VmLinkedModule>& existing : modules_) {
        static_cast<void>(targets.TryPushBack(existing.Get()));
    }

    sparks::VmLinkedModule* const fresh[] = {linked.Value().Get()};
    if (auto resolved = sparks::LinkImports(fresh, targets.View(), reason); !resolved) {
        return fail(resolved.Error());
    }

    if (auto added = session_.AddModule(*linked.Value()); !added) {
        return fail(added.Error());
    }

    const sparks::VmLinkedModule* result = linked.Value().Get();
    static_cast<void>(modules_.TryPushBack(Move(linked.Value())));
    return Out::Success(result);
}

} // namespace rocks
