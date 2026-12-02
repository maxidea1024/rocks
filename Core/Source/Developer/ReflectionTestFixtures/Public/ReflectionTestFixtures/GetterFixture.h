#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/Object.h>
#include <ReflectionTestFixtures/ValidateFixture.h>

// Getter 지정자 시험 대상이다(Docs/Design/ChangeNotification.ko.md CN-D25 — CN2c). getter가 필드
// 메모리와 다른 출처(shown* — UMG Widget이 Element의 지금 값을 돌려주는 경우)를 돌려주므로 어느
// 읽기가 getter를 거치는지 값으로 가린다:
//   level  — 값 반환 getter + setter(Apply가 출처를 맞춘다), 같은 모양의 다른 오버로드가 있다
//   title  — const 참조 반환 getter + setter
//   items  — const 참조 반환 getter, setter 없음(변경은 getter 값 상자 → 메모리)
//   corners — 정적 배열의 const 참조 반환 getter
//   doubled — 채우기 모양 getter(items 메모리의 두 배), ReadOnly 계산 값(failFill이면 실패)
//   scores·range·payload — Map·Optional<struct>·InstancedStruct의 const 참조 반환 getter(키 목록·
//   Contains·set 여부·담긴 타입·담긴 struct 멤버 경로)
// counter가 있으면 getter마다 하나씩 센다(walker의 getter 호출 수). 다른 모듈에서 부르므로
// 클래스를 export한다.
namespace rocks::reflection_fixture {

ROCKS_CONSTANT inline constexpr usize GetterCorners = 4;

ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API GetterWidget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit GetterWidget(Allocator& allocator) noexcept
        : title(allocator), items(allocator), doubled(allocator), scores(allocator),
          shownTitle(allocator), shownItems(allocator), shownScores(allocator) {
    }

    ROCKS_PROPERTY(Notify, Getter = "ShownLevel", Apply = "SyncLevel") int32 level = 0;
    ROCKS_PROPERTY(Notify, Getter = "ShownTitle", Apply = "SyncTitle") String title;
    ROCKS_PROPERTY(Getter = "ShownItems") Array<int32> items;
    ROCKS_PROPERTY(Getter = "ShownCorners") int32 corners[GetterCorners] = {};
    ROCKS_PROPERTY(ReadOnly, Getter = "FillDoubled") Array<int32> doubled;
    ROCKS_PROPERTY(Getter = "ShownScores") OrderedMap<int32, int32> scores;
    ROCKS_PROPERTY(Getter = "ShownRange") Optional<ValidRange> range;
    ROCKS_PROPERTY(Getter = "ShownPayload") InstancedStruct<> payload;

    ROCKS_SETTER(SetLevel, level)
    ROCKS_SETTER(SetTitle, title)

    ROCKS_NATIVE() int32 shownLevel = 0;
    ROCKS_NATIVE() String shownTitle;
    ROCKS_NATIVE() Array<int32> shownItems;
    ROCKS_NATIVE() int32 shownCorners[GetterCorners] = {};
    ROCKS_NATIVE() OrderedMap<int32, int32> shownScores;
    ROCKS_NATIVE() Optional<ValidRange> shownRange;
    ROCKS_NATIVE() InstancedStruct<> shownPayload;
    ROCKS_NATIVE() uint32 syncs = 0;
    ROCKS_NATIVE() uint32* counter = nullptr;
    ROCKS_NATIVE() bool failFill = false;

    int32 ShownLevel() const noexcept {
        Count();
        return shownLevel;
    }

    // 모양이 다른 오버로드다(생성 GetterMethod가 `int32 () const noexcept`를 static_cast로 고른다).
    int32 ShownLevel(int32 offset) const noexcept {
        return shownLevel + offset;
    }

    const String& ShownTitle() const noexcept {
        Count();
        return shownTitle;
    }

    const Array<int32>& ShownItems() const noexcept {
        Count();
        return shownItems;
    }

    const int32 (&ShownCorners() const noexcept)[GetterCorners] {
        Count();
        return shownCorners;
    }

    const OrderedMap<int32, int32>& ShownScores() const noexcept {
        Count();
        return shownScores;
    }

    const Optional<ValidRange>& ShownRange() const noexcept {
        Count();
        return shownRange;
    }

    const InstancedStruct<>& ShownPayload() const noexcept {
        Count();
        return shownPayload;
    }

    Result<void> FillDoubled(Array<int32>& out) const noexcept {
        Count();
        if (failFill) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        out.Clear();
        for (const int32 item : items) {
            if (auto pushed = out.TryPushBack(item * 2); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

private:
    void Count() const noexcept {
        if (counter) {
            ++*counter;
        }
    }

    void SyncLevel() noexcept {
        shownLevel = level;
        ++syncs;
    }

    void SyncTitle() noexcept {
        (void)shownTitle.TryAssign(title.View());
        ++syncs;
    }
};

// 상속 getter 필드의 대상이다(생성 함수표는 기반 필드의 getter 칸을 채우지 않는다 — 등록이 기반에서
// 물려받는다).
ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API GetterWidgetChild : public GetterWidget {
    ROCKS_GENERATED_BODY()

public:
    explicit GetterWidgetChild(Allocator& allocator) noexcept : GetterWidget(allocator) {
    }

    ROCKS_PROPERTY() int32 extra = 0;
};

} // namespace rocks::reflection_fixture
