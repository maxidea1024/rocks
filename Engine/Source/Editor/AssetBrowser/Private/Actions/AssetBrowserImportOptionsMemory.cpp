#include "AssetBrowserImportOptionsMemory.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <AssetDatabase/AssetImporter.h>
#include <Core/Move.h>

namespace rocks::editor {

AssetBrowserImportOptionsMemory::AssetBrowserImportOptionsMemory(Allocator& allocator) noexcept
    : answers_(allocator) {
}

void AssetBrowserImportOptionsMemory::Clear() noexcept {
    answers_.Clear();
}

bool AssetBrowserImportOptionsMemory::Contains(const AssetImporter& importer) const noexcept {
    for (const Answer& answer : answers_) {
        if (answer.importer == importer.Info().id) {
            return true;
        }
    }

    return false;
}

void AssetBrowserImportOptionsMemory::Forget(const AssetImporter& importer) noexcept {
    for (usize at = answers_.Size(); at != 0; --at) {
        if (answers_[at - 1].importer == importer.Info().id) {
            (void)answers_.TryRemoveAt(at - 1);
        }
    }
}

const AssetBrowserImportOptionsMemory::Answer*
AssetBrowserImportOptionsMemory::Find(const Guid& importer, StringView path) const noexcept {
    for (const Answer& answer : answers_) {
        if (answer.importer == importer && answer.path.View() == path) {
            return &answer;
        }
    }

    return nullptr;
}

Result<void> AssetBrowserImportOptionsMemory::Set(const Guid& importer, StringView path,
                                                  StringView value) noexcept {
    for (Answer& answer : answers_) {
        if (answer.importer == importer && answer.path.View() == path) {
            return answer.value.TryAssign(value);
        }
    }

    Answer added(answers_.GetAllocator());
    added.importer = importer;
    if (auto assigned = added.path.TryAssign(path); !assigned) {
        return assigned;
    }

    if (auto assigned = added.value.TryAssign(value); !assigned) {
        return assigned;
    }

    return answers_.TryPushBack(Move(added));
}

Result<void>
AssetBrowserImportOptionsMemory::Remember(const AssetImporter& importer,
                                          const AssetImportOptionPreview& options) noexcept {
    for (const AssetImportOptionRow& row : options.rows) {
        const AssetImportChoice& chosen = options.choiceLists[row.choiceList].choices[row.selected];
        if (auto kept = Set(importer.Info().id, row.path.View(), chosen.value.View()); !kept) {
            // 반만 적은 답으로 묻지 않고 가져오지 않는다.
            Forget(importer);
            return kept;
        }
    }

    return Result<void>::Success();
}

bool AssetBrowserImportOptionsMemory::Apply(const AssetImporter& importer,
                                            AssetImportOptionPreview& options) const noexcept {
    bool complete = true;
    for (AssetImportOptionRow& row : options.rows) {
        const Answer* answer = Find(importer.Info().id, row.path.View());
        const Array<AssetImportChoice>& choices = options.choiceLists[row.choiceList].choices;
        usize at = 0;
        while (answer != nullptr && at < choices.Size() &&
               !(choices[at].value.View() == answer->value.View())) {
            ++at;
        }

        if (answer == nullptr || at == choices.Size()) {
            complete = false;
            continue;
        }

        row.selected = at;
    }

    return complete;
}

} // namespace rocks::editor
