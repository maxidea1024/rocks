#include <ScriptRuntime/ScriptTypeShare.h>

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include "ScriptClasses.h"

// 공유 등록의 runtime 자리 표와 공유 클래스 번호다(Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.3절).
namespace rocks {

namespace {

constexpr LogCategory LogScriptTypeShare{"ScriptTypeShare"};

} // namespace

ScriptTypeShare::ScriptTypeShare(Allocator& allocator, TypeRegistry& types) noexcept
    : allocator_(&allocator), types_(&types), classes_(allocator), modules_(allocator),
      kept_(allocator) {
}

ScriptTypeShare::~ScriptTypeShare() noexcept {
    if (runtimes_ != 0 || liveClasses_ != 0 || !modules_.IsEmpty()) {
        Log::Error(LogScriptTypeShare,
                   "ScriptTypeShare destroyed with {Runtimes} runtimes, {Classes} shared classes "
                   "and {Modules} shared modules left",
                   runtimes_, liveClasses_, modules_.Size());
        platform::Fatal("ScriptTypeShare destroyed while runtimes or classes still use it");
    }
}

namespace {

// 넘긴 필드 기록이 떠난 runtime(과 그 key 저장소)을 가리키지 않게 한다(32.48절 c4e-D2 — 고아
// 넘기기와 같은 규칙).
void ShareForgetFieldRuntime(detail::ScriptFieldRecord& field) noexcept {
    field.runtime = nullptr;
    field.keyPath = StringView();
    field.keyName = StringView();
}

} // namespace

void ScriptTypeShare::KeepRetired(ScriptRuntime& runtime) noexcept {
    const auto keep = [&](KeptRecord&& kept, uint32 revision) noexcept {
        if (!kept_.TryPushBack(Move(kept))) {
            Log::Error(LogScriptTypeShare,
                       "The retired record of a Sparks type (revision {Revision}) could not be "
                       "kept after its runtime left (out of memory); objects of that revision "
                       "would use freed function tables",
                       revision);
            platform::Fatal("A retired Sparks type record could not outlive its runtime");
        }
    };
    for (ScriptRuntime::RetiredClass& retired : runtime.retiredClasses_) {
        if (retired.unregister || !types_->HasRevision(retired.record->id, retired.revision)) {
            continue;
        }

        KeptRecord kept;
        kept.id = retired.record->id;
        kept.revision = retired.revision;
        retired.record->runtime = nullptr;
        retired.record->captured = false;
        for (UniquePtr<detail::ScriptFieldRecord>& field : retired.record->scriptFields) {
            ShareForgetFieldRuntime(*field);
        }

        for (UniquePtr<detail::ScriptEventRecord>& event : retired.record->events) {
            event->keyPath = StringView();
            event->keyName = StringView();
        }

        kept.classRecord = Move(retired.record);
        keep(Move(kept), kept.revision);
    }

    for (ScriptRuntime::RetiredValue& retired : runtime.retiredValues_) {
        if (retired.unregister || !types_->HasRevision(retired.id, retired.revision)) {
            continue;
        }

        KeptRecord kept;
        kept.id = retired.id;
        kept.revision = retired.revision;
        if (retired.structRecord) {
            for (UniquePtr<detail::ScriptFieldRecord>& box : retired.structRecord->boxes) {
                ShareForgetFieldRuntime(*box);
            }
        }

        kept.enumRecord = Move(retired.enumRecord);
        kept.structRecord = Move(retired.structRecord);
        keep(Move(kept), kept.revision);
    }
}

void ScriptTypeShare::ReleaseKept() noexcept {
    // 클래스 기록을 놓으면 그 필드가 쥔 struct lease가 풀려 struct revision이 회수될 수 있다 —
    // 놓은 것이 없을 때까지 되풀이한다(32.48절 c4e-D3).
    bool released = true;
    while (released) {
        released = false;
        static_cast<void>(types_->CollectRetired());
        for (usize at = kept_.Size(); at > 0; --at) {
            if (!types_->HasRevision(kept_[at - 1].id, kept_[at - 1].revision)) {
                static_cast<void>(kept_.TryRemoveAt(at - 1));
                released = true;
            }
        }
    }
}

ScriptRuntime* ScriptTypeShare::RuntimeFor(const ObjectRegistry* registry) const noexcept {
    if (registry == nullptr) {
        return nullptr;
    }

    for (const Slot& slot : slots_) {
        if (slot.registry == registry) {
            return slot.runtime;
        }
    }

    return nullptr;
}

ScriptRuntime* ScriptTypeShare::RuntimeForDomain(uint64 domain) const noexcept {
    if (domain == 0) {
        return nullptr;
    }

    for (const Slot& slot : slots_) {
        if (slot.registry != nullptr && slot.domain == domain) {
            return slot.runtime;
        }
    }

    return nullptr;
}

uint16 ScriptTypeShare::Enter(ScriptRuntime& runtime) noexcept {
    for (uint32 at = 0; at < MaxScriptTypeShareRuntimes; ++at) {
        if (slots_[at].runtime == nullptr) {
            slots_[at].runtime = &runtime;
            ++runtimes_;
            return static_cast<uint16>(at);
        }
    }

    Log::Error(LogScriptTypeShare,
               "A Sparks runtime could not join its ScriptTypeShare: all {Max} runtime slots are "
               "in use",
               MaxScriptTypeShareRuntimes);
    platform::Fatal("ScriptTypeShare has no free runtime slot");
}

void ScriptTypeShare::Leave(uint16 slot) noexcept {
    if (slot >= MaxScriptTypeShareRuntimes || slots_[slot].runtime == nullptr) {
        platform::Fatal("ScriptTypeShare slot left twice");
    }

    slots_[slot] = Slot{};
    --runtimes_;
}

void ScriptTypeShare::Bind(uint16 slot, const ObjectRegistry* registry) noexcept {
    if (slot >= MaxScriptTypeShareRuntimes || slots_[slot].runtime == nullptr) {
        platform::Fatal("ScriptTypeShare bind of an empty slot");
    }

    slots_[slot].registry = registry;
    slots_[slot].domain = registry != nullptr ? registry->HandleDomain() : 0;
}

Result<uint32> ScriptTypeShare::AddClass(TypeId type) noexcept {
    for (usize at = 0; at < classes_.Size(); ++at) {
        if (classes_[at] == TypeId{}) {
            classes_[at] = type;
            ++liveClasses_;
            return Result<uint32>::Success(static_cast<uint32>(at));
        }
    }

    if (auto pushed = classes_.TryPushBack(type); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    ++liveClasses_;
    return Result<uint32>::Success(static_cast<uint32>(classes_.Size() - 1));
}

void ScriptTypeShare::RemoveClass(uint32 shared) noexcept {
    if (shared >= classes_.Size() || classes_[shared] == TypeId{}) {
        platform::Fatal("ScriptTypeShare shared class removed twice");
    }

    classes_[shared] = TypeId{};
    --liveClasses_;
}

uint32 ScriptTypeShare::FindClass(TypeId type) const noexcept {
    for (usize at = 0; at < classes_.Size(); ++at) {
        if (classes_[at] == type) {
            return static_cast<uint32>(at);
        }
    }

    return NoScriptSharedClass;
}

detail::ScriptSharedModule* ScriptTypeShare::FindModule(StringView path) const noexcept {
    for (const UniquePtr<detail::ScriptSharedModule>& module : modules_) {
        if (module->path.View() == path) {
            return module.Get();
        }
    }

    return nullptr;
}

uint32 ScriptTypeShare::ModuleProviders(StringView path) const noexcept {
    const detail::ScriptSharedModule* module = FindModule(path);
    return module != nullptr ? module->providers : 0;
}

Result<detail::ScriptSharedModule*>
ScriptTypeShare::AddModule(StringView path, const sparks::BytecodeModule& bytecode) noexcept {
    using Out = Result<detail::ScriptSharedModule*>;
    auto made = UniquePtr<detail::ScriptSharedModule>::TryMake(*allocator_, *allocator_);
    if (!made || !made.Value()->path.TryAssign(path) || !modules_.TryReserve(modules_.Size() + 1)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    detail::ScriptSharedModule* module = made.Value().Get();
    if (auto signed_ = detail::RegistrationSignature(bytecode, module->signature); !signed_) {
        return Out::Failure(signed_.Error());
    }

    static_cast<void>(modules_.TryPushBack(Move(made.Value()))); // 예약했다
    return Out::Success(module);
}

void ScriptTypeShare::RemoveModule(detail::ScriptSharedModule* module) noexcept {
    for (usize at = 0; at < modules_.Size(); ++at) {
        if (modules_[at].Get() != module) {
            continue;
        }

        if (!module->classes.IsEmpty() || !module->structs.IsEmpty() || !module->enums.IsEmpty()) {
            platform::Fatal("ScriptTypeShare module removed while it still holds registrations");
        }

        static_cast<void>(modules_.TryRemoveAt(at));
        return;
    }

    platform::Fatal("ScriptTypeShare removed an unknown module");
}

} // namespace rocks
