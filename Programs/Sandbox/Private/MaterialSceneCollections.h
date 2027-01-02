#pragma once

#include "MaterialSceneInstanceGroups.h"
#include "MaterialScenePrimitiveData.h"
#include "TestParameterCollections.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderParameterCollectionUpdate.h>
#include <RenderData/SceneChangeList.h>

// 장면 PC(파라미터 컬렉션 — Docs/Design/MaterialSystem 9.9절 "Sandbox 장면")다. 컬렉션을 읽는
// 머티리얼의 그림을, 같은 값을 상수로 적은 머티리얼의 그림과 프레임마다 견준다. 물체, 기준 그림,
// view, 조명은 장면 CP의 것이다.
//
// 표면과 광선의 프레임: (1)(2) 기본값, (3) 높이를 바꿈, (4) 색을 바꿈, (5) 색을 기준의 값으로
// 되돌림(카메라도 옮긴다). 나머지 부분은 World가 처음부터 기준의 값을 보내고 (4)에 바꾼다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId CollectionSceneId{94, 1, 0};

// 따로 그리는 부분이다.
enum class CollectionScenePart : rocks::uint8 {
    Meshes,
    // Deferred만 그린다.
    Polyte,
    Terrain,
    // 이종 볼륨이다. Deferred만 그린다.
    Volume,
    Fog,
    // 광선이 맞은 메시다. 광선을 쏘는 장치의 Deferred만 그린다.
    Rays,
    // 벽이 없는 하늘의 볼륨 구름이다.
    Cloud,
    // 광원 둘의 광원 함수다.
    LightFunction,
    // bloom 앞의 후처리 머티리얼이다.
    PostProcess,
    Count
};

inline constexpr rocks::uint32 CollectionSceneParts =
    static_cast<rocks::uint32>(CollectionScenePart::Count);

const char* CollectionScenePartName(CollectionScenePart part) noexcept;

// 물체를 그리는 방법이다.
enum class CollectionSceneMode : rocks::uint8 {
    // 값을 상수로 적은 머티리얼이다(기준 그림).
    Constants,
    // 컬렉션을 읽는 머티리얼이다.
    Collections
};

// 색을 읽는 컬렉션과 높이를 읽는 컬렉션이다.
struct CollectionSceneCollections {
    const TestParameterCollection* tint = nullptr;
    const TestParameterCollection* motion = nullptr;
};

// 시험 머티리얼이 읽는 컬렉션에서 찾는다. 하나라도 없거나 자리가 맞지 않으면 거짓이다.
bool FindCollectionSceneCollections(const TestParameterCollections& all,
                                    CollectionSceneCollections& out) noexcept;

// 한 프레임의 변경이다. 배열을 갖고 있으므로 렌더러가 packet을 적용할 때까지 살아 있어야 하고
// 옮기지 않는다.
//
//   CollectionSceneChanges changes(allocator);
//   if (!changes.Build(part, mode, step, materials, assets, collections)) { ... }   // 할당 실패
//   changes.AppendTo(packet.changes);
class CollectionSceneChanges {
public:
    explicit CollectionSceneChanges(rocks::Allocator& allocator) noexcept;
    CollectionSceneChanges(const CollectionSceneChanges&) = delete;
    CollectionSceneChanges& operator=(const CollectionSceneChanges&) = delete;

    bool Build(CollectionScenePart part, CollectionSceneMode mode, rocks::uint32 step,
               const PrimitiveDataSceneMaterials& materials, const PrimitiveDataSceneAssets& assets,
               const CollectionSceneCollections& collections) noexcept;

    // 장면 CP의 칸과 컬렉션, 구름의 칸을 채운다. 나머지 칸은 건드리지 않는다.
    void AppendTo(rocks::render::SceneChangeList& changes) const noexcept;

private:
    static constexpr rocks::uint32 MaxUpdates = 2;

    bool SendTint(const TestParameterCollection& collection, const float (&tint)[3]) noexcept;
    bool SendLift(const TestParameterCollection& collection, float lift) noexcept;
    void AddUpdate(const TestParameterCollection& collection,
                   const rocks::Array<rocks::Vec4>& values) noexcept;

    PrimitiveDataSceneChanges objects_;
    rocks::Array<rocks::Vec4> tint_;
    rocks::Array<rocks::Vec4> motion_;
    rocks::render::RenderParameterCollectionUpdate updates_[MaxUpdates];
    rocks::uint32 updateCount_ = 0;
    rocks::render::RenderVolumetricCloudDesc cloud_;
    bool addsCloud_ = false;
};

// 컬렉션을 읽은 run을 상수로 그린 run과 대조하고, 값이 바뀐 프레임에 그림과 그림자가 정말
// 바뀌었는지 본다.
void CheckCollectionScene(CollectionScenePart part, const InstanceGroupSceneReadback& constants,
                          const InstanceGroupSceneReadback& collections,
                          InstanceGroupSceneCheck check) noexcept;

} // namespace sandbox
