#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigRecord.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/AssetSubobjectEdits.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRig/IkSolverDefinition.h>
#include <IkRigTools/IkSolverLinkEditor.h>
#include <Object/PropertyPath.h>

namespace rocks::editor {

namespace ik_rig_record {

constexpr StringView SolversField = "solvers";
constexpr StringView SolverName = "Solver";

Result<void> ToResult(const CommandResult& result) noexcept {
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    // 까닭만 있고 오류가 없는 거부도 있다.
    return Result<void>::Failure(result.error != ErrorCode::None ? result.error : ErrorCode::Busy);
}

StringView HeadOf(StringView path) noexcept {
    const usize dot = path.Find(".");
    return dot == StringView::NotFound ? path : path.SliceBytes(0, dot);
}

// outer 아래에서 쓰지 않는 첫 이름이다. 지운 것의 이름은 다시 쓸 수 있다.
Result<String> FreeName(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle outer) noexcept {
    String name(registry.ObjectAllocator());
    if (auto assigned = name.TryAssign(SolverName); !assigned) {
        return Result<String>::Failure(assigned.Error());
    }

    for (usize number = 2;; ++number) {
        const auto taken = registry.FindChild(access, outer, name.View());
        if (!taken) {
            return taken.Error() == ErrorCode::NotFound ? Result<String>::Success(Move(name))
                                                        : Result<String>::Failure(taken.Error());
        }

        auto next = TryFormat(registry.ObjectAllocator(), "{}_{}", SolverName, number);
        if (!next) {
            return next;
        }

        name = Move(next.Value());
    }
}

} // namespace ik_rig_record

IkRigRecord::IkRigRecord(const IkRigRecordArgs& args) noexcept : args_(args) {
}

IkRigRecord::~IkRigRecord() noexcept {
    if (transaction_ != 0) {
        (void)Finish(Result<void>::Failure(ErrorCode::Cancelled));
    }
}

ObjectRegistry& IkRigRecord::Registry() const noexcept {
    return args_.packages->Registry();
}

ObjectAccessContext IkRigRecord::Access() const noexcept {
    return args_.packages->Access();
}

Result<void> IkRigRecord::Begin(StringView title) noexcept {
    const CommandResult begun =
        args_.commands->BeginTransaction({.document = args_.document->Id()}, title);
    if (begun.IsSuccess()) {
        transaction_ = begun.transactionId;
        title_ = title;
    }

    return ik_rig_record::ToResult(begun);
}

Result<void> IkRigRecord::Finish(Result<void> done) noexcept {
    if (transaction_ == 0) {
        return done;
    }

    CommandResult last{};
    if (!done) {
        last.status = CommandStatus::Failed;
        last.error = done.Error();
    }

    const uint64 transaction = transaction_;
    transaction_ = 0;
    return ik_rig_record::ToResult(FinishCommandScope(*args_.commands, args_.document->Id(),
                                                      transaction, last, "edit the IK rig"));
}

Result<Guid> IkRigRecord::FieldOf(ObjectHandle object, StringView path) const noexcept {
    PropertyPathBuffer parsed;
    auto found =
        ParsePropertyPath(Registry(), Access(), object, ik_rig_record::HeadOf(path), parsed);
    return found ? Result<Guid>::Success(parsed.steps[0].fieldId)
                 : Result<Guid>::Failure(found.Error());
}

Result<void> IkRigRecord::Write(ObjectHandle object, Span<const StringView> fields,
                                const ObjectWrite& write) noexcept {
    Array<Guid> ids(Registry().ObjectAllocator());
    for (const StringView field : fields) {
        auto id = FieldOf(object, field);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        bool isListed = false;
        for (const Guid& listed : ids) {
            isListed = isListed || listed == id.Value();
        }

        if (!isListed) {
            if (auto added = ids.TryPushBack(id.Value()); !added) {
                return added;
            }
        }
    }

    const ObjectHandle targets[] = {object};
    return ik_rig_record::ToResult(args_.commands->EditFields(
        {.document = args_.document->Id(), .transactionId = transaction_}, targets, ids.View(),
        write, title_));
}

Result<void> IkRigRecord::WriteRig(Span<const StringView> fields, const RigWrite& write) noexcept {
    return Write(args_.rig, fields,
                 ObjectWrite::CreateLambda([&](ObjectHandle target, uint32) noexcept {
                     auto borrowed = Registry().ResolveForWrite<IkRig>(Access(), target);
                     auto rig = borrowed ? borrowed.Value().Get()
                                         : Result<IkRig*>::Failure(borrowed.Error());
                     return rig ? write.Execute(*rig.Value()) : Result<bool>::Failure(rig.Error());
                 }));
}

Result<void> IkRigRecord::WriteSolver(ObjectHandle solver, const SolverWrite& write) noexcept {
    Array<StringView> fields(Registry().ObjectAllocator());
    {
        auto borrowed = Registry().Resolve<IkSolverDefinition>(Access(), solver);
        auto definition = borrowed ? borrowed.Value().Get()
                                   : Result<IkSolverDefinition*>::Failure(borrowed.Error());
        if (!definition) {
            return Result<void>::Failure(definition.Error());
        }

        for (const IkSolverLink& link : definition.Value()->Links().fields) {
            auto added = fields.TryPushBack(link.path);
            if (added && !link.followingBonePath.IsEmpty()) {
                added = fields.TryPushBack(link.followingBonePath);
            }

            if (!added) {
                return added;
            }
        }
    }

    if (fields.IsEmpty()) {
        return Result<void>::Success();
    }

    return Write(solver, fields.View(),
                 ObjectWrite::CreateLambda([&](ObjectHandle target, uint32) noexcept {
                     IkSolverLinkEditor editor(Registry(), Access(), target);
                     const auto opened = editor.Open();
                     return opened ? write.Execute(editor) : Result<bool>::Failure(opened.Error());
                 }));
}

Result<ObjectHandle> IkRigRecord::AddSolver(TypeId type) noexcept {
    using namespace ik_rig_record;
    using Added = Result<ObjectHandle>;
    const auto field = FieldOf(args_.rig, SolversField);
    if (!field) {
        return Added::Failure(field.Error());
    }

    auto name = FreeName(Registry(), Access(), args_.rig);
    if (!name) {
        return Added::Failure(name.Error());
    }

    auto made = NewAssetSubobjectRecorded(args_.document->History(), *args_.packages, args_.rig,
                                          type, name.Value().View(), {args_.rig, field.Value()});
    if (!made) {
        return made;
    }

    const StringView fields[] = {SolversField};
    const auto listed = EditRig(fields, [&](IkRig& rig) noexcept {
        const auto added = Registry().AddReference(Access(), args_.rig, rig.solvers, made.Value());
        return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
    });
    return listed ? Move(made) : Added::Failure(listed.Error());
}

Result<void> IkRigRecord::RemoveSolvers(Span<const uint32> indices) noexcept {
    using namespace ik_rig_record;
    const auto field = FieldOf(args_.rig, SolversField);
    if (!field) {
        return Result<void>::Failure(field.Error());
    }

    Array<AssetSubobjectRemoval> removed(Registry().ObjectAllocator());
    const StringView fields[] = {SolversField};
    auto taken = EditRig(fields, [&](IkRig& rig) noexcept -> Result<bool> {
        for (usize at = rig.solvers.Size(); at > 0; --at) {
            const uint32 index = static_cast<uint32>(at - 1);
            bool isChosen = false;
            for (const uint32 chosen : indices) {
                isChosen = isChosen || chosen == index;
            }

            if (!isChosen) {
                continue;
            }

            const ObjectHandle solver = rig.solvers.View()[index];
            if (auto cut = Registry().RemoveReferenceAt(Access(), args_.rig, rig.solvers, index);
                !cut) {
                return Result<bool>::Failure(cut.Error());
            }

            bool isListed = solver.IsNull();
            for (const AssetSubobjectRemoval& other : removed) {
                isListed = isListed || other.object == solver;
            }

            if (!isListed) {
                if (auto added = removed.TryPushBack({solver, {args_.rig, field.Value()}});
                    !added) {
                    return Result<bool>::Failure(added.Error());
                }
            }
        }

        // 같은 솔버가 목록에 두 번 있으면 남은 줄이 아직 쓴다.
        for (usize at = removed.Size(); at > 0; --at) {
            bool isUsed = false;
            for (const ObjectHandle kept : rig.solvers.View()) {
                isUsed = isUsed || kept == removed[at - 1].object;
            }

            if (isUsed) {
                (void)removed.TryRemoveAt(at - 1);
            }
        }

        return Result<bool>::Success(true);
    });
    if (!taken || removed.IsEmpty()) {
        return taken;
    }

    return DestroyAssetSubobjectsRecorded(args_.document->History(), *args_.packages,
                                          removed.View());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
