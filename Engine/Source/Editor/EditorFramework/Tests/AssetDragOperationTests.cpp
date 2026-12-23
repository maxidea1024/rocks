#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <TestSupport/Test.h>

// 공용 에셋 끌기 연산 시험이다(Docs/Design/RocksStrata 22.5절 ST8a5c).
namespace asset_drag_operation_tests_file {

using namespace rocks;
using namespace rocks::editor;

// 항목은 순서대로 남고 경로는 복사본이다. 폴더는 id가 없다.
TEST(EditorFramework_AssetDragKeepsItems) {
    SystemAllocator allocator;
    AssetDragOperation drag(allocator, {});
    CHECK(drag.Initialize({}, Text::FromValue("None")).Error() == ErrorCode::InvalidArgument);

    const AssetId asset{Guid{1, 2}};
    const TypeId type{3, 4};
    {
        String path(allocator);
        REQUIRE(path.TryAssign("/Game/Sounds/Click"));
        const AssetDragItem items[] = {{.path = path.View(), .asset = asset, .type = type},
                                       {.path = "/Game/Sounds/Steps"}};
        REQUIRE(drag.Initialize(items, Text::FromValue("Click")));
        REQUIRE(path.TryAssign("/Game/Changed/Name"));
    }

    REQUIRE(drag.Items().Size() == 2 && drag.Paths().Size() == 2);
    CHECK(drag.Items()[0].path == "/Game/Sounds/Click");
    CHECK(drag.Items()[0].asset == asset && drag.Items()[0].type == type);
    CHECK(drag.Items()[1].asset.IsNull() && drag.Paths()[1] == "/Game/Sounds/Steps");

    const AssetDragItem again[] = {{.path = "/Game/Other"}};
    CHECK(drag.Initialize(again, Text::FromValue("Other")).Error() == ErrorCode::AlreadyExists);
    CHECK(drag.Items().Size() == 2);
}

} // namespace asset_drag_operation_tests_file
