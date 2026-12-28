#include "HomePictures.h"

#include "../Projects/ProjectPicture.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks::editor {

HomePictures::HomePictures(Allocator& allocator, platform::FileSystem& files,
                           ui::UiRenderer& renderer) noexcept
    : allocator_(allocator), files_(files), renderer_(renderer), entries_(allocator) {
}

HomePictures::~HomePictures() noexcept {
    for (Entry& entry : entries_) {
        ReleaseTexture(entry);
    }
}

void HomePictures::Refresh(Span<const StringView> descriptors) noexcept {
    for (Entry& entry : entries_) {
        entry.listed = false;
    }

    for (const StringView descriptor : descriptors) {
        RefreshOne(descriptor);
    }

    usize kept = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (!entries_[index].listed) {
            ReleaseTexture(entries_[index]);
            continue;
        }

        if (kept != index) {
            entries_[kept] = Move(entries_[index]);
        }

        ++kept;
    }

    (void)entries_.TryRemoveAt(kept, entries_.Size() - kept);
}

ui::UiTextureId HomePictures::Find(StringView descriptor) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.descriptor.View() == descriptor) {
            return entry.texture;
        }
    }

    return ui::NoUiTexture;
}

HomePictures::Entry* HomePictures::FindEntry(StringView descriptor) noexcept {
    for (Entry& entry : entries_) {
        if (entry.descriptor.View() == descriptor) {
            return &entry;
        }
    }

    return nullptr;
}

void HomePictures::RefreshOne(StringView descriptor) noexcept {
    ProjectPictureFile file(allocator_);
    if (auto found = FindProjectPicture(files_, allocator_, descriptor, file); !found) {
        Log::Warning(LogEditorFramework, "The picture of {Path} could not be found ({Error})",
                     descriptor, ErrorCodeName(found.Error()));
        return;
    }

    if (file.path.IsEmpty()) {
        return;
    }

    Entry* entry = FindEntry(descriptor);
    if (entry != nullptr && entry->path.View() == file.path.View() &&
        entry->modifiedTicks == file.modifiedTicks && entry->size == file.size) {
        entry->listed = true;
        return;
    }

    if (entry == nullptr) {
        Entry added(allocator_);
        if (!added.descriptor.TryAssign(descriptor) || !entries_.TryPushBack(Move(added))) {
            Log::Warning(LogEditorFramework,
                         "The picture of {Path} could not be listed (out of memory)", descriptor);
            return;
        }

        entry = &entries_[entries_.Size() - 1];
    }

    ReleaseTexture(*entry);
    entry->listed = true;
    entry->texture = Load(file);
    entry->path = Move(file.path);
    entry->modifiedTicks = file.modifiedTicks;
    entry->size = file.size;
}

ui::UiTextureId HomePictures::Load(const ProjectPictureFile& file) noexcept {
    raster::RasterImage image(allocator_);
    if (auto read = ReadProjectPicture(files_, allocator_, file.path.View(), image); !read) {
        Log::Warning(LogEditorFramework, "The project picture {Path} could not be read ({Error})",
                     file.path.View(), ErrorCodeName(read.Error()));
        return ui::NoUiTexture;
    }

    auto texture = renderer_.CreateTexture({.width = image.width, .height = image.height},
                                           image.pixels.View());
    if (!texture) {
        Log::Warning(LogEditorFramework,
                     "The project picture {Path} could not be uploaded ({Error})", file.path.View(),
                     ErrorCodeName(texture.Error()));
        return ui::NoUiTexture;
    }

    return texture.Value();
}

void HomePictures::ReleaseTexture(Entry& entry) noexcept {
    if (entry.texture != ui::NoUiTexture) {
        renderer_.ReleaseTexture(entry.texture);
        entry.texture = ui::NoUiTexture;
    }
}

} // namespace rocks::editor
