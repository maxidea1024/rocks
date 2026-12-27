#include "ClipRetargetChoices.h"

#include "ClipRetargetExitCode.h"
#include "RetargetGameValueText.h"

#include <AssetCommandlets/ContinueCommand.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <IkRig/IkRig.generated.h>
#include <Object/ObjectRegistry.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetargetCommandlets/ClipRetargetCommandlet.h>

namespace rocks::commandlet_host {

namespace ClipRetargetChoices_cpp {

namespace {

// rows에서 이름이 text인 것이다. 없으면 null이다.
template <class T>
const T* FindNamed(NamePool& names, const Array<T>& rows, StringView text) noexcept {
    // 에셋을 이미 읽었으므로 그 이름은 모두 풀에 있다.
    auto name = names.TryFind(text);
    if (!name || name.Value().IsNone()) {
        return nullptr;
    }

    for (const T& row : rows) {
        if (row.name == name.Value()) {
            return &row;
        }
    }

    return nullptr;
}

} // namespace

} // namespace ClipRetargetChoices_cpp

Result<int32> ClipRetargetChoices::ReadProfiles(CommandletOutput& output, EditSession& session,
                                                const ClipRetargetArguments& arguments,
                                                const PoseRetarget& asset) noexcept {
    using namespace ClipRetargetChoices_cpp;
    for (const StringView text : arguments.profiles) {
        const RetargetProfile* const profile =
            FindNamed(session.types.Names(), asset.profiles, text);
        if (profile == nullptr) {
            return Fail(output, *session.context->allocator, ClipRetargetName, ClipRetargetFailed,
                        "NotFound: {}: the retarget has no profile {}", arguments.retarget, text);
        }

        if (auto added = profiles_.TryPushBack(profile->name); !added) {
            return Result<int32>::Failure(added.Error());
        }
    }

    return Result<int32>::Success(ContinueCommand);
}

Result<int32> ClipRetargetChoices::ReadGameValues(CommandletOutput& output, EditSession& session,
                                                  const ClipRetargetArguments& arguments,
                                                  const PoseRetarget& asset) noexcept {
    using namespace ClipRetargetChoices_cpp;
    Allocator& allocator = *session.context->allocator;
    for (const StringView argument : arguments.gameValues) {
        StringView name = argument;
        StringView text;
        (void)argument.Split("=", name, text, StringComparison::CaseSensitive);
        const RetargetGameValueInfo* const info =
            FindNamed(session.types.Names(), asset.gameValues, name);
        if (info == nullptr) {
            return Fail(output, allocator, ClipRetargetName, ClipRetargetFailed,
                        "NotFound: {}: the retarget has no game value {}", arguments.retarget,
                        name);
        }

        RetargetGameValue value;
        if (!ReadGameValue(info->name, info->kind, text, value)) {
            return Fail(output, allocator, ClipRetargetName, ClipRetargetFailed,
                        "InvalidArgument: --game-value={}: the value has to be {}", argument,
                        GameValueForm(info->kind));
        }

        for (const RetargetGameValue& given : gameValues_) {
            if (given.name == value.name) {
                return Fail(output, allocator, ClipRetargetName, ClipRetargetFailed,
                            "AlreadyExists: --game-value={}: the value is given twice", argument);
            }
        }

        if (auto added = gameValues_.TryPushBack(value); !added) {
            return Result<int32>::Failure(added.Error());
        }
    }

    return Result<int32>::Success(ContinueCommand);
}

Result<int32> ClipRetargetChoices::Read(CommandletOutput& output, EditSession& session,
                                        const ClipRetargetArguments& arguments,
                                        AssetId retarget) noexcept {
    if (arguments.profiles.IsEmpty() && arguments.gameValues.IsEmpty()) {
        return Result<int32>::Success(ContinueCommand);
    }

    Allocator& allocator = *session.context->allocator;
    EditorPackageSet& packages = session.service->Packages();
    AssetDiagnostic failure;
    auto package = packages.Open(retarget, nullptr, &failure);
    if (!package) {
        return WriteFailure(output, allocator, ClipRetargetName, arguments.retarget,
                            session.diagnostics, failure, package.Error());
    }

    const ObjectRegistry& registry = packages.Registry();
    auto handle = registry.FindChild(packages.Access(), package.Value(), "");
    if (!handle) {
        return WriteFailure(output, allocator, ClipRetargetName, arguments.retarget,
                            session.diagnostics, failure, handle.Error());
    }

    auto borrowed = packages.Registry().Resolve<PoseRetarget>(packages.Access(), handle.Value());
    if (!borrowed) {
        return WriteFailure(output, allocator, ClipRetargetName, arguments.retarget,
                            session.diagnostics, failure, borrowed.Error());
    }

    auto asset = borrowed.Value().Get();
    if (!asset) {
        return WriteFailure(output, allocator, ClipRetargetName, arguments.retarget,
                            session.diagnostics, failure, asset.Error());
    }

    auto code = ReadProfiles(output, session, arguments, *asset.Value());
    return code && code.Value() == ContinueCommand
               ? ReadGameValues(output, session, arguments, *asset.Value())
               : Move(code);
}

} // namespace rocks::commandlet_host
