#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/PackageAssetRemap.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Build/EngineVersion.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/File.h>

namespace rocks {

// 패키지 byte를 받는 출력이다. writer는 섹션을 물리 순서대로 Append하고 마지막에 헤더를 offset 0에
// WriteAt으로 쓴다(AS 5.5절 3단계 — 헤더 자리는 처음에 0으로 채운다). 파일 출력(에디터 저장 — A2)과
// 메모리 출력(쿠킹·시험)이 같은 writer를 쓴다.
class PackageSink {
public:
    // bytes를 끝에 붙인다.
    virtual Result<void> Append(Span<const uint8> bytes) noexcept = 0;
    // 이미 쓴 범위 [offset, offset + bytes.Size())를 덮어쓴다(헤더 patch).
    virtual Result<void> WriteAt(uint64 offset, Span<const uint8> bytes) noexcept = 0;

protected:
    ~PackageSink() = default;
};

// 메모리 출력이다. 쓴 byte는 Bytes()·Take()로 얻는다.
//
// 사용 예:
//   MemoryPackageSink sink(allocator);
//   auto written = WritePackage(allocator, registry, access, package, options, sink);
//   Array<uint8> bytes = sink.Take();
class ROCKS_ASSETRUNTIME_API MemoryPackageSink final : public PackageSink {
public:
    explicit MemoryPackageSink(Allocator& allocator) noexcept : bytes_(allocator) {
    }

    Result<void> Append(Span<const uint8> bytes) noexcept override;
    Result<void> WriteAt(uint64 offset, Span<const uint8> bytes) noexcept override;

    Span<const uint8> Bytes() const noexcept {
        return bytes_.View();
    }

    Array<uint8> Take() noexcept {
        return Move(bytes_);
    }

private:
    Array<uint8> bytes_;
};

// 파일 출력이다(에디터 저장의 임시 파일 — AS 5.5절 2–4, 7.1절 15). Append는 이어 쓰고, WriteAt은
// 그 offset으로 옮겨 쓴 뒤 끝으로 돌아간다. 파일은 쓰기로 연 빈 파일이어야 한다(CreateNew). Flush·
// Close는 호출자가 한다.
//
// 오류: 파일 쓰기·이동 오류는 FileErrorCode 대응, 쓴 끝보다 먼 WriteAt은 InvalidArgument.
//
// 사용 예:
//   platform::File file;
//   if (!file.Open(files, temp, tempBytes, platform::FileOpenMode::CreateNew)) { ... }
//   FilePackageSink sink(file);
//   auto written = WritePackage(allocator, registry, access, package, options, sink);
class ROCKS_ASSETRUNTIME_API FilePackageSink final : public PackageSink {
public:
    explicit FilePackageSink(platform::File& file) noexcept : file_(file) {
    }

    Result<void> Append(Span<const uint8> bytes) noexcept override;
    Result<void> WriteAt(uint64 offset, Span<const uint8> bytes) noexcept override;

    // 지금까지 쓴 byte 수다.
    uint64 Written() const noexcept {
        return written_;
    }

private:
    platform::File& file_;
    uint64 written_ = 0;
};

// 이전 패키지 파일 entry의 저장 byte다(PackageBulkSource::ReadStoredBulk — 다시 압축하지 않고
// 복사한다, Docs/Design/AssetSystem 12.12절 저장 byte 재사용).
struct PackageStoredBulk {
    BulkCodec codec = BulkCodec::None;
    uint32 crc32 = 0;
    uint64 rawBytes = 0;
    ContentHash hash{};
    Span<const uint8> stored{};
};

// bulk entry를 둘 곳이다(AS 20.1 1·21.1 1 — 쿠킹 패키지만 Sidecar·Optional을 고를 수 있다).
enum class PackageBulkPlacement : uint8 {
    // 패키지 Bulk 섹션(지금까지의 배치).
    Package,
    // 패키지 옆 sidecar 파일(스트리밍 bulk — 런타임 Prepare가 읽지 않고 범위 읽기로 읽는다).
    Sidecar,
    // 패키지 옆 선택 sidecar 파일(따로 설치하는 선택 payload — 없어도 패키지는 정상, AS 21.1 1).
    Optional
};

// writer가 bulk entry의 raw byte를 얻는 곳이다(AS 5.5절 — 객체가 메모리에 가진 raw 데이터이거나
// 이전 패키지 파일의 entry). ref는 저장 전(옛) 값이다. 반환 span은 다음 호출이나 writer 반환까지
// 유효해야 한다. writer가 크기·SHA-256을 ref와 대조한다(다르면 저장이 CorruptPackage로 실패 —
// 손상이 새 CRC로 세탁되지 않게).
class PackageBulkSource {
public:
    virtual Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept = 0;

