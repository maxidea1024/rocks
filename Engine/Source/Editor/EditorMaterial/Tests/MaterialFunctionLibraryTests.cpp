#include "MaterialFunctionLibraryTestBench.h"

#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// 라이브러리에 드러낸 머티리얼 함수의 목록 시험이다(Docs/Design/MaterialEditor 9.2절 MEN2a–MEN2c):
// 저장한 함수의 태그로 만든 항목의 분류·이름·툴팁, 핀 타입으로 거르기, 다시 모으기. 함수는 실제로
// 저장해 색인이 태그를 읽게 한다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_function_library_tests_file {

using namespace rocks;
using namespace rocks::editor::test;

namespace {

constexpr uint64 BlendId = 4400;
constexpr uint64 PlainId = 4401;
constexpr uint64 HiddenId = 4402;
constexpr uint64 LayerId = 4403;
constexpr uint64 SampleId = 4404;

const GraphActionEntry* FindEntry(const Array<GraphActionEntry>& entries, StringView category,
                                  StringView name) noexcept {
    for (const GraphActionEntry& entry : entries) {
        if (entry.category == category && entry.displayName == name) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace

TEST(MaterialFunctionLibrary_ListsExposedFunctions) {
    LibraryBench bench;
    REQUIRE(bench.ok);
    CHECK(!bench.Refresh() && bench.library->ItemCount() == 0);
    REQUIRE(bench.Add("/Game/Functions/Color/MF_Blend", BlendId, FunctionInputType::Vector3, true,
                      [](MaterialFunction& value) noexcept {
                          CHECK(AddCategory(value, "Blends") && AddCategory(value, "Math|Color"));
                          CHECK(value.userExposedCaption.TryAssign("Soft Blend"));
                          CHECK(value.description.TryAssign("Blends two colors."));
                      }));
    REQUIRE(bench.Add("/Game/Functions/MF_Plain", PlainId, FunctionInputType::Scalar, true,
                      [](MaterialFunction&) noexcept {}));
    REQUIRE(bench.Add("/Game/Functions/MF_Hidden", HiddenId, FunctionInputType::Scalar, true,
                      [](MaterialFunction& value) noexcept { value.exposeToLibrary = false; }));
    REQUIRE(bench.Add("/Game/Functions/MF_Layer", LayerId, FunctionInputType::Scalar, true,
                      [](MaterialFunction& value) noexcept {
                          value.usage = material::MaterialFunctionUsage::Layer;
                      }));
    CHECK(bench.Refresh());

    Array<GraphActionEntry> entries(bench.env.allocator);
    REQUIRE(bench.library->AppendAll(bench.callType, entries));
    // 분류 둘인 함수는 항목도 둘이고, 분류가 없으면 Uncategorized다.
    REQUIRE(entries.Size() == 3);
    const GraphActionEntry* blend = FindEntry(entries, "Blends", "Soft Blend");
    const GraphActionEntry* color = FindEntry(entries, "Math|Color", "Soft Blend");
    const GraphActionEntry* plain = FindEntry(entries, "Uncategorized", "MF_Plain");
    REQUIRE(blend != nullptr && color != nullptr && plain != nullptr);
    CHECK(blend->hostItem == FixedId(BlendId).value && color->hostItem == blend->hostItem);
    CHECK(plain->hostItem == FixedId(PlainId).value);
    CHECK(blend->kind == GraphActionKind::NodeType && blend->nodeType == bench.callType);
    CHECK(blend->tooltip == "Location: Game/Functions/Color\nBlends two colors.");
    CHECK(plain->tooltip == "Location: Game/Functions");
}

TEST(MaterialFunctionLibrary_FiltersByPin) {
    LibraryBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Add("/Game/MF_Blend", BlendId, FunctionInputType::Vector3, true,
                      [](MaterialFunction&) noexcept {}));
    // 텍스처를 받고 출력이 없는 함수다.
    REQUIRE(bench.Add("/Game/MF_Sample", SampleId, FunctionInputType::Texture2D, false,
                      [](MaterialFunction&) noexcept {}));
    REQUIRE(bench.Refresh());

    // 출력 핀에서 끌면 그 값을 받는 입력이 있어야 한다. 숫자는 폭이 달라도 잇는다.
    CHECK(bench.Offers(MaterialPinType::Float1, PinDirection::Output, "MF_Blend"));
    CHECK(!bench.Offers(MaterialPinType::Float1, PinDirection::Output, "MF_Sample"));
    CHECK(!bench.Offers(MaterialPinType::Texture2D, PinDirection::Output, "MF_Blend"));
    CHECK(bench.Offers(MaterialPinType::Texture2D, PinDirection::Output, "MF_Sample"));
    // 입력 핀에서 끌면 출력이 있는 함수가 모두 나온다.
    CHECK(bench.Offers(MaterialPinType::Float3, PinDirection::Input, "MF_Blend"));
    CHECK(!bench.Offers(MaterialPinType::Texture2D, PinDirection::Input, "MF_Sample"));
}

TEST(MaterialFunctionLibrary_RefreshReportsChanges) {
    LibraryBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Add("/Game/MF_Blend", BlendId, FunctionInputType::Vector3, true,
                      [](MaterialFunction&) noexcept {}));
    CHECK(bench.Refresh());
    CHECK(!bench.Refresh());

    // 목록에 보이지 않는 함수가 생기면 그대로다.
    REQUIRE(bench.Add("/Game/MF_Hidden", HiddenId, FunctionInputType::Scalar, true,
                      [](MaterialFunction& value) noexcept { value.exposeToLibrary = false; }));
    CHECK(!bench.Refresh());

    // 바꾼 뒤에도 앞 목록의 글은 다음 바꾸기까지 산다(Palette가 갈아타는 동안 읽는다).
    Array<GraphActionEntry> before(bench.env.allocator);
    REQUIRE(bench.library->AppendAll(bench.callType, before));
    REQUIRE(before.Size() == 1);
    REQUIRE(bench.Edit(BlendId, [](MaterialFunction& value) noexcept {
        CHECK(value.userExposedCaption.TryAssign("Renamed"));
    }));
    CHECK(bench.Refresh());
    CHECK(before[0].displayName == "MF_Blend");
    Array<GraphActionEntry> after(bench.env.allocator);
    REQUIRE(bench.library->AppendAll(bench.callType, after));
    REQUIRE(after.Size() == 1);
    CHECK(after[0].displayName == "Renamed");

    REQUIRE(bench.Edit(BlendId,
                       [](MaterialFunction& value) noexcept { value.exposeToLibrary = false; }));
    CHECK(bench.Refresh() && bench.library->ItemCount() == 0);
}

// 함수 창에서는 고치는 함수와, 저장된 판에서 그것을 부르는 함수가 빠진다. 거쳐서 부르는 것도 같다.
TEST(MaterialFunctionLibrary_LeavesOutCallersOfTheEditedFunction) {
    LibraryBench bench;
    REQUIRE(bench.ok);
    const auto plain = [](MaterialFunction&) noexcept {};
    REQUIRE(bench.Add("/Game/MF_Edited", BlendId, FunctionInputType::Scalar, true, plain));
    REQUIRE(bench.Add("/Game/MF_Caller", PlainId, FunctionInputType::Scalar, true, plain));
    REQUIRE(bench.Add("/Game/MF_Outer", SampleId, FunctionInputType::Scalar, true, plain));
    REQUIRE(bench.Add("/Game/MF_Free", HiddenId, FunctionInputType::Scalar, true, plain));
    REQUIRE(bench.AddCall(PlainId, BlendId) && bench.AddCall(SampleId, PlainId));

    editor::MaterialFunctionLibrary library(bench.env.allocator, bench.project.index,
                                            FixedId(BlendId));
    REQUIRE(library.Refresh());
    Array<GraphActionEntry> entries(bench.env.allocator);
    REQUIRE(library.AppendAll(bench.callType, entries));
    REQUIRE(entries.Size() == 1);
    CHECK(entries[0].displayName == "MF_Free");

    // 머티리얼 창에는 모두 나온다.
    CHECK(bench.Refresh() && bench.library->ItemCount() == 4);
}

} // namespace material_function_library_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
