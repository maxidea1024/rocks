#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Collision/BodyCollisionDefaults.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.h>
#include <WorldIntegration/Components/SplineMeshParams.h>

namespace rocks {

// spline 메시를 정하는 값들을 차례로 해시에 넣는다(Docs/Design/Terrain 8.13.6절). 값의 순서가
// 같아야 해시가 같다.
//
// 사용 예:
//   TerrainSplineMeshKey key;
//   key.Add(transform);
//   const ContentHash hash = key.Finish();
class TerrainSplineMeshKey {
public:
    // T는 빈 byte가 없는 수나 enum이다.
    template <class T>
    void Add(const T& value) noexcept {
        static_assert(IsArithmeticV<T> || IsEnumV<T>, "only plain numbers are hashed as bytes");
        hasher_.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)));
    }

    void Add(const Vec2d& value) noexcept {
        Add(value.x);
        Add(value.y);
    }

    void Add(const Vec3d& value) noexcept {
        Add(value.x);
        Add(value.y);
        Add(value.z);
    }

    void Add(const Transform& value) noexcept {
        Add(value.translation);
        Add(value.rotation);
        Add(value.scale);
    }

    void Add(const Quatd& value) noexcept {
        Add(value.x);
        Add(value.y);
        Add(value.z);
        Add(value.w);
    }

    void Add(StringView value) noexcept {
        Add(static_cast<uint64>(value.ByteCount()));
        hasher_.Update(
            Span<const uint8>(reinterpret_cast<const uint8*>(value.Data()), value.ByteCount()));
    }

    template <class T>
    void Add(const SoftObjectRef<T>& value) noexcept {
        Add(value.asset.value.high);
        Add(value.asset.value.low);
        Add(value.objectPath.View());
    }

    void Add(const SplineMeshParams& value) noexcept {
        Add(value.startPos);
        Add(value.startTangent);
        Add(value.startScale);
        Add(value.startRoll);
        Add(value.startOffset);
        Add(value.endPos);
        Add(value.endTangent);
        Add(value.endScale);
        Add(value.endRoll);
        Add(value.endOffset);
        Add(value.polyteClusterBoundsScale);
    }

    // placesInRegions는 어느 Actor에 두는지만 정하므로 넣지 않는다.
    void Add(const TerrainSplineMeshSettings& value) noexcept {
        Add(value.castShadow);
        Add(value.hiddenInGame);
        Add(value.maxDrawDistance);
        Add(value.translucencySortPriority);
        Add(value.renderCustomDepth);
        Add(value.customDepthStencilWriteMask);
        Add(value.customDepthStencilValue);
        Add(value.collision.profileName.View());
        Add(value.collision.collisionEnabled);
        Add(value.collision.objectType);
        Add(static_cast<uint64>(value.collision.customResponses.Size()));
        for (const ChannelResponse& entry : value.collision.customResponses) {
            Add(entry.channel.View());
            Add(entry.response);
        }
    }

    ContentHash Finish() noexcept {
        return hasher_.Finish();
    }

private:
    ContentHasher hasher_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
