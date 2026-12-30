#include "ClothEnvironmentGeometryRead.h"

#include <Cloth/ClothEnvironmentCollision.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>

#include "SimpleCollisionElements.h"

// 천 환경 몫 읽기·복사다(Docs/Design/ClothSimulation 13.4.7절·13.4.9절).
namespace rocks {

namespace {

// 천 환경 몫의 단순 충돌 사본이다(원소 값만 — convex 점 bulk 참조도 값이다).
Result<void> AppendClothEnvironmentShapes(const SimpleCollision& source,
                                          SimpleCollision& target) noexcept {
    if (auto copied = target.spheres.TryAppend(source.spheres.View()); !copied) {
        return copied;
    }

    if (auto copied = target.boxes.TryAppend(source.boxes.View()); !copied) {
        return copied;
    }

    if (auto copied = target.capsules.TryAppend(source.capsules.View()); !copied) {
        return copied;
    }

    if (auto copied = target.taperedCapsules.TryAppend(source.taperedCapsules.View()); !copied) {
        return copied;
    }

    if (auto copied = target.cylinders.TryAppend(source.cylinders.View()); !copied) {
        return copied;
    }

    return target.convexes.TryAppend(source.convexes.View());
}

} // namespace

Result<void> ReadClothEnvironmentGeometry(const SimpleCollision& source, const Package* package,
                                          const LogCategory& category, const char* sourceName,
                                          ClothEnvironmentGeometry& out) noexcept {
    ROCKS_ASSERT(out.geometry.ElementCount() == 0 && out.convexes.IsEmpty());
    Allocator& allocator = out.convexes.GetAllocator();
    if (auto copied = AppendClothEnvironmentShapes(source, out.geometry); !copied) {
        return copied;
    }

    const Span<const CollisionConvex> convexes = out.geometry.convexes.View();
    if (auto reserved = out.convexes.TryReserve(convexes.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < convexes.Size(); ++index) {
        if (auto pushed = out.convexes.TryPushBack(ClothEnvironmentConvex(allocator)); !pushed) {
            return pushed;
        }

        // package가 없으면(Release의 package 없는 읽기 — 물리도 convex를 미룬다) present 거짓
        // 캐시다. 개발 구성은 물리 몫이 이미 package를 요구했다.
        if (package == nullptr) {
            continue;
        }

        // 개발 구성은 물리 몫과 같은 손상이라 실패다.
        ConvexGeometry geometry(allocator);
        if (auto loaded = LoadConvexGeometry(convexes[index], *package, geometry); !loaded) {
            if constexpr (RuntimeConvexHulls) {
                return loaded;
            } else {
                Log::Warning(category,
                             "{Source} convex element {Index} is not used for cloth: {Error}",
                             sourceName, static_cast<uint64>(index), ErrorCodeName(loaded.Error()));
                continue;
            }
        }

        if (auto built =
                BuildClothEnvironmentConvex(convexes[index], geometry, out.convexes[index]);
            !built) {
            return built;
        }
    }

    return Result<void>::Success();
}

Result<void> CopyClothEnvironmentGeometry(const ClothEnvironmentGeometry& source,
                                          ClothEnvironmentGeometry& target) noexcept {
    ROCKS_ASSERT(target.geometry.ElementCount() == 0 && target.convexes.IsEmpty());
    Allocator& allocator = target.convexes.GetAllocator();
    if (auto copied = AppendClothEnvironmentShapes(source.geometry, target.geometry); !copied) {
        return copied;
    }

    if (auto reserved = target.convexes.TryReserve(source.convexes.Size()); !reserved) {
        return reserved;
    }

    for (const ClothEnvironmentConvex& convex : source.convexes) {
        ClothEnvironmentConvex cache(allocator);
        cache.present = convex.present;
        if (auto copied = cache.faces.TryAppend(convex.faces.View()); !copied) {
            return copied;
        }

        if (auto copied = cache.faceIndices.TryAppend(convex.faceIndices.View()); !copied) {
            return copied;
        }

        if (auto copied = cache.points.TryAppend(convex.points.View()); !copied) {
            return copied;
        }

        if (auto pushed = target.convexes.TryPushBack(Move(cache)); !pushed) {
            return pushed;
        }
    }

    target.triangleMeshCount = source.triangleMeshCount;
    return Result<void>::Success();
}

} // namespace rocks
