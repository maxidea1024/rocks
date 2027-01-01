#include "FontFaceNames.h"

#include "EditedFontFile.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <UiFramework/Controls/TextComboBox.h>

// Docs/Design/Font 17.5·17.8절.
namespace rocks::editor {

Result<void> ShowFontFaceNames(ui::TextComboBox& combo, const EditedFontFile& file,
                               int32 selected) noexcept {
    Allocator& allocator = file.faces.GetAllocator();
    Array<String> names(allocator);
    Array<StringView> views(allocator);
    for (usize index = 0; index < file.faces.Size(); ++index) {
        const text::FontFaceInfo& face = file.faces[index];
        auto name = TryFormat(allocator, "{}: {} {}", index, face.family.View(), face.style.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added = names.TryPushBack(Move(name.Value())); !added) {
            return added;
        }
    }

    for (const String& name : names) {
        if (auto added = views.TryPushBack(name.View()); !added) {
            return added;
        }
    }

    bool isSame = combo.OptionCount() == views.Size();
    for (usize index = 0; isSame && index < views.Size(); ++index) {
        isSame = combo.OptionAt(index) == views[index];
    }

    if (!isSame) {
        if (auto set = combo.SetOptions(views.View()); !set) {
            return set;
        }
    }

    return combo.SelectedIndex() == selected ? Result<void>::Success() : combo.Select(selected);
}

} // namespace rocks::editor
