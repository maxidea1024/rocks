#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraphTools/Graph/PlantNodeWork.h>
#include <PlantGraphTools/Graph/PlantPinType.h>
#include <PlantGraphTools/Meshes/PlantMeshSource.h>
#include <PlantGraphTools/Surface/PlantSurfaceSource.h>

// 식물 그래프의 노드 종류 표다(Docs/Design/Foliage 15.4절). 등록(PlantGraphCatalog)과 계획
// (PlantGraphPlan)이 같은 표를 읽는다. 종류를 더하는 자리는 PlantNodeType.cpp의 표 한 줄이다.
namespace rocks::plant {

// 노드의 설정 Record를 읽을 때 쓰는 것이다. Registry의 소유 스레드에서만 쓴다.
struct PlantSettingsSource {
    // 만들 계산의 것이다. 계산이 끝날 때까지 살고 아무 스레드에서나 부를 수 있어야 한다.
    Allocator& allocator;
    ObjectRegistry& objects;
    const ObjectAccessContext& access;
    // 비었으면 기본값이다.
    Span<const uint8> record;
    // 설정이 가리키는 메시를 주는 곳이다. 없어도 된다.
    PlantMeshSource* meshes = nullptr;
    // 실패한 까닭이 설정이 아니면 그것(kind와 count)을 적는다. 없어도 된다.
    PlantGraphProblem* problem = nullptr;
    // 설정이 가리키는 줄기 단면과 높이 그림을 주는 곳이다. 없어도 된다.
    PlantSurfaceSource* surfaces = nullptr;
    // 이은 입력 핀의 비트다(0번 핀이 가장 낮은 비트). 이은 값이 대신하는 설정은 읽지 않아도 된다.
    uint32 connectedPins = 0;
};

// 입력 핀 하나다.
struct PlantNodePin {
    // 저장되는 이름이다. 바꾸지 않는다.
    StringView key;
    PlantPinType type = PlantPinType::Skeleton;
    // 잇지 않아도 되는지다.
    bool isOptional = false;
    // 연결을 여럿 받는지다. 아니면 하나다.
    bool allowsMany = false;
    // 편집기가 접어 두는 고급 핀인지다.
    bool isAdvanced = false;
};

struct PlantNodeType {
    // 저장되는 이름이다. 바꾸지 않는다.
    StringView type;
    // 영어 표시 문구다.
    StringView displayName;
    StringView category;
    StringView keywords;
    StringView tooltip;
    Span<const PlantNodePin> inputs;
    // 설정에 따라 열리는 핀이 달라지는 노드만 둔다. 열린 inputs를 비트로 낸다(0번 핀이 가장 낮은
    // 비트). null이면 모두 열려 있다. record는 설정 Record이고 비었으면 기본값이다. 닫힌 핀은
    // 편집기에 없고, 남은 연결은 계획이 보지 않는다. 오류: 읽을 수 없는 Record, 할당 실패.
    Result<uint32> (*openInputs)(Allocator& allocator, Span<const uint8> record) noexcept = nullptr;
    // 출력은 하나이고 이름은 PlantNodeOutputPin이다.
    PlantPinType output = PlantPinType::Skeleton;
    // 거짓이면 출력 핀이 없다. output은 그 노드를 계산한 값의 형식이다.
    bool hasOutput = true;
    // 계산의 판이다. 같은 설정과 입력이 다른 결과를 내게 고치면 올린다.
    uint32 revision = 1;
    // 설정 struct다.
    const TypeSchema& (*settings)() noexcept = nullptr;
    // 설정을 읽어 계산을 만든다. 오류: Record를 읽을 수 없으면 그 오류, 할당 실패.
    Result<UniquePtr<PlantNodeWork>> (*makeWork)(const PlantSettingsSource& source) noexcept =
        nullptr;
};

inline constexpr StringView PlantGraphDomainName = "Plant";
inline constexpr StringView PlantNodeOutputPin = "Out";
// 노드 서술의 판이다.
inline constexpr uint32 PlantNodeVersion = 1;
// 새 그래프에 놓는 두 노드다.
inline constexpr StringView PlantPointScatterNode = "Plant.PointScatter";
inline constexpr StringView PlantSeedGeneratorNode = "Plant.SeedGenerator";
inline constexpr StringView PlantExportNodeType = "Plant.Export";
inline constexpr StringView PlantBarkSheetNodeType = "Plant.BarkSheet";

// 모든 노드 종류다. 정적 data다.
ROCKS_PLANTGRAPHTOOLS_API Span<const PlantNodeType> PlantNodeTypes() noexcept;

} // namespace rocks::plant
