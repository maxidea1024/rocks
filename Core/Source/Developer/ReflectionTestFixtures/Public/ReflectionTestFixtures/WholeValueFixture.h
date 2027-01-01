#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

// 값 통째 되돌리기 fixture다(Docs/Design/WholeValueRevert.ko.md 4절 —
// ClassDefaultsRevert_WholeValue 시험). WholeHolder는 struct 원소 배열·struct 값 Map·정적
// 배열·InstancedStruct·weak 원소처럼 경로 연산으로 펼칠 수 없던 값을 자리마다 하나씩 담는다.
// WholeWidget은 같은 struct 배열을 setter·getter 필드에 둔다.
namespace rocks::reflection_fixture {

ROCKS_ENUM()
enum class WholeMode : uint8 {
    Calm = 0,
    Busy = 1,
    Loud = 2,
};

// 할당 없는 원소다. sealed는 원소 안 ReadOnly 멤버(통째로 바꾸는 값 안에서는 막지 않는다),
// scratch는 저장하지 않는 멤버(되돌리면 옛 값이 아니라 기본값이다)다.
ROCKS_STRUCT()
struct WholePoint {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 x = 3;
    ROCKS_PROPERTY() int32 y = 4;
    ROCKS_PROPERTY(ReadOnly) int32 sealed = 5;
    ROCKS_PROPERTY(Transient) int32 scratch = 6;
};

ROCKS_STRUCT()
struct WholeLeaf {
    ROCKS_GENERATED_BODY()

    explicit WholeLeaf(Allocator& allocator) noexcept : numbers(allocator) {
    }

    ROCKS_PROPERTY() int32 value = 7;
    ROCKS_PROPERTY() Array<int32> numbers;
};

// 안쪽 struct·배열·Map·문자열·Name·enum·Optional·weak 참조를 함께 담은 원소다.
ROCKS_STRUCT()
struct WholeItem {
    ROCKS_GENERATED_BODY()

    explicit WholeItem(Allocator& allocator) noexcept
        : label(allocator), leaf(allocator), points(allocator), spots(allocator) {
    }

    ROCKS_PROPERTY() int32 count = 1;
    ROCKS_PROPERTY() String label;
    ROCKS_PROPERTY() Name tag;
    ROCKS_PROPERTY() WholeMode mode = WholeMode::Busy;
    ROCKS_PROPERTY() WholeLeaf leaf;
    ROCKS_PROPERTY() Array<WholePoint> points;
    ROCKS_PROPERTY() OrderedMap<int32, WholePoint> spots;
    ROCKS_PROPERTY() Optional<WholePoint> maybe;
    ROCKS_PROPERTY() WeakObjectRef<Object> target;
};

// struct 배열을 담은 Atomic struct다(Optional 안에도 둔다).
ROCKS_STRUCT(Atomic)
struct WholePack {
    ROCKS_GENERATED_BODY()

    explicit WholePack(Allocator& allocator) noexcept : points(allocator) {
    }

    ROCKS_PROPERTY() int32 size = 2;
    ROCKS_PROPERTY() Array<WholePoint> points;
};

// 검증 hook이 struct 배열을 보는 struct다(limit개까지).
ROCKS_STRUCT()
struct WholeChecked {
    ROCKS_GENERATED_BODY()

    explicit WholeChecked(Allocator& allocator) noexcept : points(allocator) {
    }

    ROCKS_PROPERTY() int32 limit = 3;
    ROCKS_PROPERTY() Array<WholePoint> points;

    static Result<void> Validate(const WholeChecked& value) noexcept {
        return value.points.Size() <= static_cast<usize>(value.limit < 0 ? 0 : value.limit)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }
};

// 원소 수 상한이 있는 안쪽 배열이다.
ROCKS_STRUCT()
struct WholeLimited {
    ROCKS_GENERATED_BODY()

    explicit WholeLimited(Allocator& allocator) noexcept : few(allocator), bytes(allocator) {
    }

    ROCKS_PROPERTY(MaxElements = 2) Array<WholePoint> few;
    ROCKS_PROPERTY(MaxElements = 2) Array<uint8> bytes;
};

ROCKS_CLASS()
class WholeHolder : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit WholeHolder(Allocator& allocator) noexcept
        : items(allocator), table(allocator), payloads(allocator), targets(allocator),
          pack(allocator), checked(allocator), locked(allocator), few(allocator),
          limited(allocator), seeded(allocator) {
        // 비어 있지 않은 클래스 기본값이다(점 둘 — x 10, 11).
        for (int32 x = 10; x < 12; ++x) {
            WholePoint point;
            point.x = x;
            (void)seeded.TryPushBack(point);
        }
    }

    ROCKS_PROPERTY() int32 plain = 0;
    ROCKS_PROPERTY() Array<WholeItem> items;
    ROCKS_PROPERTY() OrderedMap<int32, WholeItem> table;
    ROCKS_PROPERTY() int32 numbers[3] = { 1, 2, 3 };
    ROCKS_PROPERTY() WholePoint corners[2];
    ROCKS_PROPERTY() InstancedStruct<> payload;
    ROCKS_PROPERTY() Array<InstancedStruct<>> payloads;
    ROCKS_PROPERTY() Array<WeakObjectRef<Object>> targets;
    ROCKS_PROPERTY() WholePack pack;
    ROCKS_PROPERTY() Optional<WholePack> maybe;
    ROCKS_PROPERTY() WholeChecked checked;
    ROCKS_PROPERTY(ReadOnly) Array<WholePoint> locked;
    ROCKS_PROPERTY(MaxElements = 2) Array<WholePoint> few;
    ROCKS_PROPERTY() Array<WholeLimited> limited;
    // 그래프의 기본 필드 수 한도를 넘는 배열도 담는다(LargeValue 시험).
    ROCKS_PROPERTY(MaxElements = 400000) Array<WholePoint> seeded;
};

// points는 setter 필드(Apply 수를 센다), spots는 getter 필드다. 시험 실행 파일이 setter를 부르므로
// 클래스를 export한다.
ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API WholeWidget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit WholeWidget(Allocator& allocator) noexcept
        : points(allocator), spots(allocator), shown(allocator) {
    }

    ROCKS_PROPERTY(Notify, Apply = "CountApply") Array<WholePoint> points;
    ROCKS_PROPERTY(Notify, Getter = "ShownSpots") Array<WholePoint> spots;

    ROCKS_SETTER(SetPoints, points)

    ROCKS_NATIVE() Array<WholePoint> shown;
    ROCKS_NATIVE() uint32 applies = 0;

    const Array<WholePoint>& ShownSpots() const noexcept {
        return shown;
    }

private:
    void CountApply() noexcept {
        ++applies;
    }
};

} // namespace rocks::reflection_fixture
