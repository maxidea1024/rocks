#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <SparksVm/VmDebugger.h>
#include <SparksVm/VmSession.h>

// 모듈 목록 변경의 VM 쪽이다(Docs/Design/SparksReload.ko.md 6절 LC7d — ScriptRuntime 29장 32.26절
// EI6b6): 제거 검사·자리 잡기·확정 뒤 제거와 방금 더한 모듈 되돌리기.
namespace rocks::sparks {

namespace {

StringView VmModulesPath(const BytecodeModule& module) noexcept {
    return module.path == NoBytecodeIndex ? StringView() : module.String(module.path);
}

template <typename... Args>
Result<void> VmModulesReject(StringBuilderBase& reason, StringView format,
                             const Args&... args) noexcept {
    if (auto appended = reason.TryAppendFormat(format, args...); !appended) {
        return appended;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// module의 클래스 중 `<path>:Class` 기반을 쓰는 것이 있는지다.
bool VmModulesDerivesFrom(const BytecodeModule& module, StringView path) noexcept {
    for (const BytecodeClass& entry : module.classes) {
        if (entry.baseClass != NoBytecodeIndex || entry.baseName == NoBytecodeIndex) {
            continue;
        }

        const StringView name = module.String(entry.baseName);
        if (name.ByteCount() > path.ByteCount() && name.StartsWith(path) &&
            name.Data()[path.ByteCount()] == ':') {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> VmSession::CheckModuleRemoval(Span<const VmLinkedModule* const> removing,
                                           Span<const VmReloadModule> bundle,
                                           StringBuilderBase& reason) const noexcept {
    if (closed_ || execution_.running_) {
        return VmModulesReject(reason, "the session is closed or running");
    }

    const auto isRemoved = [&](const VmLinkedModule* link) noexcept {
        for (const VmLinkedModule* removed : removing) {
            if (removed == link) {
                return true;
            }
        }

        return false;
    };
    const auto isBundleOld = [&](const VmLinkedModule* link) noexcept {
        for (const VmReloadModule& pair : bundle) {
            if (pair.old == link) {
                return true;
            }
        }

        return false;
    };
    for (usize at = 0; at < removing.Size(); ++at) {
        bool known = false;
        for (const VmLinkedModule* existing : modules_) {
            known = known || existing == removing[at];
        }

        if (removing[at] == nullptr || !known) {
            return VmModulesReject(reason, "a removed module is not a session module");
        }

        for (usize before = 0; before < at; ++before) {
            if (removing[before] == removing[at]) {
                return VmModulesReject(reason, "a module appears twice in the removed set");
            }
        }
    }

    // 붙은 instance의 클래스 사슬이 removing에 닿으면 그 instance는 다시 만들어야 한다(R3). 요청이
    // 틀린 것이 아니라 제자리로 적용할 수 없는 것이므로 Unsupported다(Docs/Design/ScriptRuntime/
    // 39-EI6f3c.ko.md 32.130절 c3-D9 — 셸은 다시 세움·Tryout 다시 시작으로 받는다).
    for (uint32 instance = 0; instance < instances_.Size(); ++instance) {
        if (!instances_[instance].attached) {
            continue;
        }

        const VmLinkedModule* chainModules[MaxBaseDepth] = {};
        uint32 chainClasses[MaxBaseDepth] = {};
        const uint32 depth = Chain(instance, chainModules, chainClasses);
        for (uint32 at = 0; at < depth; ++at) {
            if (chainModules[at] != nullptr && isRemoved(chainModules[at])) {
                const BytecodeModule& code = chainModules[at]->Module();
                if (auto noted = reason.TryAppendFormat(
                        "class {} of removed module {} has instances (they need a respawn)",
                        code.String(code.classes[chainClasses[at]].name), VmModulesPath(code));
                    !noted) {
                    return noted;
                }

                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }
    }

    // 남는 모듈(removing 밖 session 모듈 — bundle의 옛 revision은 새 revision으로 본다)과 bundle 새
    // revision이 removing을 부르거나 그 클래스를 기반으로 쓰면 안 된다.
    const auto checkUser = [&](const VmLinkedModule& user) noexcept -> Result<void> {
        const BytecodeModule& code = user.Module();
        for (const VmLinkedModule* removed : removing) {
            const BytecodeModule& gone = removed->Module();
            for (const VmLinkedModule::Import& import : user.imports_) {
                if (import.module == removed) {
                    return VmModulesReject(reason, "module {} imports removed module {}",
                                           VmModulesPath(code), VmModulesPath(gone));
                }
            }

            const StringView path = VmModulesPath(gone);
            if (!path.IsEmpty() && VmModulesDerivesFrom(code, path)) {
                return VmModulesReject(reason,
                                       "module {} derives from a class of removed module {}",
                                       VmModulesPath(code), path);
            }
        }

        return Result<void>::Success();
    };
    for (const VmLinkedModule* existing : modules_) {
        if (isRemoved(existing) || isBundleOld(existing)) {
            continue;
        }

        if (auto checked = checkUser(*existing); !checked) {
            return checked;
        }
    }

    for (const VmReloadModule& pair : bundle) {
        if (pair.fresh == nullptr) {
            continue;
        }

        if (auto checked = checkUser(*pair.fresh); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

Result<void> VmSession::ReserveModuleRemoval(usize count) noexcept {
    return retired_.TryReserve(retired_.Size() + count);
}

void VmSession::RemoveModules(Span<const VmLinkedModule* const> removing) noexcept {
    if (execution_.debugger_ != nullptr) {
        execution_.debugger_->ModulesChanged();
    }

    for (const VmLinkedModule* removed : removing) {
        usize position = modules_.Size();
        for (usize at = 0; at < modules_.Size(); ++at) {
            position = modules_[at] == removed ? at : position;
        }

        if (position == modules_.Size()) {
            platform::Fatal("A removed Sparks module is not a session module");
        }

        static_cast<void>(modules_.TryRemoveAt(position));
        DropModuleLaunches(removed); // 시작 전 떼어 낸 실행 요청(50장 dl-D3)
        // 후속 없는 이전 revision 기록이다(대응표 없음 — 필드 번역이 지나가지 않는다).
        Retired record(*allocator_);
        record.link = removed;
        static_cast<void>(retired_.TryPushBack(Move(record))); // 예약했다
    }
}

void VmSession::DropModule(const VmLinkedModule& linked) noexcept {
    if (execution_.debugger_ != nullptr) {
        execution_.debugger_->ModulesChanged();
    }

    for (usize at = 0; at < modules_.Size(); ++at) {
        if (modules_[at] != &linked) {
            continue;
        }

        static_cast<void>(modules_.TryRemoveAt(at));
        if (Uses(&linked)) {
            platform::Fatal("A Sparks module dropped by a rollback is still used by the session");
        }

        return;
    }
}

} // namespace rocks::sparks
