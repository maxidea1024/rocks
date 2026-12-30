#include "ControlRigCookFunctions.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRigTools/ControlRigDocumentNodeRegistry.h>
#include <ControlRigTools/ControlRigFunctionReferences.h>
#include <Core/Move.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphMigration.h>
#include <Object/ObjectRegistry.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

const ControlRigCookFunctions::Rig* ControlRigCookFunctions::FindRig(Guid id) const noexcept {
    for (const UniquePtr<Rig>& rig : rigs_) {
        if (rig->id == id) {
            return rig.Get();
        }
    }

    return nullptr;
}

const nodegraph::GraphDocument* ControlRigCookFunctions::Find(Guid rig) const noexcept {
    const Rig* const found = FindRig(rig);
    return found != nullptr && found->isFound ? &found->document : nullptr;
}

Result<void> ControlRigCookFunctions::Read(const CookContext& context, ObjectHandle object,
                                           const ControlRigDocumentNodeRegistry& nodes,
                                           Rig* copy) noexcept {
    Array<Guid> found(allocator_);
    {
        auto borrowed = context.registry->Resolve<ControlRig>(context.access, object);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<ControlRig*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const ControlRig& rig = *value.Value();
        if (copy != nullptr) {
            // 옛 버전의 노드는 옮긴 것으로 담는다.
            nodegraph::GraphDocument migrated(allocator_);
            auto document =
                nodegraph::MigratedGraphDocument(rig.document, nodes.Registry(), migrated);
            auto cloned = document
                              ? nodegraph::CloneGraphDocument(*document.Value(), copy->document)
                              : Result<void>::Failure(document.Error());
            if (!cloned) {
                return cloned;
            }

            copy->isFound = true;
        } else {
            root_ = rig.Id().value;
        }

        if (auto collected =
                CollectControlRigFunctionRigs(rig.document, rig.Id().value, nodes.Names(), found);
            !collected) {
            return collected;
        }
    }

    for (const Guid id : found) {
        // 되돌아온 것은 컴파일러가 지금 컴파일하는 문서에서 찾는다.
        if (id == root_ || FindRig(id) != nullptr) {
            continue;
        }

        auto added = UniquePtr<Rig>::TryMake(allocator_, allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->id = id;
        if (auto pushed = rigs_.TryPushBack(Move(added.Value())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCookFunctions::Open(const CookContext& context,
                                           const ControlRigDocumentNodeRegistry& nodes,
                                           Rig& rig) noexcept {
    const auto skip = [](ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory ? Result<void>::Failure(error)
                                               : Result<void>::Success();
    };
    AssetDiagnostic failure;
    auto package = context.dependencies->Open(AssetId{rig.id}, &failure);
    if (!package) {
        return skip(package.Error());
    }

    auto object = context.registry->FindChild(context.access, package.Value(), "");
    if (!object) {
        return skip(object.Error());
    }

    auto type = context.registry->AcquireType(context.access, object.Value());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    return type.Value().Id() == TypeIdOf<ControlRig>() ? Read(context, object.Value(), nodes, &rig)
                                                       : Result<void>::Success();
}

Result<void> ControlRigCookFunctions::Gather(const CookContext& context, ObjectHandle rig,
                                             const ControlRigDocumentNodeRegistry& nodes) noexcept {
    rigs_.Clear();
    if (context.dependencies == nullptr) {
        return Result<void>::Success();
    }

    if (auto read = Read(context, rig, nodes, nullptr); !read) {
        return read;
    }

    // 여는 동안 늘어난다.
    for (usize index = 0; index < rigs_.Size(); ++index) {
        if (auto opened = Open(context, nodes, *rigs_[index]); !opened) {
            return opened;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
