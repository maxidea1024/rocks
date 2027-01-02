#pragma once

#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

// 패키지 포맷 v1의 상수·열거와 헤더·섹션 표 값이다(Docs/Design/AssetSystem 5.1·5.2절).
// 쓰기는 PackageWriter.h, 읽기·검증은 PackageReader.h가 이 정의를 같이 쓴다.
//
// 물리 배치(모든 정수 little-endian, Guid는 high·low u64):
//   [0, 64)          헤더(PackageHeader — 아래 offset 표)
//   [64, table)      섹션들(kind 오름차순, 비-Bulk 8 정렬, Bulk는 bulkAlignment 정렬)
//   [table, end)     섹션 표 sectionCount × 32 byte + u32 tableCrc
// 섹션 사이 byte는 정렬 패딩(0)뿐이다.
// 헤더 offset: 0 magic "RPKG", 4 formatVersion(u16), 6 headerBytes(u16 = 64), 8 flags(u32 — Editor
// 1· Cooked 2 중 정확히 하나), 12 sectionCount(u32, 1–32), 16 sectionTableOffset(u64, 8 정렬), 24
// fileBytes(u64 = table + 32 × count + 4), 32 assetId(Guid), 48 bulkAlignment(u32), 52 reserved(8
// byte, 0), 60 headerCrc(u32 = CRC32(byte 0–59)).
namespace rocks {

// 패키지 파일의 첫 4 byte다("RPKG").
inline constexpr uint8 PackageMagic[4] = {'R', 'P', 'K', 'G'};

// 이 엔진이 쓰고 읽는 컨테이너 버전이다(AS 5.3절 컨테이너 축).
// 3: 스트리밍 bulk(sidecar — BulkIndex Sidecar flag·Sidecar 섹션, AS 20절 PR12a).
inline constexpr uint16 PackageFormatVersion = 4;

// 헤더 크기다(모든 포맷 버전에서 고정 — 버전 판정 전에 headerCrc 위치를 알아야 한다).
inline constexpr uint32 PackageHeaderBytes = 64;

// 섹션 표 항목 하나의 크기다({kind, flags, offset, bytes, crc32, schemaVersion}).
inline constexpr uint32 PackageSectionEntryBytes = 32;

// 섹션 수 상한이다.
inline constexpr uint32 PackageMaxSections = 32;

// 파일 크기 상한이다(64 GiB).
inline constexpr uint64 PackageMaxFileBytes = uint64{64} * 1024 * 1024 * 1024;

// 비-Bulk 섹션 하나의 크기 상한이다(64 MiB — graph v2 maxBytes와 같다).
inline constexpr uint64 PackageMaxSectionBytes = uint64{64} * 1024 * 1024;

// export 수 상한이다(graph v2 maxObjects와 같다).
inline constexpr uint32 PackageMaxExports = 4096;

// object import 수 상한이다(graph v2 maxExternalReferences와 같다).
inline constexpr uint32 PackageMaxObjectImports = 131072;

// 패키지 안 문자열(export·import 이름, 프로파일 id) 하나의 byte 상한이다.
inline constexpr uint32 PackageMaxStringBytes = 4096;

// bulkAlignment 범위(2의 거듭제곱)와 기본값이다(에디터 64, 쿠킹은 프로파일 값 — 기본 4096).
inline constexpr uint32 PackageMinBulkAlignment = 8;
inline constexpr uint32 PackageMaxBulkAlignment = 65536;
inline constexpr uint32 PackageEditorBulkAlignment = 64;
inline constexpr uint32 PackageDefaultCookedBulkAlignment = 4096;

// 비-Bulk 섹션과 섹션 표의 정렬이다.
inline constexpr uint32 PackageSectionAlignment = 8;

// 헤더 flags다. 정확히 하나만 켠다(AS 5.1절 검증 1).
enum class PackageKind : uint32 {
    Editor = 1,
    Cooked = 2
};

// 섹션 종류다. 값이 물리 순서다(AS 5.1절 — kind 오름차순 고정).
enum class PackageSectionKind : uint32 {
    Summary = 1,
    Exports = 2,
    ObjectImports = 3,
    Dependencies = 4,
    Objects = 5,
    ImportRecord = 6,
    Tags = 7,
    Bulk = 8,
    BulkIndex = 9,
    // sidecar 파일의 정체와 블록 해시 표다(AS 20.1 4 — 쿠킹 패키지에 Sidecar bulk가 있을 때만).
    Sidecar = 10,
    // 선택 sidecar 파일의 정체와 블록 해시 표다(AS 21.1 3 — 쿠킹 패키지에 Optional bulk가 있을
    // 때만, 내용 배치는 Sidecar와 같다).
    OptionalSidecar = 11
};

// 알려진 섹션 종류의 수다(1..이 값).
inline constexpr uint32 PackageKnownSectionKinds = 11;

// 섹션 표 flags 비트다. 정의되지 않은 비트는 CorruptPackage다.
enum class PackageSectionFlags : uint32 {
    None = 0,
    // 이 섹션을 모르는 reader는 패키지를 해석할 수 없다.
    Required = 1,
    // 섹션 표의 crc32 칸은 0이고 entry별 CRC로 검증한다(Bulk).
    PerEntryChecksum = 2
};

inline constexpr uint32 PackageSectionFlagsMask = 3;

// 이 엔진이 쓰고 읽는 섹션 schemaVersion이다(AS 5.3절 섹션 축). Exports만 2도 있다.
inline constexpr uint32 PackageSectionSchemaVersion = 1;

// 선언 subobject 항목이 든 Exports 섹션의 schemaVersion이다(AS 5.8절). 없는 패키지는 1로 써서
// byte가 그대로이고, 이 형식을 모르는 엔진은 이 값으로 손상이 아니라 더 새 버전임을 안다. 쿠커
// 키에는 PackageSectionSchemaVersion만 들어간다. 이 값을 다시 올리면 다른 입력이 그대로인 에셋은
// 다시 쿠킹되지 않으므로, 그때는 CookerVersion(AssetCooker/CookKeys.h)도 올린다.
inline constexpr uint32 PackageExportsSubobjectSchemaVersion = 2;

// Exports 항목 flags다.
enum class PackageExportFlags : uint32 {
    None = 0,
    // 대표 에셋(export 1)만 가진다.
    Primary = 1,
    // 객체 단위 EditorOnly(쿠킹 패키지에 없다). v1은 이 비트를 쓰지 않는다 — 객체를 EditorOnly로
    // 표시하는 클래스 지정자가 아직 없어 writer는 0을 쓰고 reader는 켜진 비트를 CorruptPackage로
    // 거부한다(구현에서 정한 점, AS 5.2절).
    EditorOnly = 2,
    // 소유 객체(outerIndex의 export)의 클래스가 선언한 subobject다. 항목 끝에 SubobjectGuid가 있다
    // (AS 5.8절).
    DeclaredSubobject = 4
};

// Dependencies 항목 종류다(AS 6.2절). 정렬 키 (assetId, kind)의 kind 순서도 이 값이다.
enum class PackageDependencyKind : uint32 {
    Hard = 1,
    Soft = 2,
    EditorOnly = 3,
    Build = 4,
    ImportOwner = 5
};

// bulk entry 저장 codec이다(AS 5.2절 BulkIndex). Zstd entry의 저장 byte는 Zstd 블록
// 컨테이너(RCBK — Compression/CompressedBlocks.h)이고 블록마다 압축이 줄이지 못하면 그 블록은 raw로
// 담긴다. 0 byte entry는 언제나 None이다.
enum class BulkCodec : uint32 {
    None = 0,
    Zstd = 1
};

// writer가 쓰는 Zstd bulk 블록 크기(log2 — 256 KiB)다. 압축 메모리 피크가 블록 하나다(AS 5.5절 3).
// 블록 크기는 컨테이너 헤더에 기록되므로 reader는 이 값에 기대지 않는다(바꾸면 쿠킹 byte가 바뀐다).
inline constexpr uint32 PackageBulkBlockSizeLog2 = 18;

// BulkIndex 항목 flags다.
enum class BulkEntryFlags : uint32 {
    None = 0,
    // 모든 참조 위치가 EditorOnly 필드다(쿠킹 패키지에서는 0이어야 한다).
    EditorOnly = 1,
    // entry가 패키지가 아니라 sidecar 파일에 있다(AS 20.1 4 — 쿠킹 패키지만, codec None, offset은
    // sidecar 파일 안 위치).
    Sidecar = 2,
    // entry가 따로 설치할 수 있는 선택 sidecar 파일에 있다(AS 21.1 3 — 쿠킹 패키지만, codec None,
    // Sidecar와 함께 켜지 않는다, offset은 선택 sidecar 파일 안 위치).
    Optional = 4
};

inline constexpr uint32 BulkEntryFlagsMask = 7;

// sidecar 파일 종류다(AS 21.1 — 패키지마다 종류별로 하나까지).
enum class SidecarKind : uint8 {
    // 스트리밍 bulk sidecar(.rbsc — 패키지와 함께 늘 있어야 한다).
    Streaming = 0,
    // 선택 payload sidecar(.rbso — 따로 설치하며 없어도 된다).
    Optional = 1
};

inline constexpr uint32 SidecarKindCount = 2;

// entry가 패키지 밖(sidecar·선택 sidecar)에 있는지와 그 파일 종류다(Prepare·예산·Decode가 뺀다).
constexpr bool IsBulkOutsidePackage(uint32 flags) noexcept {
    return (flags & (static_cast<uint32>(BulkEntryFlags::Sidecar) |
                     static_cast<uint32>(BulkEntryFlags::Optional))) != 0;
}

constexpr SidecarKind BulkSidecarKind(uint32 flags) noexcept {
    return (flags & static_cast<uint32>(BulkEntryFlags::Optional)) != 0 ? SidecarKind::Optional
                                                                        : SidecarKind::Streaming;
}

// 파일 종류의 BulkIndex flag·섹션 종류다.
constexpr BulkEntryFlags SidecarEntryFlag(SidecarKind kind) noexcept {
    return kind == SidecarKind::Optional ? BulkEntryFlags::Optional : BulkEntryFlags::Sidecar;
}

constexpr PackageSectionKind SidecarSectionKind(SidecarKind kind) noexcept {
    return kind == SidecarKind::Optional ? PackageSectionKind::OptionalSidecar
                                         : PackageSectionKind::Sidecar;
}

// sidecar 파일(AS 20.1 3)의 첫 4 byte다("RBSC").
inline constexpr uint8 SidecarMagic[4] = {'R', 'B', 'S', 'C'};
// 선택 sidecar 파일(AS 21.1 2)의 첫 4 byte다("RBSO" — 나머지 형식은 sidecar와 같다).
inline constexpr uint8 OptionalSidecarMagic[4] = {'R', 'B', 'S', 'O'};
// sidecar 파일 형식 판이다.
inline constexpr uint16 SidecarFormatVersion = 2;
// sidecar 머리 크기다: 0 magic, 4 formatVersion(u16), 6 headerBytes(u16 = 64), 8
// bulkAlignment(u32), 12 entryCount(u32), 16 fileBytes(u64), 24 assetId(Guid), 40 reserved(20 byte,
// 0), 60 headerCrc(u32 = CRC32(byte 0–59)). entry 본문은 머리 뒤 bulkAlignment 정렬로 BulkIndex
// 순서대로 잇는다.
inline constexpr uint32 SidecarHeaderBytes = 64;
// sidecar 블록 해시 단위다(AS 20.1 4 — UE IoStore 압축 블록과 같은 64 KiB). 범위는 4 KiB–1 MiB의
// 2의 거듭제곱이다.
inline constexpr uint32 SidecarHashBlockBytes = 64 * 1024;
inline constexpr uint32 SidecarMinHashBlockBytes = 4 * 1024;
inline constexpr uint32 SidecarMaxHashBlockBytes = 1024 * 1024;
// Sidecar 섹션의 고정 앞부분 크기다(fileBytes u64, hash 32, hashBlockBytes u32, hashCount u32 —
// 그 뒤 블록 SHA-256 × hashCount).
inline constexpr uint32 SidecarSectionFixedBytes = 48;

// sidecar 파일 머리(AS 20.1 3)에 있어야 할 값이다(ExpectedSidecarHeader가 패키지에서 만든다 — 범위
// 읽기 손잡이는 이 값을 복사해 쥔다).
struct SidecarHeaderExpectation {
    // 파일 종류다(magic — RBSC·RBSO).
    SidecarKind kind = SidecarKind::Streaming;
    uint32 bulkAlignment = 0;
    // Sidecar 항목 수다.
    uint32 entryCount = 0;
    uint64 fileBytes = 0;
    AssetId asset{};
};

// 패키지 Sidecar 섹션 값이다(검증을 지난 것 — sidecar 파일 크기·SHA-256과 블록 해시 표).
struct PackageSidecarInfo {
    uint64 fileBytes = 0;
    ContentHash hash{};
    uint32 hashBlockBytes = SidecarHashBlockBytes;
    // 블록 SHA-256 표다(ceil(fileBytes / hashBlockBytes)개 — 소유자의 저장소를 가리킨다).
    Span<const ContentHash> blockHashes{};
};

// 헤더 값이다(검증을 지난 것 — PackageReader가 만든다).
struct PackageHeader {
    uint16 formatVersion = PackageFormatVersion;
    PackageKind kind = PackageKind::Cooked;
    uint32 sectionCount = 0;
    uint64 sectionTableOffset = 0;
    uint64 fileBytes = 0;
    AssetId assetId{};
    uint32 bulkAlignment = PackageDefaultCookedBulkAlignment;
};

// 섹션 표 항목 하나다.
struct PackageSectionEntry {
    PackageSectionKind kind = PackageSectionKind::Summary;
    uint32 flags = 0;
    uint64 offset = 0;
    uint64 bytes = 0;
    uint32 crc32 = 0;
    uint32 schemaVersion = PackageSectionSchemaVersion;
};

// 이 엔진이 읽는 가장 높은 섹션 schemaVersion이다(가장 낮은 값은 PackageSectionSchemaVersion).
constexpr uint32 PackageSectionMaxSchemaVersion(PackageSectionKind kind) noexcept {
    return kind == PackageSectionKind::Exports ? PackageExportsSubobjectSchemaVersion
                                               : PackageSectionSchemaVersion;
}

// 섹션 종류별로 고정된 표 flags다(AS 5.2절 표). 모르는 종류는 0이다.
constexpr uint32 PackageSectionRequiredFlags(PackageSectionKind kind) noexcept {
    switch (kind) {
    case PackageSectionKind::Summary:
    case PackageSectionKind::Exports:
    case PackageSectionKind::ObjectImports:
    case PackageSectionKind::Dependencies:
    case PackageSectionKind::Objects:
    case PackageSectionKind::BulkIndex:
    case PackageSectionKind::Sidecar:
    case PackageSectionKind::OptionalSidecar:
        return static_cast<uint32>(PackageSectionFlags::Required);
    case PackageSectionKind::Bulk:
        return static_cast<uint32>(PackageSectionFlags::Required) |
               static_cast<uint32>(PackageSectionFlags::PerEntryChecksum);
    case PackageSectionKind::ImportRecord:
    case PackageSectionKind::Tags:
        return 0;
    }

    return 0;
}

// kind가 알려진 섹션 종류인지다.
constexpr bool IsKnownPackageSection(uint32 kind) noexcept {
    return kind >= 1 && kind <= PackageKnownSectionKinds;
}

// 압축을 푼 bulk entry 하나의 위치다(raw byte 버퍼 안 offset — Package가 소유한 버퍼,
// DecodePackageBulk). 패키지 밖 bulk(sidecar·선택 sidecar — AS 20.1 7·21.1 5)는 풀지 않으므로
// streamed가 참이고 offset은 그 파일 안 위치, file은 파일 종류, crc32는 entry 저장 CRC다(범위 읽기
// 손잡이가 쓴다).
struct PackageBulkSlot {
    uint64 offset = 0;
    uint64 rawBytes = 0;
    ContentHash hash{};
    bool streamed = false;
    uint32 crc32 = 0;
    SidecarKind file = SidecarKind::Streaming;
};

// 패키지 지문이다(AS 5.5절 — 헤더 + 섹션 표 byte의 SHA-256). 저장의 외부 변경 검출과 AssetIndex
// 캐시가 쓴다. 섹션 CRC가 표에 있으므로 표의 SHA-256이 내용 변화를 대표한다(CRC32 충돌 수준).
struct PackageFingerprint {
    ContentHash digest{};

    friend constexpr bool operator==(const PackageFingerprint&,
                                     const PackageFingerprint&) noexcept = default;
};

} // namespace rocks
