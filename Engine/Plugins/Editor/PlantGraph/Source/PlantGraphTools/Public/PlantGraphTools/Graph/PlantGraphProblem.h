#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <PlantGraphTools/Surface/PlantBarkLayout.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonFault.h>

// 식물 그래프를 계산할 수 없는 까닭과 경고다(Docs/Design/Foliage 15.5절).
namespace rocks::plant {

enum class PlantGraphProblemKind : uint8 {
    None,
    // 문서에 주 그래프가 없거나 도메인이 다르다.
    BadDocument,
    // 접힌 노드를 펼 수 없다: 꺼져 있다, 입력 하나에 연결이 여럿이다, 너무 깊이 접혀 있다.
    CollapsedDisabled,
    CollapsedManyEdges,
    CollapsedTooDeep,
    // 고른 노드에 보일 값이 없다: 나가는 것이 없는 접힌 노드나 그 경계, 설정 노드.
    NoOutput,
    // 등록하지 않은 노드 종류다.
    UnknownNode,
    // 연결이 돌아온다.
    Cycle,
    // 이어진 출력이 없거나 형식이 입력과 다르다.
    BadConnection,
    // 이어야 하는 입력이 비었다.
    MissingInput,
    // 하나만 받는 입력에 연결이 여럿이다. 접힌 노드를 펴면 생길 수 있다.
    ManyConnections,
    // 설정 노드 둘이 식물의 같은 곳에 걸렸다.
    SamePlace,
    // 노드의 설정을 읽을 수 없다.
    BadSettings,
    // 노드가 쓰는 메시를 아직 불러오는 중이다. 끝나면 계획을 다시 만든다.
    MeshLoading,
    // 노드가 쓰는 메시를 읽을 수 없다.
    BadMesh,
    // 노드가 쓰는 메시들의 삼각형이 PlantNodeTriangleLimit를 넘었다.
    MeshTooLarge,
    // 성장 자료가 있어야 하는 노드에 그것이 없는 뼈대가 왔다.
    NeedsGrowth,
    // 뼈대가 크기의 상한을 넘었다.
    TooLarge,
    // 노드가 규칙을 어긴 뼈대를 냈다. 노드의 결함이다.
    BrokenResult,
    // 경고: 간격을 지키며 놓을 자리가 없어 씨앗이 모자란다. count가 모자란 수다.
    FewerSeeds,
    // 경고: 팔레트에 놓을 메시가 없어 아무것도 놓지 않았다.
    EmptyPalette,
    // 노드가 쓰는 줄기 단면이나 높이 그림을 읽을 수 없다.
    BadSurface,
    // 경고: 높이 그림에 sRGB가 켜져 있다. 값은 적힌 그대로 쓴다.
    SrgbHeights,
    // 나무껍질 시트를 놓을 수 없다: 띠가 없다, 빈 띠다, 한 띠에 같은 채널이 둘이다, 이름이 빈
    // Custom이다, 띠가 너무 좁다, 띠들이 시트보다 넓다. 띠의 것이면 count가 1부터 센 띠의 번호다.
    BarkNoStrips,
    BarkEmptyStrip,
    BarkRepeatedChannel,
    BarkUnnamedChannel,
    BarkTooNarrow,
    BarkTooWide,
    // 경고: 한 띠의 그림들이 비율이 다르다. count가 띠의 번호다.
    BarkMixedShapes,
    // 경고: 시트를 쓰는 Mesh Builder에 시트를 잇지 않았다.
    MissingBarkSheet,
    // 경고: 시트에 그 번호의 띠가 없다. count가 머티리얼 항목의 번호다.
    MissingBarkStrip,
    // 밖으로 낸 값을 노드에 넣을 수 없다: 노드나 필드가 없다, 형식이 맞지 않다, 값이나 범위가
    // 잘못됐다, 한 필드에 값이 둘이다. node는 넣을 곳의 것이다.
    BadParameter,
    // 경고: 그래프가 값의 형식을 바꿔 대신하는 값을 쓰지 않았다.
    ParameterTypeChanged,
    // 경고: 대신하는 값이 범위를 벗어나 범위로 잘랐다.
    ParameterOutOfRange,
    // Subgraph 노드에 그래프를 정하지 않았거나 그 그래프를 읽을 수 없다.
    BadSubgraph,
    // 그래프가 Subgraph를 지나 자신을 다시 쓴다.
    SubgraphCycle,
    // Subgraph가 PlantSubgraphMaxDepth보다 깊이 겹쳐 있다.
    SubgraphTooDeep,
    // Subgraph 노드에 적힌 핀이 가리키는 그래프의 지금 핀과 다르다.
    StaleSubgraph,
    // 안쪽 그래프의 Graph Input이나 Graph Output이 접은 노드 안에 있다.
    CollapsedGraphPin
};

struct PlantGraphProblem {
    PlantGraphProblemKind kind = PlantGraphProblemKind::None;
    // 문제의 노드와 그 노드가 든 그래프(접힌 노드 안이면 그 하위 그래프)다. 문서 전체의 문제면
    // 0이다.
    Guid node{};
    Guid graph{};
    // BrokenResult와 TooLarge가 어긴 규칙이다.
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    // BadSettings, BadMesh, BadSurface의 까닭이다.
    ErrorCode error = ErrorCode::None;
    // FewerSeeds의 모자란 수나 띠의 번호다. BadSurface와 SrgbHeights는 띠의 그림일 때만 적는다.
    uint32 count = 0;
    // BadParameter, ParameterTypeChanged, ParameterOutOfRange의 값(PlantGraphParameter::id)이다.
    Guid parameter{};
    // Subgraph 안의 문제면 안쪽의 식물 그래프와 그 안의 노드, 그 노드가 든 그래프다. node와 graph는
    // 보는 그래프의 Subgraph 노드다(PlantNodeOrigins::Explain).
    AssetId insideAsset{};
    Guid insideNode{};
    Guid insideGraph{};

    // 결과는 나오는 문제인지다.
    bool IsWarning() const noexcept {
        switch (kind) {
        case PlantGraphProblemKind::FewerSeeds:
        case PlantGraphProblemKind::EmptyPalette:
        case PlantGraphProblemKind::SrgbHeights:
        case PlantGraphProblemKind::BarkMixedShapes:
        case PlantGraphProblemKind::MissingBarkSheet:
        case PlantGraphProblemKind::MissingBarkStrip:
        case PlantGraphProblemKind::ParameterTypeChanged:
        case PlantGraphProblemKind::ParameterOutOfRange:
            return true;
        default:
            return false;
        }
    }
};

// kind를 사람에게 보이는 영어 문구다. None이면 빈 글이다. 정적 data다.
ROCKS_PLANTGRAPHTOOLS_API StringView PlantGraphProblemMessage(PlantGraphProblemKind kind) noexcept;

// PlantGraphProblem::count가 번호일 때 그것이 세는 것의 영어 이름이다("strip"). 번호가 아니면 빈
// 글이다. 정적 data다.
ROCKS_PLANTGRAPHTOOLS_API StringView PlantGraphProblemCounts(PlantGraphProblemKind kind) noexcept;

// 시트를 놓을 수 없는 까닭의 문제다. None이면 None이다.
ROCKS_PLANTGRAPHTOOLS_API PlantGraphProblemKind ProblemOfPlantBark(PlantBarkFault fault) noexcept;

} // namespace rocks::plant
