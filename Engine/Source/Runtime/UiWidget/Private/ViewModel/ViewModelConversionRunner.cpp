#include "ViewModelConversionRunner.h"
#include "ViewModelSourcePathWatch.h"

#include <Object/PropertyPath.h>

namespace rocks::ui {

ViewModelConversionRunner::ViewModelConversionRunner(Allocator& allocator,
                                                     FunctionHandle function) noexcept
    : call_(allocator, Move(function)), roots_(allocator) {
}

Result<SharedPtr<ViewModelConversionRunner>>
ViewModelConversionRunner::Create(Allocator& allocator, ObjectRegistry& objects,
                                  const SharedPtr<const ViewModelViewData>& view, usize conversion,
                                  Span<const ObjectHandle> roots, ObjectHandle self,
                                  WidgetFieldBindings::Setter write) noexcept {
    using Made = Result<SharedPtr<ViewModelConversionRunner>>;
    if (!view || conversion >= view->conversions.Size()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    const CompiledViewModelConversion& compiled = view->conversions[conversion];
    if (roots.Size() != compiled.arguments.Size()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto function = objects.Types().FindFunction(compiled.owner, compiled.function);
    if (!function) {
        return Made::Failure(function.Error());
    }

    auto made =
        SharedPtr<ViewModelConversionRunner>::TryMake(allocator, allocator, Move(function.Value()));
    if (!made) {
        return made;
    }

    ViewModelConversionRunner& runner = *made.Value();
    if (auto prepared = runner.call_.Prepare(); !prepared) {
        return Made::Failure(prepared.Error());
    }

    if (auto copied = runner.roots_.TryAppend(roots); !copied) {
        return Made::Failure(copied.Error());
    }

    runner.view_ = view;
    runner.conversion_ = conversion;
    runner.self_ = compiled.member ? self : ObjectHandle{};
    runner.write_ = Move(write);
    return made;
}

Result<bool> ViewModelConversionRunner::Execute(ObjectRegistry& objects,
                                                ObjectHandle target) noexcept {
    const CompiledViewModelConversion& compiled = view_->conversions[conversion_];
    const auto access = objects.OwnerAccess();
    FieldValue value(objects.ObjectAllocator());
    for (usize index = 0; index < compiled.arguments.Size(); ++index) {
        const CompiledViewModelConversionArgument& argument = compiled.arguments[index];
        if (argument.constant) {
            if (auto set = call_.SetArgument(objects, access, index, argument.constantValue);
                !set) {
                return Result<bool>::Failure(set.Error());
            }

            continue;
        }

        const ObjectHandle root = roots_[index];
        const ObjectHandle end =
            root.IsNull()
                ? ObjectHandle{}
                : ViewModelSourcePathWatch::Walk(
                      objects, root, Span<const Guid>(argument.path, argument.pathLength));
        if (end.IsNull()) {
            emptyOptional_ = EmptyArgumentsOptional(objects, index);
            return Result<bool>::Success(false);
        }

        const PathStep step{argument.field};
        if (auto read = PathRead(objects, access, PathTarget(end), PropertyPath{{&step, 1}}, value);
            !read) {
            return Result<bool>::Failure(read.Error());
        }

        if (auto set = call_.SetArgument(objects, access, index, value); !set) {
            return Result<bool>::Failure(set.Error());
        }
    }

    if (auto called = call_.Invoke(objects, access, self_); !called) {
        return Result<bool>::Failure(called.Error());
    }

    if (auto read = call_.ReadResult(value); !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (auto written = write_.Execute(objects, target, value); !written) {
        return Result<bool>::Failure(written.Error());
    }

    return Result<bool>::Success(true);
}

bool ViewModelConversionRunner::EmptyArgumentsOptional(ObjectRegistry& objects,
                                                       usize from) const noexcept {
    const CompiledViewModelConversion& compiled = view_->conversions[conversion_];
    for (usize index = from; index < compiled.arguments.Size(); ++index) {
        const CompiledViewModelConversionArgument& argument = compiled.arguments[index];
        if (argument.constant) {
            continue;
        }

        const ObjectHandle root = roots_[index];
        const bool empty = root.IsNull() ||
                           ViewModelSourcePathWatch::Walk(
                               objects, root, Span<const Guid>(argument.path, argument.pathLength))
                               .IsNull();
        const bool optional = argument.kind == ViewModelSourceKind::Definition &&
                              view_->definitions[argument.source].optional;
        if (empty && !optional) {
            return false;
        }
    }

    return true;
}

bool ViewModelConversionRunner::LastEmptyWasOptional() const noexcept {
    return emptyOptional_;
}

} // namespace rocks::ui
