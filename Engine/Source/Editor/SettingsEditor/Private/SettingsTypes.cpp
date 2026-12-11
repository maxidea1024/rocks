#include "SettingsTypes.h"

#include "SettingsEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <ModuleLoader/ModuleLoader.h>

namespace rocks::editor {

SettingsTypes::SettingsTypes(Allocator& allocator) noexcept
    : types_(allocator), registrations_(types_, allocator) {
}

SettingsTypes::~SettingsTypes() noexcept {
    if (loader_ != nullptr) {
        loader_->DetachTypeRegistrar(registrations_);
        loader_ = nullptr;
    }

    if (auto shut = types_.Shutdown(); !shut) {
        Log::Error(LogSettingsEditor, "The settings type registry did not shut down ({Error})",
                   ErrorCodeName(shut.Error()));
    }
}

Result<void> SettingsTypes::Attach(ModuleLoader& loader) noexcept {
    if (loader_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const ModuleLoadReport report = loader.AttachTypeRegistrar(registrations_);
    if (!report.IsOk()) {
        Log::Error(LogSettingsEditor,
                   "The settings types could not be registered: module {Module} failed at {Stage} "
                   "({Code}): {Message}",
                   StringView(report.failed), StringView(report.stage),
                   StringView(ModuleLoadCodeName(report.code)), StringView(report.message));
        return Result<void>::Failure(report.error != ErrorCode::None ? report.error
                                                                     : ErrorCode::InvalidArgument);
    }

    loader_ = &loader;
    return Result<void>::Success();
}

} // namespace rocks::editor
