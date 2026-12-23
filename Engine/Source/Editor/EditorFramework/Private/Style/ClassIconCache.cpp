#include <Core/Diagnostics/Log.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Style/ClassIconCache.h>
#include <EditorFramework/Style/ClassIcons.h>

namespace rocks::editor {

ClassIconCache::ClassIconCache(Allocator& allocator) noexcept : names_(allocator) {
}

ui::VectorImageKey ClassIconCache::Find(TypeRegistry* types, TypeId type) noexcept {
    if (const StringView* known = names_.Find(type)) {
        return ClassIcons::KeyOf(*known);
    }

    if (types == nullptr) {
        return Missing("no type registry");
    }

    if (type == TypeId{}) {
        return Missing("unknown type");
    }

    auto found = ClassIcons::NameOf(*types, type);
    if (!found) {
        return Missing(ErrorCodeName(found.Error()));
    }

    // 기억하지 못해도 이번 행은 그린다(다음 행이 다시 찾는다).
    if (!names_.Insert(type, found.Value())) {
        Log::Warning(LogEditorFramework, "A class icon name could not be remembered");
    }

    return ClassIcons::KeyOf(found.Value());
}

ui::VectorImageKey ClassIconCache::Missing(StringView reason) noexcept {
    // 행마다 되풀이하지 않는다.
    if (!warned_) {
        warned_ = true;
        Log::Warning(LogEditorFramework,
                     "A class icon could not be found ({Reason}); the Actor icon is shown", reason);
    }

    return ClassIcons::Fallback();
}

} // namespace rocks::editor
