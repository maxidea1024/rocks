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

// 공유 형상 키다: 원천 객체 주소(원소의 convex 점·삼각형 SharedPtr), 원소 center·rotation(bit 값 —
// 점에 굽는다), hull의 Jolt convex radius(bit 값 — 메시는 0)와 질량에 넣는지(안쪽 hull 밀도 —
// 메시는 거짓).
struct SharedShapeKey {
    const void* source = nullptr;
    uint64 center[3] = {};
    uint64 rotation[4] = {};
    uint64 convexRadius = 0;
    bool contributesToMass = false;

    bool operator==(const SharedShapeKey&) const noexcept = default;
};

struct SharedShapeKeyHash {
    uint64 operator()(const SharedShapeKey& key) const noexcept;
};

// 원소의 원천·변환으로 키를 만든다(convexRadius·density는 호출자가 hull에만 채운다). 원천이 없으면
// source가 null이다.
SharedShapeKey MakeSharedShapeKey(const BodyShapeElement& element) noexcept;

class SharedShapeCache {
public:
    explicit SharedShapeCache(Allocator& allocator) noexcept : entries_(allocator) {
    }

    SharedShapeCache(const SharedShapeCache&) = delete;
    SharedShapeCache& operator=(const SharedShapeCache&) = delete;

    // key의 안쪽 형상이다(없으면 null).
    JPH::RefConst<JPH::Shape> Find(const SharedShapeKey& key) const noexcept;

    // 새 항목을 넣는다: element의 원천 SharedPtr를 쥐어(주소 재사용 방지) shape를 key로 나눈다.
    // 오류: 이미 있는 키·원천 없음(InvalidArgument), 할당 실패(그대로 — 아무것도 남기지 않는다).
    Result<void> Add(const SharedShapeKey& key, const BodyShapeElement& element,
                     JPH::RefConst<JPH::Shape> shape) noexcept;

    // 쓰는 body가 없으면(안쪽 형상 참조가 캐시 하나뿐) key 항목을 지운다. 없는 키는 무동작이다.
    void Release(const SharedShapeKey& key) noexcept;

    // 항목 수다(시험·진단).
    usize Count() const noexcept {
        return entries_.Count();
    }

private:
    struct Entry {
        // 원천을 쥔다(키 주소가 살아 있게 — 둘 중 하나).
        SharedPtr<ConvexHullPoints> convex;
        SharedPtr<TriangleMeshData> triangles;
        JPH::RefConst<JPH::Shape> shape;
    };

    HashMap<SharedShapeKey, Entry, SharedShapeKeyHash> entries_;
};

} // namespace rocks::physics