    // ReadBulk와 같지만 원본이 그 byte를 메모리에 남기지 않아도 된다(7.1절 28 — 큰 bulk를 하나씩
    // 다루는 writer·쿠킹 처리기용). 원본은 필요하면 scratch에 풀어 그 범위를 준다. 반환 span은
    // 원본의 다음 호출이나 scratch를 바꿀 때까지 유효하다. 기본은 ReadBulk다. 다른 원본을 감싸는
    // 원본은 뒤로 넘겨야 한다(넘기지 않으면 뒤의 원본이 모두 메모리에 남긴다). 오류는 ReadBulk와
    // 같다.
    //
    // 사용 예:
    //   Array<uint8> scratch(allocator);
    //   for (const BulkDataRef& ref : refs) {
    //       auto bytes = source.ReadTransientBulk(ref, scratch);   // 한 번에 하나만 메모리에 있다
    //       ...
    //   }
    virtual Result<Span<const uint8>> ReadTransientBulk(const BulkDataRef& ref,
                                                        Array<uint8>& scratch) noexcept {
        (void)scratch;
        return ReadBulk(ref);
    }

    // ref가 이전 패키지 파일의 entry면 그 저장 byte와 표 값을 준다(12.12절). writer는 codec이 쓰기
    // codec과 같고 rawBytes·hash이 ref와 같으면 crc32를 확인하고(다르면 CorruptPackage — 원래
    // CRC를 옮기므로 손상이 세탁되지 않는다) 그대로 복사한다. 그 밖(codec이 다르거나 이 함수가
    // 실패하면)은 ReadBulk로 raw를 얻어 부호화한다. 반환 span의 수명은 ReadBulk와 같다. 기본은
    // NotFound(메모리 raw만 있는 저장소). 오류: 파일 entry가 아님 NotFound, 읽기 오류.
    virtual Result<PackageStoredBulk> ReadStoredBulk(const BulkDataRef& ref) noexcept {
        (void)ref;
        return Result<PackageStoredBulk>::Failure(ErrorCode::NotFound);
    }

