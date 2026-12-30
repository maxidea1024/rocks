#include <Core/Memory/SystemAllocator.h>
#include <Object/ExternalFieldOps.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 런타임 struct 생성 문맥(Docs/Design/ExternalFieldStorage.ko.md 21절 XF-D22)의 시험이다:
// constructWith가 있는 struct는 등록 레코드와 값 연산 사본(StructValueOps)이 문맥을 옮기고
// detail::ConstructValue가 문맥과 함께 만들며(형식 지움 배열·Optional·Map 칸 포함), constructWith가
// 있는데 construct가 detail::ConstructWithoutContext가 아니면 등록이 거부한다.
using namespace rocks;
namespace construct_context_tests_file {

namespace {

constexpr TypeId ContextType{0x584667, 1};
constexpr TypeId MixedType{0x584667, 2};

struct Cell {
    uint64 tag = 0;
};

Result<void> ConstructCell(void* storage, Allocator&, const void* context) noexcept {
    ::new (storage) Cell{*static_cast<const uint64*>(context)};
    return Result<void>::Success();
}

void DestroyCell(void*) noexcept {
}

void SwapCell(void* first, void* second) noexcept {
    Cell& left = *static_cast<Cell*>(first);
    Cell& right = *static_cast<Cell*>(second);
    const Cell held = left;
    left = right;
    right = held;
}

void ConstructPlain(void* storage, Allocator&) noexcept {
    ::new (storage) Cell{};
}

RuntimeStructOps CellOps(const uint64& context, bool fatalConstruct) noexcept {
    RuntimeStructOps ops;
    ops.size = sizeof(Cell);
    ops.alignment = alignof(Cell);
    ops.nativeType = &context;
    ops.construct = fatalConstruct ? &detail::ConstructWithoutContext : &ConstructPlain;
    ops.destroy = &DestroyCell;
    ops.swap = &SwapCell;
    ops.constructWith = &ConstructCell;
    ops.constructContext = &context;
    return ops;
}

} // namespace

// constructWith는 등록 레코드·값 연산 사본으로 옮겨 가고 ConstructValue가 문맥과 함께 만든다.
TEST(ConstructContext_RuntimeStructCarriesContext) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        const uint64 magic = 0x5eed;
        const uint64 other = 0x0dd;
        // construct가 Fatal 함수가 아니면 거부한다(문맥 없는 직접 호출이 조용히 틀리지 않게).
        CHECK(
            types.RegisterStruct({MixedType, 1, {}, {"Mixed", 5}}, CellOps(other, false)).Error() ==
            ErrorCode::InvalidArgument);
        auto token =
            types.RegisterStruct({ContextType, 1, {}, {"Celled", 6}}, CellOps(magic, true));
        REQUIRE(token);
        {
            auto lease = types.AcquireValueType(ContextType, TypeKind::Struct);
            REQUIRE(lease);
            const RuntimeStructOps& stored = lease.Value().Struct().StructOps();
            CHECK(stored.constructWith == &ConstructCell);
            CHECK(stored.constructContext == &magic);
            Cell made;
            REQUIRE(detail::ConstructValue(stored, &made, allocator));
            CHECK(made.tag == magic);
            RuntimeValueOps value;
            detail::StructValueOps(lease.Value(), value);
            CHECK(value.constructWith == &ConstructCell);
            Cell copy;
            REQUIRE(detail::ConstructValue(value, &copy, allocator));
            CHECK(copy.tag == magic);

            // 형식 지움 상자도 문맥으로 만든다: 배열 기본 원소, Optional<struct> Emplace, Map
            // struct 칸.
            detail::ErasedArray array(allocator);
            array.SetStructElements(value);
            REQUIRE(array.AppendDefault());
            CHECK(static_cast<Cell*>(array.StructAt(0))->tag == magic);
            REQUIRE(array.Reserve(8)); // 성장도 새 자리를 문맥으로 만든다
            CHECK(static_cast<Cell*>(array.StructAt(0))->tag == magic);
            detail::ErasedOptionalStruct optional(allocator);
            optional.SetInner(value);
            auto emplaced = optional.Emplace();
            REQUIRE(emplaced);
            CHECK(static_cast<Cell*>(emplaced.Value())->tag == magic);
            detail::ErasedSlot slot(allocator);
            REQUIRE(detail::MakeErasedStructSlot(value, allocator, slot));
            CHECK(static_cast<Cell*>(slot.structure)->tag == magic);
        }

        CHECK(types.Unregister(token.Value()));
    }

    CHECK(types.Shutdown());
}

} // namespace construct_context_tests_file
