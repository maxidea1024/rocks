#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlPatchInputState.h"

#include "EditorAssetName.h"
#include "EditorAssetRead.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlBus.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/Modulation/ControlParameter.h>
#include <AudioAssets/Modulation/ControlPatch.generated.h>
#include <AudioAssets/Modulation/ControlPatch.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// handle의 객체와 이름을 읽는다. 찾지 못하면 null이고 state에 적는다.
template <class T>
Result<const T*> ReadReference(EditorPackageSet& packages, ObjectHandle handle,
                               ControlReferenceState& state, String& name) noexcept {
    using Read = Result<const T*>;
    name.Clear();
    if (handle.IsNull()) {
        state = ControlReferenceState::Unset;
        return Read::Success(nullptr);
    }

    auto value = ReadAs<T>(packages.Registry(), packages.Access(), handle);
    if (!value || value.Value() == nullptr) {
        state = ControlReferenceState::Missing;
        return Read::Success(nullptr);
    }

    state = ControlReferenceState::Set;
    if (auto named = ReadAssetName(packages, handle, name); !named) {
        return Read::Failure(named.Error());
    }

    return value;
}

Result<void> ReadAxis(EditorPackageSet& packages, ObjectHandle parameter,
                      ControlPatchAxis& out) noexcept {
    auto read = ReadReference<ControlParameter>(packages, parameter, out.state, out.name);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    out.values = read.Value() != nullptr
                     ? read.Value()->Values()
                     : audio::DefaultControlParameter(audio::ControlParameterKind::Linear);
    return Result<void>::Success();
}

} // namespace

Result<void> ControlPatchInputState::Read(EditorPackageSet& packages, const ControlPatch& patch,
                                          usize index) noexcept {
    const ControlPatchInput& source = patch.inputs[index];
    bypass = patch.bypass;
    kind = static_cast<audio::ControlCurveKind>(source.curve);
    scalar = source.scalar;
    if (auto read = ReadAxis(packages, patch.outputParameter.Handle(), output); !read) {
        return read;
    }

    auto busRead = ReadReference<ControlBus>(packages, source.bus.Handle(), bus, busName);
    if (!busRead) {
        return Result<void>::Failure(busRead.Error());
    }

    const ObjectHandle parameter =
        busRead.Value() != nullptr ? busRead.Value()->parameter.Handle() : ObjectHandle();
    if (auto read = ReadAxis(packages, parameter, input); !read) {
        return read;
    }

    customFound = true;
    externalCurve = ControlReferenceState::Unset;
    externalCurveName.Clear();
    if (kind == audio::ControlCurveKind::Custom) {
        auto external = ReadReference<FloatCurveAsset>(packages, source.custom.asset.Handle(),
                                                       externalCurve, externalCurveName);
        if (!external) {
            return Result<void>::Failure(external.Error());
        }

        auto flattened =
            source.custom.TryFlattenInto(packages.Registry(), packages.Access(), custom);
        customFound = flattened.IsOk();
        if (!flattened && flattened.Error() == ErrorCode::OutOfMemory) {
            return flattened;
        }
    }

    return Result<void>::Success();
}

ControlPatchProblem FindControlPatchProblem(const ControlPatchInputState& state) noexcept {
    const ControlPatchAxis* const axes[] = {&state.input, &state.output};
    for (const ControlPatchAxis* axis : axes) {
        if (axis->state == ControlReferenceState::Missing) {
            return ControlPatchProblem::ParameterMissing;
        }

        if (!audio::ValidateControlParameter(axis->values)) {
            return ControlPatchProblem::ParameterOutOfRange;
        }
    }

    if (!state.customFound) {
        return ControlPatchProblem::CurveMissing;
    }

    return state.scalar >= audio::ControlCurveMinScalar &&
                   state.scalar <= audio::ControlCurveMaxScalar
               ? ControlPatchProblem::None
               : ControlPatchProblem::ScalarOutOfRange;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
