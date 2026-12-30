#include "ElementTreeText.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral SizeFormatText = Loc("ElementTree.SizeFormat", "{X} × {Y}");
constexpr TextLiteral PositionFormatText = Loc("ElementTree.PositionFormat", "{X}, {Y}");
constexpr TextLiteral DetailsFormatText =
    Loc("ElementTree.Details",
        "{Lineage}  ·  Position {Position}  ·  Size {Size}  ·  Children {Count}");
constexpr TextLiteral ReleasedText = Loc("ElementTree.Released", "(released)");
constexpr TextLiteral UntitledWindowText = Loc("ElementTree.UntitledWindow", "(untitled window)");
// 형식 계보 사이 글이다(번역하지 않는 기호).
constexpr StringView LineageSeparator = " > ";

int32 RoundedPixels(float value) noexcept {
    return math::RoundToInt32(value);
}

StringView VisibilityName(ui::Visibility visibility) noexcept {
    switch (visibility) {
    case ui::Visibility::Visible:
        return "Visible";
    case ui::Visibility::Collapsed:
        return "Collapsed";
    case ui::Visibility::Hidden:
        return "Hidden";
    case ui::Visibility::HitTestInvisible:
        return "HitTestInvisible";
    case ui::Visibility::SelfHitTestInvisible:
        return "SelfHitTestInvisible";
    }

    return "Unknown";
}

} // namespace

Text ElementTreeVisibilityText(ui::Visibility visibility) noexcept {
    return Text::FromValue(VisibilityName(visibility));
}

Text ElementTreeSizeText(Vec2 size) noexcept {
    return SizeFormatText.Format({{"X", RoundedPixels(size.x)}, {"Y", RoundedPixels(size.y)}});
}

Text ElementTreePositionText(Vec2 position) noexcept {
    return PositionFormatText.Format(
        {{"X", RoundedPixels(position.x)}, {"Y", RoundedPixels(position.y)}});
}

Text ElementTreeDetailsText(Allocator& allocator, const ElementTreeEntry& entry) noexcept {
    StringBuilder<256> lineage(allocator);
    for (const ui::ElementType* type = entry.type; type != nullptr; type = type->parent) {
        if (type != entry.type) {
            lineage << LineageSeparator;
        }

        lineage << StringView(type->name);
    }

    if (!lineage.Status()) {
        // 계보를 다 담지 못하면 자기 형식 이름만 보인다(원인은 남긴다).
        Log::Warning(LogEditorFramework,
                     "The Element Tree could not build the type lineage ({Error}); only the type "
                     "name is shown",
                     lineage.Status().Error());
    }

    const Text lineageText =
        lineage.Status()
            ? Text::FromValue(lineage.View())
            : Text::FromValue(entry.type != nullptr ? StringView(entry.type->name) : StringView{});
    const Text position = ElementTreePositionText(entry.position);
    const Text size = ElementTreeSizeText(entry.size);
    return DetailsFormatText.Format({{"Lineage", lineageText},
                                     {"Position", position},
                                     {"Size", size},
                                     {"Count", entry.childCount}});
}

Text ElementTreeReleasedText() noexcept {
    return ReleasedText;
}

Text ElementTreeUntitledWindowText() noexcept {
    return UntitledWindowText;
}

} // namespace rocks::editor
