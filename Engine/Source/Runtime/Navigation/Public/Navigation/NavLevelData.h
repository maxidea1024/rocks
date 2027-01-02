#pragma once

// 레벨 navigation 데이터 형식이다(Docs/Design/Navigation 5.3절 NV5 — 레벨 패키지의 navmesh tile).
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavLevelDataKind.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavigationAllocator.h>

namespace rocks {

class NamePool;

// 형식 판이다. 쓰기는 늘 이 판이다. 3: tile 표면을 담는다(14.4절).
inline constexpr uint32 NavLevelDataVersion = 3;
// 읽는 가장 오랜 판이다. 더 오래됐거나 새 판이면 열기가 Unsupported다(다시 지어 저장한다). 판 2는
// 표면 없는 데이터로 읽는다.
inline constexpr uint32 NavOldestLevelDataVersion = 2;
// tile 빌드 판이다. tile을 짓는 코드나 형상을 모으는 규칙이 결과를 바꾸면 올린다(지문에 들어가 옛
// 데이터를 버린다 — 5.2절 ND17). 2: 인스턴스 정적 메시를 인스턴스마다 넣는다(13장).
inline constexpr uint32 NavTileBuildVersion = 2;
// 한 레벨 데이터의 byte 상한이다(LevelAssets MaxLevelBodyBytes와 같은 값).
inline constexpr uint64 NavMaxLevelDataBytes = uint64{1} << 30;
// tile 하나의 byte 상한이다.
inline constexpr uint32 NavMaxTileBytes = uint32{64} << 20;
// 레벨 데이터 agent 하나의 경계 상자 수 상한이다.
inline constexpr uint32 NavMaxLevelBoxes = 65536;

// 연 레벨 데이터의 tile 하나다(두 범위는 연 byte를 가리킨다). bytes는 Detour 형식이고 link 영역이
// 0이다. surface는 누른 tile 표면이다(14.3절). 저장할 때 modifier가 통째로 비운 좌표는 bytes가 비고
// 표면만 있다.
struct NavLevelTile {
    NavTileCoord coord{};
    Span<const uint8> bytes;
    Span<const uint8> surface;
};

// 연 레벨 데이터의 agent 항목 하나다(5.3절 — 문자열·tile byte는 연 byte를 가리킨다).
struct NavLevelAgent {
    NavLevelAgent() noexcept
        : boxes(NavigationAllocator()), streamed(NavigationAllocator()),
          tiles(NavigationAllocator()) {
    }

    // agent 이름이다(NavAgentConfig::name의 글자 — 빈 이름은 기본 agent).
    StringView name;
    // 빌드 지문이다(NavBuildFingerprint — 5.2절 ND17).
    ContentHash fingerprint{};
    // 데이터를 만든 navmesh의 원점이다(cm, World 축).
    Vec3d origin{};
    // tile 폭(cm)이다.
    float tileWidth = 0.0f;
    // 만든 navmesh 빌드 계획의 높이 범위다(원점 기준 cm).
    float minHeight = 0.0f;
    float maxHeight = 0.0f;
    // tile 표면을 담은 데이터인지다. 거짓이면 실행 중 modifier를 따르지 못한다(14.5절). 참이어도
    // 걸을 바닥이 없는 좌표에는 표면이 없다.
    bool hasSurfaces = false;
    // 그 레벨 경계 volume 상자다(World cm, (min, max) 사전순).
    Array<Box<double>> boxes;
    // 스트리밍 셀에 있는 tile의 좌표다((y, x) 순서 — NavLevelDataKind::Main만).
    Array<NavTileCoord> streamed;
    // tile이다((y, x) 순서).
    Array<NavLevelTile> tiles;
};

// 연 레벨 navigation 데이터다(byte를 복사하지 않는 보기 — 연 byte가 살아 있는 동안만 쓴다).
//
// 사용 예:
//   Result<NavLevelData> data = NavLevelData::Open(bytes);
//   if (!data) { ... }                       // CorruptData·Unsupported·OutOfMemory
//   for (const NavLevelAgent& agent : data.Value().Agents()) { ... }
//
// 스레드: 연 뒤에는 읽기만 하므로 여러 스레드가 같이 읽어도 된다.
class ROCKS_NAVIGATION_API NavLevelData {
public:
    NavLevelData() noexcept;

    // bytes를 검사하고 연다(5.3절 읽기 검사 — Detour addTile에 넘겨도 안전한 tile만 받는다).
    // 실패: Unsupported(형식·Detour 판·배치 표지가 다름), CorruptData(그 밖의 어긋남 —
    // 길이, 정렬, 같은 좌표·상자·agent 이름, tile 내부 색인, 빈 tile, off-mesh 연결, 비유한 값,
    // 상한, 종류에 맞지 않는 내용 — 8.3절), OutOfMemory.
    static Result<NavLevelData> Open(Span<const uint8> bytes) noexcept;

