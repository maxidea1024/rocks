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
    if (kind == audio::ControlCurveKind::Custom) {
        auto flattened =
            source.custom.TryFlattenInto(packages.Registry(), packages.Access(), custom);
        customFound = flattened.IsOk();
        if (!flattened && flattened.Error() == ErrorCode::OutOfMemory) {
            return flattened;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
