#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <Platform/Atomics.h>

// BakeScene 파일 형식이다(Docs/Design/Ignis 4.5·14.8.3절).
//
//   헤더(44 byte, little-endian): 매직 "RIGB", 형식 판 u32, revision 32 byte, chunk 수 u32
//   chunk 테이블(chunk마다 60 byte, 종류 순): 종류 u32, offset u64, 압축 크기 u64, 원래 크기 u64,
//                                            원래 byte의 BLAKE3 32 byte
//   chunk 몸(테이블 바로 뒤부터 종류 순으로 빈틈없이): 원래 byte의 zstd frame
//
// 원래 byte는 ArchiveWriter 표기이고 첫 값이 그 chunk의 schema 판(u32)이다. revision은 종류 순으로
// (종류 u32, 원래 크기 u64, 원래 byte)를 이은 것의 BLAKE3이라 압축 수준·zstd 판과 관계없다.
//
// 예(추출 → 파일 → worker):
//   Array<uint8> bytes(allocator);
//   if (auto written = WriteBakeScene(scene, bytes); !written) { return written; }
//   BakeScene loaded(allocator);
//   if (auto read = ReadBakeScene(bytes.View(), loaded); !read) { /* CorruptData */ }
namespace rocks {

// 파일 매직 "RIGB"다.
inline constexpr uint8 BakeSceneMagic[4] = {'R', 'I', 'G', 'B'};
// 형식 판이다. 다른 판은 읽지 않는다(CorruptData — 결정 IGD32).
inline constexpr uint32 BakeSceneFormatVersion = 1;
// chunk마다 첫 값으로 두는 schema 판이다. 한 chunk의 내용만 늘릴 때 그 chunk의 판을 올린다.
inline constexpr uint32 BakeSceneChunkSchemaVersion = 1;
// Meshes chunk의 schema 판이다(CM6b3 — variant를 더했다, Docs/Design/Ignis 14.8.3절).
inline constexpr uint32 BakeSceneMeshesSchemaVersion = 2;
// Settings chunk의 schema 판이다(IG7a — supportLowQualityLightmaps를 더했다, Docs/Design/Ignis
// 14.15.3절).
inline constexpr uint32 BakeSceneSettingsSchemaVersion = 2;
// Instances chunk의 schema 판이다(IG8a — level·lightmapResolution과 bakedLevels를 더했다,
// Docs/Design/Ignis 14.18.4절).
// IG3e3b가 surfaceInstance를 더했다(14.8.11절).
inline constexpr uint32 BakeSceneInstancesSchemaVersion = 3;
// Lights chunk의 schema 판이다(IG7g2 — positionRemainder를 더했다, Docs/Design/Ignis 14.11.2절).
inline constexpr uint32 BakeSceneLightsSchemaVersion = 6;
// StationaryChannels chunk의 schema 판이다(IG6a — 광원마다 채널 하나를 담는다).
inline constexpr uint32 BakeSceneStationaryChannelsSchemaVersion = 2;
// MaterialCombos chunk의 schema 판이다(IG4c — 공간을 채널마다 적는다, Docs/Design/Ignis 14.9.11절).
inline constexpr uint32 BakeSceneMaterialCombosSchemaVersion = 3;
// MaterialSurfaces chunk의 schema 판이다(IG6d — 머티리얼 배율을 채널에서 떼어 담는다,
// Docs/Design/Ignis 14.12.5절).
inline constexpr uint32 BakeSceneMaterialSurfacesSchemaVersion = 3;
// 쓰기 zstd 수준이다(단일 스레드 — 같은 입력이면 같은 byte).
inline constexpr int32 BakeSceneCompressionLevel = 3;
inline constexpr usize BakeSceneHeaderBytes = 44;
inline constexpr usize BakeSceneChunkEntryBytes = 60;
// chunk 하나의 원래 크기 상한이다(손상된 크기로 큰 메모리를 잡지 않는다).
inline constexpr uint64 BakeSceneMaxChunkBytes = 4ull * 1024 * 1024 * 1024;

// chunk 종류다(값 고정 — 파일 순서도 이 순서).
enum class BakeSceneChunk : uint32 {
    Settings = 1,
    Meshes = 2,
    Instances = 3,
    Allocations = 4,
    MaterialCombos = 5,
    MaterialSurfaces = 6,
    Lights = 7,
    Sky = 8,
    Volumes = 9,
    Portals = 10,
    StationaryChannels = 11,
};

inline constexpr uint32 BakeSceneChunkCount = 11;

// 장면 내용을 검사한다: 정렬·중복, 번호 범위(인스턴스의 mesh·allocation, 할당의 instance,
// section의 조합 번호, 삼각형 index), 할당·인스턴스 상호 참조(할당의 해상도 = 인스턴스의
// lightmapResolution), bakedLevels의 순서와 중복, 메시 배열 길이, 값 범위(설정 —
// ValidateLightBakeWorldSettings, 플래그의 모르는 bit, enum 값, 하늘 resolution·faces 개수, IES
// 크기, 밀도 mip 범위), 표면(아래). 위반은 InvalidArgument다.
//
// 표면 규칙(14.9.5·14.9.6절):
// - materialSurfaces 길이는 materialCombos와 같다. opacityClip은 유한하고 두 배율은 유한한 0
//   이상이다.
// - 조합의 instanceChannels는 BakeChannelsOf 안에 있다. materialSurfaces에는 나머지 채널만 있고,
//   한 변이 [16, 2048]의 2의 거듭제곱이다.
// - instanceSurfaces는 instanceChannels가 있는 조합을 쓰는 (인스턴스, section)을 순서대로 빠짐없이
//   담고, 있는 채널은 instanceChannels와 같다.
//   표면을 빌리는 인스턴스(surfaceInstance)의 것은 없다. 빌려 준 인스턴스는 자기 표면을 쓰고, 둘 다
//   할당이 없으며, 메시와 section마다의 조합이 같다.
//   할당이 있으면 Grid(한 변 BakeInstanceGridSize), 없으면 Vertex(크기 = 메시 정점 수)다.
// - 채널마다 성분 수·값 길이가 맞고 값이 모두 유한하다.
ROCKS_IGNISCORE_API Result<void> ValidateBakeScene(const BakeScene& scene) noexcept;

// scene을 파일 byte로 out에 쓴다(out의 원래 내용은 바꾼다). 오류: 검사 위반 InvalidArgument, 할당
// 실패 OutOfMemory, chunk가 BakeSceneMaxChunkBytes를 넘음 CapacityExceeded. 실패하면 out은
// 그대로다. compressionLevel은 zstd 수준이다(revision에는 영향이 없다 — 시험·도구용).
ROCKS_IGNISCORE_API Result<void>
WriteBakeScene(const BakeScene& scene, Array<uint8>& out,
               int32 compressionLevel = BakeSceneCompressionLevel) noexcept;

// 파일 byte를 읽어 out에 채운다. 형식·해시·revision·내용 검사 위반은 모두 CorruptData이고, 할당
// 실패는 OutOfMemory다. 실패하면 out은 빈 장면이다. 배열은 out의 allocator를 쓴다. bytes는 호출
// 동안만 읽는다. workCounter를 주면 chunk를 풀고, 대조하고, 해석할 때마다 1씩 올린다(부모가 멈춘
// worker를 가려내는 데 쓴다 — Docs/Design/Ignis 14.10.12절).
ROCKS_IGNISCORE_API Result<void>
ReadBakeScene(Span<const uint8> bytes, BakeScene& out,
              platform::Atomic<uint64>* workCounter = nullptr) noexcept;

// 쓰기와 같은 표기로 revision을 계산한다(압축하지 않는다). 오류는 WriteBakeScene과 같다.
ROCKS_IGNISCORE_API Result<ContentHash> BakeSceneRevision(const BakeScene& scene) noexcept;

// 파일 헤더의 revision을 읽는다(형식·크기만 보고 chunk는 풀지 않는다 — 재개 대조용). 매직·판·
// 크기가 맞지 않으면 CorruptData다.
ROCKS_IGNISCORE_API Result<ContentHash> ReadBakeSceneRevision(Span<const uint8> bytes) noexcept;

} // namespace rocks
