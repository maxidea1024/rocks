#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <InputActions/InputContextData.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// InputContext::actions의 지금 원소 하나다.
struct ContextActionEntry {
    ObjectHandle object;
    // 실효 id다(InputAction::EffectiveId).
    Guid id;
    // 컨텍스트 패키지 안의 하위 객체 액션이다(대표 에셋이 아니다).
    bool embedded = false;
};

// 바인딩에 맞춘 InputContext::actions다(Docs/Design/InputActions 9.4절 "actions 맞추기" — IAD22).
// 바인딩은 액션을 id로 가리키고 액션 객체는 actions가 붙잡으므로, 매핑을 고칠 때마다 다시 맞춘다.
// 객체를 만지지 않는 계산이다. 쓰는 쪽이 남길 원소 뒤에 더할 액션을 열어 붙인다.
//
// 규칙:
// - 기본 바인딩과 프로필 바인딩이 가리키는 액션이 없으면 더한다. 빈 액션(0)은 더하지 않는다.
// - 아무 바인딩도 가리키지 않는 원소, 같은 객체의 되풀이, null 원소는 뺀다.
// - 하위 객체 액션은 가리키는 바인딩이 없어도 남긴다(빼면 객체를 잃는다).
// - 남는 원소의 순서는 그대로다.
//
// 사용 예:
//   ContextActionPlan plan(allocator);
//   if (auto built = plan.TryBuild(context.data, entries.View()); !built) {
//       return built;
//   }
//
//   for (const uint32 index : plan.Kept()) { ... entries[index].object ... }
//   for (const Guid& action : plan.Missing()) { ... 에셋 AssetId{action}을 연다 ... }
//
// Missing()에는 에셋이 아닌 id도 나올 수 있다(하위 객체 액션이 목록에서 이미 빠진 데이터). 쓰는
// 쪽은 그런 id를 건너뛰고 편집을 이어 간다. 바인딩은 그대로 두며, 모으기 검증이 그 바인딩을
// 알린다(9.4절).
class ContextActionPlan final {
public:
    explicit ContextActionPlan(Allocator& allocator) noexcept;

    // 오류: 할당 실패 OutOfMemory(전에 지은 계산은 그대로다).
    Result<void> TryBuild(const input::InputContextData& data,
                          Span<const ContextActionEntry> current) noexcept;

    // 남길 원소의 번호다(오름차순).
    Span<const uint32> Kept() const noexcept {
        return kept_.View();
    }

    // 더할 액션의 실효 id다(기본 바인딩부터 처음 나온 차례, 겹치지 않는다).
    Span<const Guid> Missing() const noexcept {
        return missing_.View();
    }

    // 지금 목록에서 바뀌는 것이 있는지다.
    bool Changes() const noexcept {
        return !missing_.IsEmpty() || kept_.Size() != currentCount_;
    }

private:
    Array<uint32> kept_;
    Array<Guid> missing_;
    usize currentCount_ = 0;
};

} // namespace rocks::editor
