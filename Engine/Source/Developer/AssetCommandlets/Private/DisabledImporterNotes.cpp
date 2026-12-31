#include "DisabledImporterNotes.h"

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/DisabledPluginImporters.h>
#include <Core/Text/Path.h>
#include <Projects/ProjectPluginSet.h>

namespace rocks::commandlet_host {

namespace {

StringView ProjectFileOf(const EditSession& session) noexcept {
    const ProjectPluginSet* plugins = session.plugins.Plugins();
    return plugins != nullptr ? plugins->ProjectFile() : StringView();
}

Result<void> WriteNote(CommandletOutput& output, Allocator& allocator, StringView command,
                       const EditSession& session, StringView target, StringView action,
                       const DisabledPluginImporter& disabled) noexcept {
    auto written = Fail(output, allocator, command, 0,
                        "note: {} {} by {} of the {} plugin, which {} turns off", target, action,
                        disabled.importer, disabled.pluginTitle, ProjectFileOf(session));
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

} // namespace

Result<void> NoteRecordedImporter(CommandletOutput& output, Allocator& allocator,
                                  StringView command, const EditSession& session, StringView asset,
                                  Guid importerId) noexcept {
    if (session.importers.FindById(importerId) != nullptr) {
        return Result<void>::Success();
    }

    const auto disabled = session.disabledImporters.FindById(importerId);
    return disabled.HasValue()
               ? WriteNote(output, allocator, command, session, asset, "was imported", *disabled)
               : Result<void>::Success();
}

Result<void> NoteReimportFailure(CommandletOutput& output, Allocator& allocator, StringView command,
                                 const EditSession& session, AssetId id) noexcept {
    const auto entry = session.service->Index().FindById(id);
    if (!entry || !entry.Value()->importRecord.CanReimport(id)) {
        return Result<void>::Success();
    }

    return NoteRecordedImporter(output, allocator, command, session, entry.Value()->path.View(),
                                entry.Value()->importRecord.importerId);
}

Result<void> NoteImportFailure(CommandletOutput& output, Allocator& allocator, StringView command,
                               const EditSession& session, StringView source,
                               StringView importer) noexcept {
    Optional<DisabledPluginImporter> disabled;
    if (!importer.IsEmpty()) {
        if (session.importers.FindByName(importer) == nullptr) {
            disabled = session.disabledImporters.FindByName(importer);
        }
    } else if (const auto extension = Path::Extension(source);
               extension && session.importers.FindByExtension(extension.Value()) == nullptr) {
        disabled = session.disabledImporters.FindByExtension(extension.Value());
    }

    return disabled.HasValue() ? WriteNote(output, allocator, command, session, source,
                                           "can be imported", *disabled)
                               : Result<void>::Success();
}

} // namespace rocks::commandlet_host