    // Open과 같되 tile 내용은 보지 않는다(8.6.1절 — tile을 여러 Tick에 나눠 붙이는 셀). 머리말,
    // agent 항목, 좌표 순서, tile 길이만 본다. tile마다 쓰기 직전에 IsTileValid를 불러야 한다.
    // 실패: Open과 같다.
    //
    // 사용 예:
    //   Result<NavLevelData> data = NavLevelData::OpenFrame(bytes);
    //   const NavLevelTile& tile = data.Value().Agents()[0].tiles[i];
    //   if (!NavLevelData::IsTileValid(tile)) { ... }   // CorruptData로 다룬다
    static Result<NavLevelData> OpenFrame(Span<const uint8> bytes) noexcept;

    // tile 하나의 내용이 Detour addTile에 넘겨도 안전한지다(5.3절 tile 검사). 표면만 있는 좌표도
    // 참이다. 표면의 내용은 보지 않는다(풀 때 본다).
    static bool IsTileValid(const NavLevelTile& tile) noexcept;

    // 데이터의 종류다(Docs/Design/Navigation 8.3절).
    NavLevelDataKind Kind() const noexcept {
        return kind_;
    }

    Span<const NavLevelAgent> Agents() const noexcept {
        return agents_.View();
    }

private:
    Array<NavLevelAgent> agents_;
    NavLevelDataKind kind_ = NavLevelDataKind::Whole;
};

// 레벨 하나의 navigation 데이터(NavLevelDataKind::Whole)를 쓴다(5.3절). agent를 설정 순서로 더한 뒤
// Finish로 byte를 얻는다.
//
// 사용 예:
//   NavLevelDataWriter writer;
//   if (!writer.AddAgent(navMesh, agentName, levelBoxes, &names)) { ... }
//   Result<Array<uint8>> bytes = writer.Finish();
//
// 스레드: 한 스레드에서 쓴다(navMesh는 그 스레드 소유).
class ROCKS_NAVIGATION_API NavLevelDataWriter {
public:
    NavLevelDataWriter() noexcept;

    // navMesh에서 boxes(그 레벨 경계 volume 상자) 각각의 빌드 tile 범위에 드는 tile을 agent 하나의
    // 항목으로 더한다(5.2절 ND16). 같은 상자는 하나만 쓴다. 지문은 navMesh 설정·area 표로 셈한다
    // (names로 area 이름을 읽는다 — NavBuildFingerprint). 상자가 없으면 tile 없는 항목이다.
    // 실패(쓴 것은 그대로): NotReady(빈 navmesh), InvalidArgument(유효하지 않은 상자, 이름이 너무
    // 김, names 없음 — Warning), CapacityExceeded(agent·상자·byte 상한, 상자가 원점의 float 정밀도
    // 한도 밖 — Warning), OutOfMemory, 이름 pool의 오류.
    //
    // withSurfaces면 navMesh가 쥔 tile 표면(NavMeshBuilder::Build의 keepSurfaces)도 담는다. tile이
    // 비었어도 표면이 있는 좌표는 쓴다.
    Result<void> AddAgent(const NavMesh& navMesh, StringView agentName,
                          Span<const Box<double>> boxes, NamePool* names,
                          bool withSurfaces = false) noexcept;

    // AddAgent와 같되 replaced 좌표는 navMesh 대신 replacement의 tile을 쓴다(8.8절 — 그 좌표에
    // replacement의 tile이 없으면 쓰지 않는다). replacement는 NavMeshBuilder::BuildSubset이
    // navMesh에서 만든 것이어야 하고, replaced는 (y, x) 순서로 겹치지 않는다(AppendDirtyTiles의
    // 순서). 실패: AddAgent와 같다, InvalidArgument(원점이나 tile 폭이 다른 replacement — Warning).
    Result<void> AddAgentReplacing(const NavMesh& navMesh, const NavMesh& replacement,
                                   Span<const NavTileCoord> replaced, StringView agentName,
                                   Span<const Box<double>> boxes, NamePool* names,
                                   bool withSurfaces = false) noexcept;

    // 머리말을 붙인 byte를 돌려준다(쓴 내용을 옮긴다 — 다시 쓰려면 새 writer). 실패: OutOfMemory.
    Result<Array<uint8>> Finish() noexcept;

private:
    // replacement가 null이면 모든 tile이 navMesh의 것이다.
    Result<void> WriteAgent(const NavMesh& navMesh, const NavMesh* replacement,
                            Span<const NavTileCoord> replaced, StringView agentName,
                            Span<const Box<double>> boxes, NamePool* names,
                            bool withSurfaces) noexcept;

    Array<uint8> body_;
    uint32 agentCount_ = 0;
};

// tile을 바꾸는 설정의 지문이다(5.2절 ND17 — BLAKE3): tile 빌드 판, agent 반경·높이·단 높이·경사,
// 생성 설정(tile·cell 크기, region·단순화, 분할 방식), 빌드 고정 값(다각형 정점 수, detail 표본,
// 변 길이, 가장자리 여유, span 높이 상한), area 표(번호마다 정의 여부·이름 글자·flag). 질의만 쓰는
// 값(질의 범위·node 수·heuristic·비용)은 넣지 않는다. 실패: InvalidArgument(names 없음 — Warning),
// 이름 pool의 오류(Acquire), OutOfMemory.
ROCKS_NAVIGATION_API Result<ContentHash>
NavBuildFingerprint(const NavAgentSettings& agent, const NavMeshGenerationSettings& generation,
                    const NavAreaTable& areas, NamePool* names) noexcept;

} // namespace rocks
