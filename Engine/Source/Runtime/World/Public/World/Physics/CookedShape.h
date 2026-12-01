#pragma once

#include <Collision/CookedShapeFormat.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// 쿠킹 형상이다(Docs/Design/PhysicsModule 7.1.30절 PH6e3a — hull·삼각형 메시의 안쪽 물리 형상을
// 쿠킹 때 직렬화한 byte와 그 형식). 물리가 body를 만들 때 형식이 맞으면 byte를 복원해 hull 계산·
// 메시 BVH 구축을 건너뛴다. 만든 뒤 바꾸지 않는다: BodyShapeElement가 SharedPtr로 나눠 쥐고 장면
// 공유 형상 캐시가 주소를 키로 쓴다.
//
// 사용 예:
//   auto cooked = SharedPtr<CookedShape>::TryMake(allocator, allocator);
//   if (auto made = CookConvexShape(points, settings, *cooked.Value()); !made) { ... }
//   BodyShapeElement element = BodyShapeElement::Convex(Move(points));
//   element.cooked = Move(cooked.Value());
struct CookedShape {
    explicit CookedShape(Allocator& allocator) noexcept : bytes(allocator) {
    }

    CookedShapeFormat format;
    // 물리 라이브러리 이진 직렬화 byte다(Jolt Shape::SaveBinaryState).
    Array<uint8> bytes;
    // bytes의 콘텐츠 해시다(ContentHasher). 물리가 복원 전에 확인한다 — 라이브러리 복원은 길이 칸·
    // 내부 index를 믿으므로 손상 byte를 해석하지 않고 CorruptData로 거부한다.
    ContentHash hash{};
};

} // namespace rocks