    // ref(저장 전 값)를 둘 곳이다(AS 20.1 6 — 기본 패키지 안). Sidecar·Optional은 쿠킹 쓰기에 그
    // 출력(sidecar·optionalSidecar)이 있을 때만 받는다(아니면 저장이 InvalidArgument — 대체는
    // 쿠킹이 한다, AS 21.1 6).
    virtual PackageBulkPlacement Placement(const BulkDataRef& ref) const noexcept {
        (void)ref;
        return PackageBulkPlacement::Package;
    }

protected:
    ~PackageBulkSource() = default;
};

// 저장 전 bulkId → 저장된 bulkId 재매핑 항목이다(새 id 순). 저장 뒤 호출자가 메모리의 BulkDataRef를
// 이 표로 바꾼다(AS 5.5절 7단계 — A2).
struct BulkRemapEntry {
    uint32 oldId = 0;
    uint32 newId = 0;
};

// 패키지 쓰기 옵션이다.
// 저장 그래프의 Soft 참조 값 검사다(Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md
// 4.3절 — 에디터 저장·쿠커가 색인으로 World 객체를 가리키는 값을 거부한다). writer가 저장하는 Soft
// 참조 값마다(자기 패키지 값 포함, 복제 치환 전) 부른다.
class PackageSoftReferenceCheck {
public:
    // info를 본다. 거부하면 code에 진단 코드를 두고 오류를 돌려준다 — 저장이 그 진단(related =
    // info.asset)과 오류로 실패한다.
    virtual Result<void> Check(const SoftReferenceInfo& info,
                               AssetDiagnosticCode& code) noexcept = 0;

protected:
    ~PackageSoftReferenceCheck() = default;
};

// 복제 쓰기가 bulk 값을 바꿔 쓰는 표다(LevelPackage 4.2절 — 복제 hook의 대체 byte). writer는 저장
// 그래프의 BulkDataRef마다 Find를 부르고, 대체 ref가 있으면 원본 대신 그 ref(새 크기·해시)를 쓴다 —
// byte는 bulkSource가 그 ref로 줘야 한다.
class PackageBulkReplacement {
public:
    // original의 대체 ref다(없으면 null). 반환 포인터는 쓰기 동안 유효해야 한다.
    virtual const BulkDataRef* Find(const BulkDataRef& original) const noexcept = 0;

protected:
    ~PackageBulkReplacement() = default;
};

struct PackageWriteOptions {
    PackageKind kind = PackageKind::Cooked;
    // 0이면 종류의 기본값(에디터 64, 쿠킹 4096)이다. 2의 거듭제곱 8–65536이 아니면
    // InvalidArgument다.
    uint32 bulkAlignment = 0;
    BulkCodec bulkCodec = BulkCodec::None;
    // 에디터 패키지 Summary의 savedBy다(compatibleWith는 CompatibleBaseline). 호출자는
    // build::CurrentEngineVersion()을, 시험은 고정 값을 넘긴다(AS 5.3절 엔진 버전 축). 쿠킹
    // 패키지는 기록하지 않는다. 에디터 패키지에서 빈 값이면 InvalidArgument다.
    EngineVersion engineVersion{};
    // 쿠킹 패키지 Summary 값이다(프로파일 id 1–4096 byte, 프로파일 출력 설정 SHA-256, 쿠커 버전).
    // 저장하는 플랫폼별 값(PerPlatformFloat 등)은 이 프로파일의 값으로 쓴다(PerPlatformResolver).
    StringView profileId{};
    ContentHash profileSettings{};
    uint32 cookerVersion = 0;
    // 커스텀 버전 표다(id 오름차순·중복 없음이 아니면 InvalidArgument).
    Span<const PackageCustomVersion> customVersions{};
    // 저장 결과로 만들 수 없는 Dependencies(Build·ImportOwner — 에디터 패키지만)다. 다른 종류나
    // 쿠킹 패키지에서 주면 InvalidArgument다.
    Span<const PackageDependencyEntry> extraDependencies{};
    // 저장한 값에 나타나지 않는 Hard 의존이다(쿠킹 패키지만 — 에셋이 고른 Sparks 클래스가 함수에서
    // 쓰는 에셋, Docs/Design/ScriptRuntime/54-EI11.ko.md 54.8절). 로더가 이 에셋을 값이 가리키는
    // Hard와 같게 먼저 올리고 함께 쥔다. AssetId 오름차순·중복 없음이고 kind는 Hard, expectedType은
    // 대상 대표 에셋의 타입이다. 값이 이미 Hard로 가리키는 에셋은 합친다. 에디터 패키지에서 주거나
    // 규칙을 어기거나 자기 id면 InvalidArgument다. 쓰는 동안 살아 있어야 한다.
    //
    // 사용 예:
    //   const PackageDependencyEntry resident[] = {{sound, PackageDependencyKind::Hard,
    //   soundType}}; options.residentDependencies = resident;
    Span<const PackageDependencyEntry> residentDependencies{};
    // 에디터 패키지의 ImportRecord·Tags Record byte다(비면 섹션 생략). 쿠킹 패키지에서 주면
    // InvalidArgument다.
    Span<const uint8> importRecord{};
    Span<const uint8> tags{};
    // bulk raw byte를 얻는 곳이다. 저장 그래프에 빈 값이 아닌 BulkDataRef가 있는데 null이면
    // InvalidArgument다.
    PackageBulkSource* bulkSource = nullptr;
    // 복제 쓰기의 bulk 대체 테이블이다(duplicateId가 있거나 reissueTextIds가 비지 않을 때만 —
    // 아니면 InvalidArgument, 위 PackageBulkReplacement. 제자리 문구 재발급은 값 그래프 본문을 type
    // hook이 바꾼 byte로 쓴다 — Docs/Design/Localization 7.3절 LZ5c3e2b1c).
    const PackageBulkReplacement* bulkReplacement = nullptr;
    // Soft 참조 값 검사다(null이면 하지 않는다 — 위 PackageSoftReferenceCheck).
    PackageSoftReferenceCheck* softReferenceCheck = nullptr;
    // sidecar 파일 출력이다(AS 20.1 3 — 쿠킹 패키지만). bulkSource가 Sidecar를 고른 bulk가 있을
    // 때만 쓴다(없으면 아무것도 쓰지 않는다). Sidecar bulk가 있는데 null이거나 에디터 패키지면
    // InvalidArgument다. 빈 출력이어야 한다(머리부터 쓴다).
    PackageSink* sidecar = nullptr;
    // 선택 sidecar 파일 출력이다(AS 21.1 2 — 쿠킹 패키지만, Optional을 고른 bulk가 있을 때만 쓴다).
    // 규칙은 sidecar와 같다.
    PackageSink* optionalSidecar = nullptr;
    // 복제다(AssetSystem 7.1절 17 A2e3b — 에디터 패키지만, null이면 복제가 아니다). 주면 헤더
    // id가 이것이고, DuplicateTransient·NonTryoutDuplicateTransient 필드를 쓰지 않으며(로드가
    // 클래스 기본값 — UE DuplicateObject), 패키지의 지금 id를 가리키는 Soft 참조 값을 이 id로
    // 바꾼다(자기 의존 제외도 이 id로 한다). 에셋 문구(Text Localized) 값은 새 id를 받는다(한 쓰기
    // 안에서 같은 옛 id는 같은 새 id, 원문·sourceRevision 그대로 — Docs/Design/Localization 6.4절
    // "LZ5c2 구현 규칙", 발급 실패는 그 오류). 쿠킹 패키지에서 주거나 지금 id와 같으면
    // InvalidArgument다.
    AssetId duplicateId{};
    // 복제 쓰기의 참조 바꾸기 표다(AssetSystem 7.1절 26 A2k — 함께 복사한 에셋을 가리키는 참조를
    // 사본으로). ObjectImports의 패키지 id(Hard·EditorOnly 외부 참조와 그 Outer 사슬)와 Soft 값의
    // id가 from이면 to로 쓰고 그 Dependencies(Hard·Soft·EditorOnly)도 바꾼 id로 만든다(import
    // 차례도 바꾼 id로 정렬한다). 객체 경로는 그대로다. 일반 AssetId 필드, 그것을 따르는 Build
    // 의존(extraDependencies), 값 그래프 본문 bulk 안의 Soft 값은 바꾸지 않는다. 바꾼 id의
    // 패키지가 아직 없어도 쓴다. duplicateId와 함께만 주고, from 오름차순(GuidLess)·중복 없음·null
    // 없음·from != to, to끼리 겹치지 않고 어느 from도 아니어야 한다. 패키지 지금 id 항목은 to가
    // duplicateId여야 하고(함께 복사하는 사본들이 표 하나를 같이 쓴다 — 자기 참조는 duplicateId가
    // 바꾼다), 다른 항목의 to는 duplicateId도 지금 id도 아니어야 한다. 어기면 InvalidArgument다.
    // to가 이 패키지가 바꾸지 않고 import하는 다른 패키지의 id와 같으면(두 패키지가 한 id가 됨)
    // InvalidArgument다. Soft 값끼리의 겹침은 보지 않는다(to는 새 id여야 한다 — 부르는 쪽 계약).
    //
    // 사용 예:
    //   const PackageAssetRemap remap[] = {{texture, textureCopy}};   // from 정렬
    //   options.duplicateId = materialCopy;
    //   options.referenceRemap = remap;
    Span<const PackageAssetRemap> referenceRemap{};
    // 제자리 재발급할 에셋 문구 id 목록이다(Docs/Design/Localization 7.3절 "LZ5c3e2b1 구현 규칙" —
    // text-fix-ids `--apply`). 비면 바꾸지 않는다. 주면 그 목록에 든 에셋 문구(Text Localized)
    // id만 DeriveDuplicatedTextId(패키지 지금 id, 옛 id)로 쓰고 나머지는 그대로다(AssetId·원문·
    // DuplicateTransient 필드도 그대로 — 복제가 아니다). 복제 쓰기는 모든 id를 사본 id로 바꾸므로
    // 이 목록과 함께 줄 수 없다. 에디터 패키지에서만, GuidLess 엄격 오름차순·null 없음으로
    // 준다(IsChosenTextIdList). 어기면 InvalidArgument다. 쓰는 동안 살아 있어야 한다.
    //
    // 사용 예:
    //   const Guid chosen[] = {sharedId};   // GuidLess 정렬
    //   options.reissueTextIds = chosen;
    Span<const Guid> reissueTextIds{};
    // 에디터 패키지의 override 집합 조회다(Docs/Design/RuntimeClassMetadata.ko.md 'A5b' — 기준과
    // 같아도 집합 단위 값은 쓴다, null이면 집합 없음). 패키지는 늘 차이 형식이다: 에디터는 Editor,
    // 쿠킹은 Cooked 기준 레코드와 같은 값을 쓰지 않는다. 쿠킹 패키지는 집합을 쓰지 않는다(무시한다
    // — 런타임은 같은 빌드 레코드로 읽는다).
    const GraphOverrides* overrides = nullptr;
    // 쿠킹 패키지에 싣지 않을 이 패키지 객체다(Docs/Design/AssetSystem/10-Cooker/
    // 10.6-ExcludedObjects.ko.md — UE NeedsLoadForTargetPlatform). 그 객체와 부분 트리를 export에서
    // 빼고(저장 불가 객체와 같은 자리), 남은 객체의 강한 참조가 그 부분 트리를 가리키면 null로
    // 쓴다(실패가 아니다 — 수는 PackageWriteResult::excludedReferences). weak 참조는 지금처럼
    // null이다. Required 위치면 Required 규칙으로 거부된다(InvalidArgument). 쿠킹 쓰기만 받는다.
    // 에디터 쓰기에서 비지 않았거나, 대표 에셋·패키지 자신·패키지 밖·죽은 handle이 있으면
    // InvalidArgument다. 클래스가 선언한 subobject만 넣어도 그렇다(빼도 읽을 때 소유 객체가 다시
    // 만든다 — 소유 객체를 뺀다). 같은 handle의 중복, 다른 handle의 부분 트리에 든 handle(소유
    // 객체와 함께 넣은 선언 subobject도 든다), 이미 저장 불가로 빠지는 객체는 받는다. 비면 지금과
    // 같은 byte다. 쓰는 동안 살아 있어야 한다.
    //
    // 사용 예(쿠킹 처리기 — 끈 렌더러를 뺀다):
    //   const ObjectHandle excluded[] = {renderer};
    //   options.excludedObjects = excluded;
    Span<const ObjectHandle> excludedObjects{};
};

// 쓰기 결과다.
struct PackageWriteResult {
    explicit PackageWriteResult(Allocator& allocator) noexcept : bulkRemap(allocator) {
    }

