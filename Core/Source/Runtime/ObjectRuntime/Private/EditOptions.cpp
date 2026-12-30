#include <Object/EditOptions.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Text/NamePool.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

// 후보 함수 호출이다(Docs/Design/EditorMetadata 2.5절).
namespace rocks {

namespace {

bool HasOption(const Array<String>& list, StringView value) noexcept {
    for (const String& item : list) {
        if (item.View() == value) {
            return true;
        }
    }

    return false;
}

// 한 대상의 후보를 out에 모은다(중복 없이, 결과 순서).
Result<void> CollectOptions(const EditConditionTarget& target, const EditConditionOwner& owner,
                            const FieldEditorMeta& meta, Array<String>& out) noexcept {
    ObjectHandle self{};
    if (!meta.optionsStatic) {
        if (owner.target.GetKind() != PathTarget::Kind::Object ||
            owner.ownerPath.steps.Size() != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        self = owner.target.Object();
    }

    auto function = target.types->FindFunction(meta.optionsType, meta.options);
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    FunctionCall call(*target.allocator, Move(function.Value()));
    if (auto prepared = call.Prepare(); !prepared) {
        return prepared;
    }

    if (auto invoked = call.Invoke(*target.registry, *target.access, self); !invoked) {
        return invoked;
    }

    if (call.FunctionError() != ErrorCode::None) {
        return Result<void>::Failure(call.FunctionError());
    }

    const auto add = [&](StringView value) noexcept {
        if (HasOption(out, value)) {
            return Result<void>::Success();
        }

        String copy(out.GetAllocator());
        if (auto assigned = copy.TryAssign(value); !assigned) {
            return assigned;
        }

        return out.TryPushBack(Move(copy));
    };
    if (const Array<String>* strings = call.ResultValue<Array<String>>(); strings != nullptr) {
        for (const String& value : *strings) {
            if (auto added = add(value.View()); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    if (const Array<Name>* names = call.ResultValue<Array<Name>>(); names != nullptr) {
        NamePool* pool = target.registry->Names();
        if (pool == nullptr) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        for (const Name& name : *names) {
            auto lease = pool->Acquire(name);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            if (auto added = add(lease.Value().View()); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::TypeMismatch);
}

} // namespace

Result<void> CallEditOptions(const EditConditionTarget& target, const FieldEditorMeta& meta,
                             Array<String>& out) noexcept {
    out.Clear();
    if (meta.options == Guid{}) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (target.registry == nullptr || target.access == nullptr || target.types == nullptr ||
        target.allocator == nullptr || target.owners.Size() == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<String> current(out.GetAllocator());
    for (usize index = 0; index < target.owners.Size(); ++index) {
        current.Clear();
        if (auto collected = CollectOptions(target, target.owners[index], meta, current);
            !collected) {
            out.Clear();
            return collected;
        }

        if (index == 0) {
            out = Move(current);
            current = Array<String>(out.GetAllocator());
            // static 함수는 대상과 무관하므로 한 번만 부른다.
            if (meta.optionsStatic) {
                break;
            }

            continue;
        }

        // 교집합: 첫 대상 순서를 지키며 이 대상에 없는 후보를 뺀다.
        Array<String> kept(out.GetAllocator());
        for (String& item : out) {
            if (HasOption(current, item.View())) {
                if (auto pushed = kept.TryPushBack(Move(item)); !pushed) {
                    out.Clear();
                    return pushed;
                }
            }
        }

        out = Move(kept);
    }

    return Result<void>::Success();
}

} // namespace rocks
#endif
