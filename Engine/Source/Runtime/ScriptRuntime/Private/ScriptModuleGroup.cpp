#include <ScriptRuntime/ScriptRuntime.h>

#include <Core/Error.h>
#include <Platform/Fatal.h>
#include "ScriptClasses.h"
#include "ScriptModuleOrder.h"

// 순환 묶음 적재다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D8): 서로 import하는 모듈을
// 한꺼번에 링크하고, 모듈 단위 타입 의존 순으로 모듈마다 등록한 뒤 탐침 대조를 한 번에 한다.
namespace rocks {

Result<void> ScriptRuntime::AddModules(Span<const sparks::BytecodeModule* const> modules,
                                       Array<const sparks::VmLinkedModule*>& linked,
                                       StringBuilderBase& reason) noexcept {
    linked.Clear();
    if (modules.IsEmpty()) {
        reason.Append("no Sparks modules were given to add");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const sparks::BytecodeModule* module : modules) {
        if (module == nullptr) {
            reason.Append("a Sparks module in the group is null");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!linked.TryReserve(modules.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (modules.Size() == 1) {
        auto added = AddModule(*modules[0], reason);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        static_cast<void>(linked.TryPushBack(added.Value())); // 예약했다
        return Result<void>::Success();
    }

    // 타입이 필요한 모듈이 먼저다(순환이면 링크 전에 거부한다 — 아무것도 더하지 않는다).
    Array<uint32> order(*allocator_);
    if (auto ordered = detail::OrderScriptModuleGroup(modules, order, reason); !ordered) {
        return ordered;
    }

    // 실패하면 VM에 넣은 모듈을 빼고 이 호출이 더한 host 묶음과 클래스 ID를 되돌린다.
    const usize bindings = host_.BindingCount();
    const usize scriptClasses = host_.ScriptClassCount();
    Array<UniquePtr<sparks::VmLinkedModule>> fresh(*allocator_);
    Array<sparks::VmLinkedModule*> linking(*allocator_);
    Array<const sparks::VmLinkedModule*> targets(*allocator_);
    usize entered = 0;
    const auto fail = [&](ErrorCode error) noexcept {
        while (entered > 0) {
            session_.DropModule(*fresh[entered - 1]);
            --entered;
        }

        fresh.Clear();
        host_.TruncateBindings(bindings);
        host_.TruncateScriptClasses(scriptClasses);
        linked.Clear();
        return Result<void>::Failure(error);
    };
    if (!fresh.TryReserve(modules.Size()) || !linking.TryReserve(modules.Size()) ||
        !targets.TryReserve(modules_.Size()) ||
        !modules_.TryReserve(modules_.Size() + modules.Size())) {
        return fail(ErrorCode::OutOfMemory);
    }

    // 묶음의 Sparks 클래스 ID를 모두 먼저 알린다(링크가 다른 묶음 모듈의 클래스 타입을 푼다).
    for (const uint32 index : order) {
        if (auto known = host_.AddScriptClasses(*modules[index]); !known) {
            return fail(known.Error());
        }
    }

    for (const uint32 index : order) {
        auto made = UniquePtr<sparks::VmLinkedModule>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return fail(made.Error());
        }

        if (auto bound = sparks::LinkModule(*modules[index], &host_, *made.Value(), reason);
            !bound) {
            return fail(bound.Error());
        }

        static_cast<void>(linking.TryPushBack(made.Value().Get())); // 예약했다
        static_cast<void>(fresh.TryPushBack(Move(made.Value())));
    }

    for (const UniquePtr<sparks::VmLinkedModule>& existing : modules_) {
        static_cast<void>(targets.TryPushBack(existing.Get())); // 예약했다
    }

    // 묶음 모듈의 참조는 서로와 지금까지의 모듈 안에서 푼다(앞선 모듈은 바꾸지 않는다).
    if (auto resolved = sparks::LinkImports(linking.View(), targets.View(), reason); !resolved) {
        return fail(resolved.Error());
    }

    for (const UniquePtr<sparks::VmLinkedModule>& made : fresh) {
        if (auto added = session_.AddModule(*made); !added) {
            reason.AppendFormat("the VM session refused Sparks module '{}'",
                                detail::ScriptModuleOrderPath(made->Module()));
            return fail(added.Error());
        }

        ++entered;
    }

    const usize begin = modules_.Size();
    for (UniquePtr<sparks::VmLinkedModule>& made : fresh) {
        static_cast<void>(linked.TryPushBack(made.Get()));   // 예약했다
        static_cast<void>(modules_.TryPushBack(Move(made))); // 예약했다
    }

    lastAdded_ = AddedGroup{begin,         modules.Size(),       bindings,
                            scriptClasses, host_.BindingCount(), host_.ScriptClassCount()};
    return Result<void>::Success();
}

void ScriptRuntime::RemoveAddedModules(Span<const sparks::VmLinkedModule* const> linked) noexcept {
    // 계약: 마지막으로 더한 묶음 그대로이고, 그 뒤 더한 것이 없고, 등록되지 않았다.
    bool tail = !linked.IsEmpty() && linked.Size() == lastAdded_.count &&
                lastAdded_.begin + lastAdded_.count == modules_.Size() &&
                registeredModules_.Size() <= lastAdded_.begin;
    for (usize at = 0; tail && at < linked.Size(); ++at) {
        tail = modules_[lastAdded_.begin + at].Get() == linked[at];
    }

    if (!tail || host_.BindingCount() != lastAdded_.bindingsAfter ||
        host_.ScriptClassCount() != lastAdded_.scriptClassesAfter) {
        platform::Fatal("RemoveAddedModules was given modules that are not the last added, "
                        "unregistered group");
    }

    for (usize at = modules_.Size(); at > lastAdded_.begin; --at) {
        session_.DropModule(*modules_[at - 1]);
        static_cast<void>(modules_.TryPopBack());
    }

    host_.TruncateBindings(lastAdded_.bindingsBefore);
    host_.TruncateScriptClasses(lastAdded_.scriptClassesBefore);
    lastAdded_ = AddedGroup{};
}

Result<void> ScriptRuntime::RegisterClasses(Span<const sparks::VmLinkedModule* const> group,
                                            StringBuilderBase& reason) noexcept {
    if (group.IsEmpty()) {
        reason.Append("no Sparks modules were given to register");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (group.Size() == 1) {
        return RegisterClasses(*group[0], reason);
    }

    // 실패는 이 호출이 등록한 모듈을 역순으로 되돌린다(뒤 모듈이 앞 모듈의 타입을 쥔다). 탐침
    // 객체는 탐침마다 회수했으므로 LeaveModule이 아니라 방금 등록한 것을 지우는 Rollback이다.
    const usize firstModule = registeredModules_.Size();
    const auto undo = [&](ErrorCode error) noexcept {
        while (registeredModules_.Size() > firstModule) {
            const usize last = registeredModules_.Size() - 1;
            const RegisteredModule range = registeredModules_[last];
            RollbackClasses(last > 0 ? registeredModules_[last - 1].classEnd : 0);
            RollbackStructs(last > 0 ? registeredModules_[last - 1].structEnd : 0);
            RollbackEnums(last > 0 ? registeredModules_[last - 1].enumEnd : 0);
            if (range.shared != nullptr) {
                --range.shared->providers;
                if (range.shared->providers == 0) {
                    share_->RemoveModule(range.shared);
                }
            }

            static_cast<void>(registeredModules_.TryRemoveAt(last));
        }

        return Result<void>::Failure(error);
    };
    groupRegistering_ = true;
    for (const sparks::VmLinkedModule* linked : group) {
        if (auto registered = RegisterClasses(*linked, reason); !registered) {
            groupRegistering_ = false;
            return undo(registered.Error());
        }
    }

    groupRegistering_ = false;
    // 탐침 대조(SR-D13)는 묶음을 모두 등록한 뒤다. 합류한 모듈(제공자가 앞에 있다)은 등록
    // runtime이 이미 보았다. 탐침 하나를 회수하지 못하면(probeHeld_) 남은 대조를 건너뛴다 — 그
    // 타입은 객체가 남아 되돌릴 수 없고, 대조가 이 호출의 마지막 실패 원인이다.
    probeHeld_ = false;
    for (usize module = firstModule; module < registeredModules_.Size() && !probeHeld_; ++module) {
        const RegisteredModule& range = registeredModules_[module];
        if (range.shared != nullptr && range.shared->providers > 1) {
            continue;
        }

        const usize begin = module > 0 ? registeredModules_[module - 1].classEnd : 0;
        for (usize at = begin; at < range.classEnd && !probeHeld_; ++at) {
            if (auto probed = ProbeDefaults(*classes_[at], reason); !probed) {
                return undo(probed.Error());
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
