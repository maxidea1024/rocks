#include <ScriptRuntime/ScriptTypeShare.h>

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

// 공유 등록의 runtime 자리 표와 공유 클래스 번호다(Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.3절).
namespace rocks {

namespace {

constexpr LogCategory LogScriptTypeShare{"ScriptTypeShare"};

} // namespace

ScriptTypeShare::ScriptTypeShare(Allocator& allocator, TypeRegistry& types) noexcept
    : allocator_(&allocator), types_(&types), classes_(allocator) {
}

ScriptTypeShare::~ScriptTypeShare() noexcept {
    if (runtimes_ != 0 || liveClasses_ != 0) {
        Log::Error(LogScriptTypeShare,
                   "ScriptTypeShare destroyed with {Runtimes} runtimes and {Classes} shared "
                   "classes left",
                   runtimes_, liveClasses_);
        platform::Fatal("ScriptTypeShare destroyed while runtimes or classes still use it");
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

} // namespace rocks
