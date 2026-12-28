#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/RetargetCurve.h>
#include <PoseRetarget/RetargetDrivenField.h>
#include <PoseRetarget/RetargetDrivenPlace.h>
#include <PoseRetarget/RetargetDrivenSource.h>
#include <PoseRetarget/RetargetGameValue.h>

namespace rocks {

// 이어진 칸이 있는 step이 캐릭터마다 갖는 설정의 사본이다(Docs/Design/PoseRetarget 5.2절). 연결한
// step의 설정은 캐릭터가 함께 쓰므로 고치지 않는다. step이 CreateDrivenSettings에서 만들고 Run에서
// 읽는다. 설정이 리플렉션 구조체면 RetargetDrivenCopy를 쓴다.
class ROCKS_POSERETARGET_API RetargetDrivenSettings {
public:
    explicit RetargetDrivenSettings(Allocator& allocator) noexcept : slots_(allocator) {
    }

    RetargetDrivenSettings(const RetargetDrivenSettings&) = delete;
    RetargetDrivenSettings& operator=(const RetargetDrivenSettings&) = delete;
    virtual ~RetargetDrivenSettings() noexcept = default;

    // 이은 칸이 놓인 곳을 찾아 둔다. 한 번만 부르고, 그 뒤로 사본의 자리는 바뀌지 않아야 한다.
    // 사본에 없는 사슬의 줄은 건너뛴다. step의 칸은 정의가 DrivenFields에 적은 것이므로 사본에
    // 있어야 한다. 오류: OutOfMemory.
    Result<void> Connect(Span<const RetargetDrivenField> fields) noexcept;

    // 처음 값에 이번 프레임의 값을 쓰고 범위를 맞춘다. 결과는 앞 프레임의 값에 달려 있지 않다. 함께
    // 쓴 값이 쓸 수 없는 설정이 되면 모두 처음 값으로 둔다. 할당하지 않는다. missingGameValue는
    // RetargetDrivenSource::Read의 것이다.
    void Update(Span<const RetargetCurve> curves, Span<const RetargetGameValue> gameValues,
                Name& missingGameValue) noexcept;

protected:
    // field가 놓인 곳이다. 경로는 RetargetDrivenField의 것이다. 없으면 kind가 None이다.
    virtual RetargetDrivenPlace Find(Name chain, StringView field) noexcept = 0;

    // Find가 주는 칸과 Prepare가 고치는 칸을 모두 만들 때의 값으로 돌린다. 그 값은 Bind가 이미
    // 범위에 맞춘 것이다. 할당하지 않는다.
    virtual void Restore() noexcept = 0;

    // Bind와 같이 값을 범위에 맞춘다. 쓸 수 없는 값이면 거짓이다.
    virtual bool Prepare() noexcept = 0;

private:
    struct Slot {
        RetargetDrivenPlace place;
        RetargetDrivenSource source;
    };

    Array<Slot> slots_;
};

} // namespace rocks
