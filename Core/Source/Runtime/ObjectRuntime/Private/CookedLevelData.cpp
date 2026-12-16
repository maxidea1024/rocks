#include <Object/CookedLevelData.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

// 쿠킹 레벨 데이터 노드 함수다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절).
namespace rocks {

namespace {

constexpr LogCategory LogCookedLevelData{"Object.CookedLevelData"};

StringView CookedLevelTypeName(const TypeLease& lease) noexcept {
    const Span<const char> name = lease.Schema().name;
    return StringView(name.Data(), name.Size());
}

} // namespace

Result<bool> HasCookedLevelData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle node) noexcept {
    auto lease = registry.AcquireType(access, node);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    return Result<bool>::Success(lease.Value().Ops().readCookedLevelData != nullptr);
}

Result<bool> TypeHasCookedLevelData(TypeRegistry& types, TypeId type) noexcept {
    auto lease = types.Acquire(type);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    return Result<bool>::Success(lease.Value().Ops().readCookedLevelData != nullptr);
}

Result<void> ReadNodeCookedLevelData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle node, Span<const uint8> bytes) noexcept {
    auto lease = registry.AcquireType(access, node);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const auto read = lease.Value().Ops().readCookedLevelData;
    if (read == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const StringView typeName = CookedLevelTypeName(lease.Value());
    auto borrowed = registry.Resolve<Object>(access, node);
    if (!borrowed) {
        Log::Error(LogCookedLevelData,
                   "The cooked level data of {Type} #{Slot} has no object to read into ({Error})",
                   typeName, node.slot, ErrorCodeName(borrowed.Error()));
        return Result<void>::Failure(borrowed.Error());
    }

    auto target = borrowed.Value().Get();
    if (!target) {
        Log::Error(LogCookedLevelData,
                   "The cooked level data of {Type} #{Slot} has no object to read into ({Error})",
                   typeName, node.slot, ErrorCodeName(target.Error()));
        return Result<void>::Failure(target.Error());
    }

    Result<void> applied = Result<void>::Success();
    {
        CookedLevelDataReader reader(bytes);
        ObjectAccessScope scope(access);
        applied = read(*target.Value(), reader);
    }

    if (!applied) {
        Log::Error(LogCookedLevelData,
                   "The cooked level data of {Type} #{Slot} could not be read ({Error})", typeName,
                   node.slot, ErrorCodeName(applied.Error()));
    }

    return applied;
}

} // namespace rocks
