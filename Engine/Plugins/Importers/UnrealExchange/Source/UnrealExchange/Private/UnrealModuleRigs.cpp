#include "UnrealModuleRigs.h"

#include <AssetDatabase/AssetImporter.h>
#include <Base/Compiler.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>

#include "ExchangeJsonRead.h"

namespace rocks::exchange_detail {

namespace unreal_module_rigs {

inline constexpr LogCategory LogUnrealModuleRigs{"UnrealModuleRigs"};

Result<void> MeasureName(NamePool& names, Name name, usize& longest) noexcept {
    if (name.IsNone()) {
        return Result<void>::Success();
    }

    const auto text = names.Acquire(name);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    const usize bytes = text.Value().View().ByteCount();
    longest = bytes > longest ? bytes : longest;
    return Result<void>::Success();
}

// 조립 rig의 컴파일이 모듈 rig에서 보는 것을 먼저 본다(ControlRig 18.5절).
Result<void> Inspect(const ControlRig& rig, NamePool& names, Allocator& allocator,
                     ExchangeControlRigModuleRig& info) noexcept {
    if (rig.connectors.IsEmpty() || rig.modules.Size() != 0) {
        return Result<void>::Success();
    }

    RigHierarchy hierarchy(allocator);
    if (const auto built = BuildRigHierarchy(rig, hierarchy); !built) {
        return built.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(built.Error())
                                                       : Result<void>::Success();
    }

    auto done = Result<void>::Success();
    for (usize index = 0; index < rig.elements.Size() && done; ++index) {
        done = MeasureName(names, rig.elements[index].name, info.longestName);
    }

#if ROCKS_WITH_EDITOR_DATA
    for (usize index = 0; index < rig.variables.Size() && done; ++index) {
        done = MeasureName(names, rig.variables[index].name, info.longestName);
    }
#endif

    for (usize index = 0; index < rig.connectors.Size() && done; ++index) {
        const ControlRigConnector& connector = rig.connectors[index];
        done = connector.isAfterConstruction ? info.lateConnectors.TryPushBack(connector.name)
                                             : Move(done);
    }

    info.isUsable = done.IsOk();
    return done;
}

} // namespace unreal_module_rigs

Result<void> UnrealModuleRigs::Gather(AssetImportContext& context, const ExchangeAsset& asset,
                                      const OrderedMap<String, AssetId>& references) noexcept {
    // 형식은 변환이 검사한다. 여기서는 읽을 수 있는 것만 본다.
    const JsonValue modules = Member(asset.data, "modules");
    for (usize index = 0; modules.IsArray() && index < modules.Size(); ++index) {
        StringView path;
        if (!ReadString(Member(Member(modules.At(index), "rig"), "objectPath"), path)) {
            continue;
        }

        const AssetId* const id = references.Find(path);
        if (id == nullptr || id->IsNull()) {
            continue;
        }

        if (auto added = Add(context, *id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> UnrealModuleRigs::Add(AssetImportContext& context, AssetId id) noexcept {
    for (const ExchangeControlRigModuleRig& info : infos_) {
        if (info.id == id) {
            return Result<void>::Success();
        }
    }

    ExchangeControlRigModuleRig info(allocator_);
    info.id = id;
    const auto opened = Open(context, info);
    if (!opened) {
        if (opened.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(opened.Error());
        }

        Log::Warning(unreal_module_rigs::LogUnrealModuleRigs,
                     "The Control Rig {Rig} of a module cannot be opened ({Error})", id.value,
                     ErrorCodeName(opened.Error()));
    }

    auto added = infos_.TryPushBack(Move(info));
    return added ? handles_.TryPushBack(opened ? opened.Value() : ObjectHandle{}) : Move(added);
}

Result<ObjectHandle> UnrealModuleRigs::Open(AssetImportContext& context,
                                            ExchangeControlRigModuleRig& info) noexcept {
    auto opened = context.OpenAsset(info.id);
    if (!opened) {
        return opened;
    }

    ObjectRegistry& registry = context.Registry();
    auto borrowed = registry.Resolve<ControlRig>(context.Access(), opened.Value());
    if (!borrowed) {
        return Result<ObjectHandle>::Failure(borrowed.Error());
    }

    const auto rig = borrowed.Value().Get();
    if (!rig) {
        return Result<ObjectHandle>::Failure(rig.Error());
    }

    const auto inspected =
        unreal_module_rigs::Inspect(*rig.Value(), *registry.Names(), allocator_, info);
    return inspected ? Move(opened) : Result<ObjectHandle>::Failure(inspected.Error());
}

Result<void> UnrealModuleRigs::Collect(Span<const ExchangeControlRigModule> modules,
                                       Array<ObjectHandle>& out) const noexcept {
    for (const ExchangeControlRigModule& module : modules) {
        const ObjectHandle* found = nullptr;
        for (usize index = 0; index < infos_.Size(); ++index) {
            if (infos_[index].id == module.rig && infos_[index].isUsable) {
                found = &handles_[index];
            }
        }

        if (auto added = found != nullptr ? out.TryPushBack(*found)
                                          : Result<void>::Failure(ErrorCode::NotFound);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