    // 쓴 파일 크기다.
    uint64 fileBytes = 0;
    // 헤더 + 섹션 표의 SHA-256이다(PackageContents::fingerprint와 같다).
    PackageFingerprint fingerprint{};
    // bulk 재매핑 표다(새 id 순).
    Array<BulkRemapEntry> bulkRemap;
    // 쓴 sidecar 파일의 크기·SHA-256이다(Sidecar bulk가 없으면 0 — 매니페스트 sidecar 칸).
    uint64 sidecarBytes = 0;
    ContentHash sidecarHash{};
    // 쓴 선택 sidecar 파일의 크기·SHA-256이다(Optional bulk가 없으면 0 — AS 21.1 4).
    uint64 optionalSidecarBytes = 0;
    ContentHash optionalSidecarHash{};
    // 제자리 재발급 쓰기(PackageWriteOptions::reissueTextIds)가 리플렉션 그래프의 에셋 문구 id를
    // 하나라도 바꿨는지다(값 그래프 본문 bulk 안 문구는 세지 않는다 — type hook이 바꾼다).
    // 다른 쓰기는 false다.
    bool reissuedTexts = false;
    // excludedObjects의 부분 트리를 가리켜 null로 쓴 강한 참조 위치 수다(포화 — 같은 대상의
    // 출현마다 센다, weak는 세지 않는다). 처리기는 0이 아니면 Warning을 남긴다(빈 칸을 처리기가
    // 직접 줄이지 못한 참조다 — AssetSystem 10.6.2절).
    uint32 excludedReferences = 0;
};

// package(패키지 정책 Registry의 Package)와 소속 객체를 패키지 포맷 v1로 sink에
// 쓴다(AS 5.1·5.2·5.5절 3단계). 같은 Registry 상태와 옵션이면 같은 byte다(결정적).
//
// 처리:
// 1. export 집합: CollectInners(DepthFirst)에서 저장 불가 객체(IsUnsaveableType)와 그 부분 트리를
// 뺀다.
//    export 1은 대표 에셋(Asset 파생, 빈 이름)이어야 한다.
// 2. Objects: SaveObjectGraphSet(Admit — 다른 패키지 객체는 import, weak 밖 대상은 null, 저장 불가
//    Exclude, Required 거부, 쿠킹은 EditorOnly 필드 제외). BulkDataRef는 1부터 다시 번호를 매긴다.
// 3. ObjectImports: 외부 참조 대상과 그 Outer 사슬(대표 에셋 아래)을 (assetId, 객체 경로) 순으로.
// 4. Dependencies: 외부 참조(Hard·EditorOnly)와 Soft 참조(Soft·EditorOnly), extraDependencies.
// 5. Summary·Bulk(+BulkIndex)·섹션 표·헤더.
//
// 오류: 에디터 데이터 없는 빌드(ROCKS_WITH_EDITOR_DATA=0)의 에디터 패키지 Unsupported(컴파일에서
// 빠진 EditorOnly 값을 잃는다 — Docs/Design/BuildTargets 3.4절 BD26, 에셋 도구는 WithEditorData
// Program이다), 인자·옵션 위반 InvalidArgument, 대표 에셋 없음 InvalidArgument, 패키지에 속하지
// 않은 객체 참조는 UnpackagedReference / InvalidArgument, bulk source의 byte가 ref와 다르면
// CorruptPackage / InvalidArgument, 그래프 저장의 오류(Required·외부 참조 거부 InvalidArgument,
// 한도 CapacityExceeded, 접근 WrongThread·WrongContext, 회수된 대상 StaleHandle·Destroyed)와 sink
// 오류는 그대로다. 실패하면 sink에 쓴 byte는 정의되지 않는다(호출자가 버린다 — 파일 저장은 임시
// 파일).
//
// 스레드: Registry 소유 스레드 전용이다(그래프 저장이 encode 고정을 쥔다).
ROCKS_ASSETRUNTIME_API Result<PackageWriteResult>
WritePackage(Allocator& allocator, ObjectRegistry& registry, const ObjectAccessContext& access,
             ObjectHandle package, const PackageWriteOptions& options, PackageSink& sink,
             AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
