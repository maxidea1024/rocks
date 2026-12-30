#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>

// 복제 필드를 직접 바꾸고 표시하는 함수들이다. 표시는 생성 헤더가 보이는 번역 단위에서만 쓸 수
// 있다.
namespace rocks::reflection_fixture {

Result<bool> ReplicatedWriter::PutRank(int32 next) noexcept {
    return SetAndNotify<&ReplicatedWriter::rank>(next);
}

Result<void> ReplicatedWriter::TouchRank() noexcept {
    return NotifyChanged<&ReplicatedWriter::rank>();
}

Result<void> ReplicatedWriter::TouchWatched() noexcept {
    return NotifyChanged<&ReplicatedWriter::watched>();
}

Result<void> ReplicatedWriter::AddMark(int32 mark) noexcept {
    if (auto added = marks.TryPushBack(mark); !added) {
        return added;
    }

    ROCKS_NET_DIRTY(marks);
    return Result<void>::Success();
}

void ReplicatedWriterChild::AddBonus(int32 amount) noexcept {
    bonus += amount;
    ROCKS_NET_DIRTY(bonus);
}

void ReplicatedWriterChild::AddSpeed(int32 amount) noexcept {
    speed += amount;
    ROCKS_NET_DIRTY(speed);
}

} // namespace rocks::reflection_fixture
