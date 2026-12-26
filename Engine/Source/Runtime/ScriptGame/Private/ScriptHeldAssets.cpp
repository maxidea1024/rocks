#include "ScriptHeldAssets.h"

#include <Base/Guid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <ScriptAssets/ScriptAssetLookup.h>
#include <ScriptGame/ScriptAssetUses.h>
#include <ScriptGame/ScriptProgram.h>
#include "ScriptGameLog.h"

// 어느 패키지의 의존도 아닌 Sparks 클래스가 쓰는 하드 에셋의 상주다(Docs/Design/
// SparksRelease.ko.md 4.1.1절).
namespace rocks {

namespace {

// 리터럴 경로를 게임의 AssetManager에서 찾는다.
class ManagerAssetLookup final : public ScriptAssetLookup {
public:
    explicit ManagerAssetLookup(const AssetManager& assets) noexcept : assets_(assets) {
    }

    Result<AssetId> FindByPath(StringView path) const noexcept override {
        return assets_.FindByPath(path);
    }

    Result<TypeId> AssetType(AssetId asset) const noexcept override {
        return assets_.AssetType(asset);
    }

private:
    const AssetManager& assets_;
};

// service 클래스가 있는지다(볼 클래스가 없으면 호출 그래프를 만들지 않는다).
bool HasServices(const ScriptProgram& program) noexcept {
    for (usize module = 0; module < program.ModuleCount(); ++module) {
        for (const sparks::BytecodeClass& type : program.Module(module).classes) {
            if ((type.flags & sparks::BytecodeClassService) != 0) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

Result<void> ScriptHeldAssets::Hold(AssetManager& assets, const ScriptProgram& program,
                                    Span<const TypeId> classes) noexcept {
    return Replace(assets, program, classes, HasServices(program));
}

Result<void> ScriptHeldAssets::HoldClasses(AssetManager& assets, const ScriptProgram& program,
                                           Span<const TypeId> classes) noexcept {
    return Replace(assets, program, classes, false);
}

Result<void> ScriptHeldAssets::Replace(AssetManager& assets, const ScriptProgram& program,
                                       Span<const TypeId> classes, bool services) noexcept {
    if (classes.IsEmpty() && !services) {
        Release();
        return Result<void>::Success();
    }

    Allocator& allocator = leases_.GetAllocator();
    const ManagerAssetLookup lookup(assets);
    ScriptAssetUses uses(allocator);
    if (auto built = uses.Build(program, &lookup); !built) {
        return built;
    }

    Array<AssetId> wanted(allocator);
    if (services) {
        if (auto listed = uses.AppendServiceAssets(wanted); !listed) {
            return listed;
        }
    }

    for (const TypeId& type : classes) {
        if (auto listed = uses.AppendClassAssets(type, wanted); !listed) {
            return listed;
        }
    }

    algo::Sort(wanted.View(), [](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    });
    Array<AssetLease> held(allocator);
    if (auto reserved = held.TryReserve(wanted.Size()); !reserved) {
        return reserved;
    }

    Result<void> result = Result<void>::Success();
    for (usize at = 0; at < wanted.Size(); ++at) {
        if (at != 0 && wanted[at] == wanted[at - 1]) {
            continue;
        }

        AssetRequest request;
        request.id = wanted[at];
        AssetDiagnostic failure;
        auto lease = assets.LoadBlocking(request, "Sparks.HeldAssets", &failure);
        if (!lease) {
            Log::Error(LogScriptGame,
                       "Asset {Asset} is used by a Sparks WorldService, the GameDirector or a "
                       "class of the level "
                       "and could not be loaded ({Error}, {Code})",
                       wanted[at].value, ErrorCodeName(lease.Error()),
                       AssetDiagnosticName(failure.code));
            if (result) {
                result = Result<void>::Failure(lease.Error());
            }

            continue;
        }

        // 자리는 위에서 잡았으므로 실패하지 않는다.
        static_cast<void>(held.TryPushBack(Move(lease.Value())));
    }

    leases_ = Move(held);
    return result;
}

} // namespace rocks
