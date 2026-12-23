#include <EditorFramework/Style/BasicShapes.h>

namespace rocks::editor {

namespace {

constexpr BasicShape BasicShapeTable[] = {
    {"/Engine/BasicShapes/Cube", "Cube", Loc("BasicShapes.Cube", "Cube")},
    {"/Engine/BasicShapes/Sphere", "Sphere", Loc("BasicShapes.Sphere", "Sphere")},
    {"/Engine/BasicShapes/Cylinder", "Cylinder", Loc("BasicShapes.Cylinder", "Cylinder")},
    {"/Engine/BasicShapes/Cone", "Cone", Loc("BasicShapes.Cone", "Cone")},
    {"/Engine/BasicShapes/Plane", "Plane", Loc("BasicShapes.Plane", "Plane")}};

} // namespace

Span<const BasicShape> BasicShapes::All() noexcept {
    return Span<const BasicShape>(BasicShapeTable);
}

const BasicShape* BasicShapes::Find(StringView path) noexcept {
    for (const BasicShape& shape : BasicShapeTable) {
        if (shape.path == path) {
            return &shape;
        }
    }

    return nullptr;
}

} // namespace rocks::editor
