#include <Base/Compiler.h>

#include <PlumeSchema/PlumeSavedStaticSwitches.h>

#include <Core/Move.h>
#include <PlumeSchema/PlumeStaticSwitchRecipe.h>

// 저장 값 기준 static switch 목록이다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.5절).
namespace rocks {

Result<void> PlumeCollectSavedStaticSwitches(NamePool& names,
                                             Span<const PlumeMaterialStaticBoolParameter> bindings,
                                             Array<PlumeStaticSwitchValue>& out,
                                             usize* badBinding) noexcept {
    out.Clear();
#if ROCKS_WITH_EDITOR_DATA
    for (usize index = 0; index < bindings.Size(); ++index) {
        const PlumeMaterialStaticBoolParameter& binding = bindings[index];
        Optional<bool> value = binding.staticValue;
        if (!value.HasValue() && !binding.staticVariableName.IsNone()) {
            value = binding.resolvedStaticValue;
        }

        if (!value.HasValue() || binding.materialParameterName.IsNone()) {
            continue;
        }

        auto lease = names.Acquire(binding.materialParameterName);
        if (!lease) {
            out.Clear();
            return Result<void>::Failure(lease.Error());
        }

        if (!PlumeStaticSwitchNameValid(lease.Value().View())) {
            if (badBinding != nullptr) {
                *badBinding = index;
            }

            out.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        PlumeStaticSwitchValue item(out.GetAllocator());
        if (auto assigned = item.name.TryAssign(lease.Value().View()); !assigned) {
            out.Clear();
            return assigned;
        }

        item.value = value.Value();
        if (auto pushed = out.TryPushBack(Move(item)); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    if (auto made = PlumeCanonicalizeStaticSwitches(out); !made) {
        out.Clear();
        return made;
    }

    return Result<void>::Success();
#else
    (void)names;
    (void)bindings;
    (void)badBinding;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks
