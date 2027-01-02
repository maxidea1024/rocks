#pragma once

#include "PlantPreviewDirections.h"
#include "PlantPreviewValue.h"

#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraphTools/Graph/PlantValue.h>
#include <ProceduralMesh/ProceduralMeshSection.h>

// 노드의 결과를 화면에 놓을 모양으로 바꾼다(Docs/Design/Foliage 21.5절). World와 에셋을 만지지
// 않으므로 계산하는 스레드에서 부른다.
namespace rocks::plant {

// 머티리얼 하나로 그리는 줄기다.
struct PlantPreviewTrunk {
    explicit PlantPreviewTrunk(Allocator& allocator) noexcept
        : section(allocator), material(allocator) {
    }

    ProceduralMeshSection section;
    // 빈 것일 수 있다.
    SoftObjectRef<MaterialBase> material;
};

// 메시 하나로 그리는 잎들이다.
struct PlantPreviewLeaves {
    explicit PlantPreviewLeaves(Allocator& allocator) noexcept
        : mesh(allocator), transforms(allocator) {
    }

    SoftObjectRef<StaticMesh> mesh;
    Array<Transform> transforms;
};

// 선 하나다: 가지의 이웃한 두 점이거나, 본과 그 부모다.
struct PlantPreviewLine {
    Vec3 start;
    Vec3 end;

    bool operator==(const PlantPreviewLine& other) const noexcept = default;
};

// PlantPreviewValue마다의 값이다.
struct PlantPreviewValues {
    float amounts[PlantPreviewValueCount] = {};

    bool operator==(const PlantPreviewValues& other) const noexcept = default;
};

// 화면의 구석에 적는 수다.
struct PlantPreviewCounts {
    usize points = 0;
    usize branches = 0;
    usize bones = 0;
    usize leaves = 0;
    usize trunkTriangles = 0;

    bool operator==(const PlantPreviewCounts& other) const noexcept = default;
};

struct PlantPreviewDraft {
    // 뼈대를 원통으로 그릴 때의 정점 상한이다. 줄기 메시의 상한과 같다.
    static constexpr usize MaxVertices = 4000000;
    // 프레임마다 그리므로 선이 이보다 많으면 담지 않는다.
    static constexpr usize MaxLines = 200000;
    // 뼈대를 그리는 원통의 각의 수다.
    static constexpr uint32 TubeSides = 6;

    explicit PlantPreviewDraft(Allocator& allocator) noexcept
        : trunks(allocator), leaves(allocator), seeds(allocator), branches(allocator),
          values(allocator), directions(allocator), bones(allocator) {
    }

    // 비지 않은 것만 있다.
    Array<PlantPreviewTrunk> trunks;
    Array<PlantPreviewLeaves> leaves;
    // 씨앗의 자리다. 결과가 씨앗일 때만 있다.
    Array<Vec3> seeds;
    Array<PlantPreviewLine> branches;
    // branches와 길이가 같다. 값마다의 범위가 least와 most다.
    Array<PlantPreviewValues> values;
    PlantPreviewValues least;
    PlantPreviewValues most;
    // 선마다 끝점의 방향이다. hasGrowth일 때만 있다.
    Array<PlantPreviewDirections> directions;
    Array<PlantPreviewLine> bones;
    PlantPreviewCounts counts;
    // 잎의 크기는 들지 않는다. 그릴 것이 없으면 Box::Empty다.
    Box<float> bounds = Box<float>::Empty();
    // 정점이 너무 많아 줄기를 뺐는지다.
    bool isTooLarge = false;
    // 선이 너무 많아 branches를 비웠는지다.
    bool hasTooManyLines = false;
    // 나이와 빛 같은 성장의 값이 있는지다.
    bool hasGrowth = false;
};

// 사용 예:
//   PlantPreviewDraft draft(allocator);
//   if (auto built = BuildPlantPreview(output.values[0], cancel, draft); !built) { ... }
//
// 씨앗, 뼈대, 메시가 아닌 값이면 아무것도 넣지 않는다. 오류: 취소면 Cancelled, 할당 실패. 실패하면
// out을 버려야 한다.
Result<void> BuildPlantPreview(const PlantValue& value, const CancelToken& cancel,
                               PlantPreviewDraft& out) noexcept;

} // namespace rocks::plant
