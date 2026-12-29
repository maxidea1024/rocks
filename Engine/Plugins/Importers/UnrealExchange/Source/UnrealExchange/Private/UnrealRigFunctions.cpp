#include "UnrealRigFunctions.h"

#include <AssetDatabase/AssetImporter.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigFunctionReferences.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphMigration.h>
#include <Object/ObjectRegistry.h>

#include "ExchangeJsonRead.h"

namespace rocks::exchange_detail {

namespace unreal_rig_functions {

inline constexpr LogCategory LogUnrealRigFunctions{"UnrealRigFunctions"};

} // namespace unreal_rig_functions

const nodegraph::GraphDocument* UnrealRigFunctions::Find(Guid rig) const noexcept {
    for (const UniquePtr<Rig>& item : rigs_) {
        if (item->id == rig) {
            return item->isFound ? &item->document : nullptr;
        }
    }

    return nullptr;
}

Result<void> UnrealRigFunctions::Add(Guid id) noexcept {
    for (const UniquePtr<Rig>& item : rigs_) {
        if (item->id == id) {
            return Result<void>::Success();
        }
    }

    auto added = UniquePtr<Rig>::TryMake(allocator_, allocator_);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    added.Value()->id = id;
    return rigs_.TryPushBack(Move(added.Value()));
}

Result<void> UnrealRigFunctions::Gather(AssetImportContext& context, const ExchangeAsset& asset,
                                        const OrderedMap<String, AssetId>& references) noexcept {
    // 그래프의 형식은 변환이 검사한다. 여기서는 읽을 수 있는 것만 본다.
    const JsonValue graphs = Member(asset.data, "graphs");
    for (usize graph = 0; graphs.IsArray() && graph < graphs.Size(); ++graph) {
        const JsonValue nodes = Member(graphs.At(graph), "nodes");
        for (usize node = 0; nodes.IsArray() && node < nodes.Size(); ++node) {
            StringView kind;
            StringView owner;
            const JsonValue item = nodes.At(node);
            if (!ReadString(Member(item, "kind"), kind) || kind != "FunctionReference" ||
                !ReadString(Member(Member(Member(item, "function"), "owner"), "objectPath"),
                            owner) ||
                owner == asset.objectPath) {
                continue;
            }

            const AssetId* const found = references.Find(owner);
            const auto added =
                found != nullptr && !found->IsNull() ? Add(found->value) : Result<void>::Success();
            if (!added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    if (rigs_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto nodes = UniquePtr<ControlRigDocumentNodeRegistry>::TryMake(
        allocator_, allocator_, *context.Registry().Names(), EngineRigNodes());
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    nodes_ = Move(nodes.Value());
    auto done = nodes_->Update();
    for (usize index = 0; index < rigs_.Size() && done; ++index) {
        done = Open(context, *rigs_[index]);
    }

    return done;
}

Result<void> UnrealRigFunctions::Open(AssetImportContext& context, Rig& rig) noexcept {
    const auto opened = context.OpenAsset(AssetId{rig.id});
    const auto copied =
        opened ? Copy(context, opened.Value(), rig) : Result<void>::Failure(opened.Error());
    if (copied || copied.Error() == ErrorCode::OutOfMemory) {
        return copied ? Result<void>::Success() : Result<void>::Failure(copied.Error());
    }

    Log::Warning(unreal_rig_functions::LogUnrealRigFunctions,
                 "The Control Rig {Rig} cannot be opened ({Error}); the nodes that call its "
                 "functions are not imported",
                 rig.id, ErrorCodeName(copied.Error()));
    return Result<void>::Success();
}

Result<void> UnrealRigFunctions::Copy(AssetImportContext& context, ObjectHandle object,
                                      Rig& rig) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    Array<Guid> called(allocator_);
    {
        auto borrowed = context.Registry().Resolve<ControlRig>(context.Access(), object);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        const auto source = borrowed.Value().Get();
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        // 옛 버전의 노드는 옮긴 것으로 담는다.
        nodegraph::GraphDocument migrated(allocator_);
        const auto document = nodegraph::MigratedGraphDocument(source.Value()->document,
                                                               nodes_->Registry(), migrated);
        auto done = document ? nodegraph::CloneGraphDocument(*document.Value(), rig.document)
                             : Result<void>::Failure(document.Error());
        done = done ? CollectControlRigFunctionRigs(rig.document, rig.id, nodes_->Names(), called)
                    : Move(done);
        if (!done) {
            return done;
        }
    }

    rig.isFound = true;
    for (const Guid id : called) {
        if (auto added = Add(id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
#else
    (void)context;
    (void)object;
    (void)rig;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks::exchange_detail
