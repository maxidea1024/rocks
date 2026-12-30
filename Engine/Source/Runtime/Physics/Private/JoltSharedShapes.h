#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <World/Physics/BodyShapeElement.h>

// Jolt.h가 Jolt의 모든 헤더보다 먼저 와야 한다(Core.h의 설정).
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Core/Reference.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
// clang-format on

// 장면 공유 형상 캐시다(Docs/Design/PhysicsModule 2.4절·7.1.30절 PH6e1 — UE BodySetup이 쥔 공유
// convex·trimesh implicit). hull·삼각형 메시의 안쪽 Jolt 형상을 원천 객체 동일성 키로 나누고,
// body는 안쪽 형상을 자기 감싸기(ScaledShape — 원소 표지)로 감싸 쓴다.
//
// 사용 예:
//   SharedShapeCache cache(allocator);
//   if (JPH::RefConst<JPH::Shape> found = cache.Find(key)) { Wrap(found); }
//   else if (auto added = cache.Add(key, element, made); !added) { return added.Error(); }
//   ... body를 없앤 뒤 cache.Release(key);   // 쓰는 body가 없으면 항목을 지운다
//
// 수명: 항목은 쓰는 body가 있는 동안 산다(Release가 참조 수로 판단). 캐시를 파괴하면 남은 항목을
// 놓는다(장면 해제 — 계획 16.4절 순서). 스레드: 장면과 같이 게임 스레드 전용이다.
namespace rocks::physics {

// 공유 형상 키다: 원천 객체 주소(원소의 convex 점·삼각형·쿠킹 형상 SharedPtr — 7.1.30절 PH6e3a),
// 원소 center·rotation(bit 값 — 점에 굽는다), hull의 Jolt convex radius(bit 값 — 메시는 0)와 질량에
// 넣는지(안쪽 hull 밀도 — 메시는 거짓).
struct SharedShapeKey {
    const void* source = nullptr;
    // 원소 종류다(같은 쿠킹 형상을 hull·메시 원소가 함께 써도 다른 항목 — 7.1.30절 PH6e3a).
    BodyGeometryKind kind = BodyGeometryKind::None;
    uint64 center[3] = {};
    uint64 rotation[4] = {};
    uint64 convexRadius = 0;
    uint32 density = 0;

    bool operator==(const SharedShapeKey&) const noexcept = default;
};

struct SharedShapeKeyHash {
    uint64 operator()(const SharedShapeKey& key) const noexcept;
};

// 원소의 원천·변환으로 키를 만든다(convexRadius·density는 호출자가 hull에만 채운다 — density는
// 안쪽 hull의 Jolt 밀도 bit 값, 질량에 넣지 않으면 0, 7.1.31절 PH7a1). 원천이 없으면
// source가 null이다.
SharedShapeKey MakeSharedShapeKey(const BodyShapeElement& element) noexcept;

class SharedShapeCache {
public:
    explicit SharedShapeCache(Allocator& allocator) noexcept
        : entries_(allocator), mismatches_(allocator) {
    }

    SharedShapeCache(const SharedShapeCache&) = delete;
    SharedShapeCache& operator=(const SharedShapeCache&) = delete;

    // key의 안쪽 형상이다(없으면 null).
    JPH::RefConst<JPH::Shape> Find(const SharedShapeKey& key) const noexcept;

    // 새 항목을 넣는다: key.source 주소인 element의 원천 SharedPtr(convex 점·삼각형·쿠킹 형상)를
    // 쥐어(주소 재사용 방지) shape를 key로 나눈다. 오류: 이미 있는 키·원천 없음·key.source가
    // element 원천이 아님(InvalidArgument), 할당 실패(그대로 — 아무것도 남기지 않는다).
    Result<void> Add(const SharedShapeKey& key, const BodyShapeElement& element,
                     JPH::RefConst<JPH::Shape> shape) noexcept;

    // 쓰는 body가 없으면(안쪽 형상 참조가 캐시 하나뿐) key 항목을 지운다. 없는 키는 무동작이다.
    void Release(const SharedShapeKey& key) noexcept;

    // 형식이 다른 쿠킹 형상을 처음 보는지다(7.1.30절 PH6e3a — 불일치 Warning을 쿠킹 형상마다 한
    // 번만 남긴다). 처음이면 기억하고 참이다. 기억은 약한 참조라 쿠킹 형상이 사라지면 그 주소의
    // 새 형상은 다시 처음이다. 할당 실패면 참(Warning을 다시 남긴다)이다.
    bool FirstFormatMismatch(const SharedPtr<CookedShape>& cooked) noexcept;

    // 항목 수다(시험·진단).
    usize Count() const noexcept {
        return entries_.Count();
    }

private:
    struct Entry {
        // 원천을 쥔다(키 주소가 살아 있게 — 셋 중 하나).
        SharedPtr<ConvexHullPoints> convex;
        SharedPtr<TriangleMeshData> triangles;
        SharedPtr<CookedShape> cooked;
        JPH::RefConst<JPH::Shape> shape;
    };

    HashMap<SharedShapeKey, Entry, SharedShapeKeyHash> entries_;
    // 불일치 Warning을 남긴 쿠킹 형상이다(주소 → 약한 참조).
    HashMap<uptr, WeakPtr<CookedShape>> mismatches_;
};

} // namespace rocks::physics
