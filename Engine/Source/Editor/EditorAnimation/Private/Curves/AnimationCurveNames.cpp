#include "AnimationCurveNames.h"

#include "../AnimationNameSearch.h"
#include "../EditorAnimationLog.h"
#include "AnimationCurveEditing.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_curve_names {

constexpr TextLiteral CannotEditText =
    Loc("AnimationCurves.Problem.CannotEdit", "The asset cannot be edited now.");
constexpr TextLiteral NoNameText =
    Loc("AnimationCurves.Problem.NoName", "Enter a name for the curve.");
constexpr TextLiteral BadNameText =
    Loc("AnimationCurves.Problem.BadName", "This name cannot be used.");
constexpr TextLiteral UsedNameText =
    Loc("AnimationCurves.Problem.UsedName", "Another curve already has this name.");

Result<void> ReadRegistered(EditorPackageSet& packages, ObjectHandle skeleton,
                            Array<Name>& out) noexcept {
    return ReadObject<Skeleton>(packages.Registry(), packages.Access(), skeleton,
                                [&out](const Skeleton& value) noexcept {
                                    for (const SkeletonCurveInfo& curve : value.curves) {
                                        if (auto added = out.TryPushBack(curve.name); !added) {
                                            return added;
                                        }
                                    }

                                    return Result<void>::Success();
                                });
}

} // namespace animation_curve_names

Result<void> CollectNewCurveNames(EditorPackageSet& packages, const AnimationCurveEditing& editing,
                                  Array<String>& out) noexcept {
    using namespace animation_curve_names;
    NamePool* const pool = editing.Names();
    if (pool == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const ObjectHandle skeleton = editing.Skeleton();
    Array<Name> registered(out.GetAllocator());
    if (!skeleton.IsNull()) {
        if (auto read = ReadRegistered(packages, skeleton, registered); !read) {
            if (read.Error() == ErrorCode::OutOfMemory) {
                return read;
            }

            Log::Warning(LogEditorAnimation,
                         "The curve names of the skeleton could not be read: {Error}",
                         ErrorCodeName(read.Error()));
            registered.Clear();
        }
    }

    Array<String> names(out.GetAllocator());
    auto done = AddAnimationNames(*pool, registered.View(), names);
    done = done ? CollectAnimationNames(packages, skeleton, AnimationNameKind::Curve, names)
                : Move(done);
    for (usize index = 0; done && index < names.Size(); ++index) {
        // 이미 있는 이름은 고를 수 없으므로 보이지 않는다.
        const auto name = pool->TryIntern(names[index].View());
        if (name && !editing.Draft().FindCurve(name.Value())) {
            done = out.TryPushBack(Move(names[index]));
        }
    }

    return done;
}

Text AnimationCurveNameProblem(const AnimationCurveEditing& editing, StringView name,
                               const Optional<uint32>& number) noexcept {
    using namespace animation_curve_names;
    NamePool* const pool = editing.Names();
    if (pool == nullptr) {
        return Text(CannotEditText);
    }

    const auto interned = pool->TryIntern(name);
    if (!interned) {
        return Text(BadNameText);
    }

    if (interned.Value().IsNone()) {
        return Text(NoNameText);
    }

    const Optional<uint32> used = editing.Draft().FindCurve(interned.Value());
    const bool isOwn = used && number && editing.CurveNumber(*used) == *number;
    return used && !isOwn ? Text(UsedNameText) : Text();
}

} // namespace rocks::editor
