#pragma once

#include "AssetImportOptionsValue.h"
#include "AssetImportServiceContext.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>

namespace rocks {

// 묶음 구성원 하나의 실행 상태다(7.1절 19 A2f3d — 단일 Import·Reimport는 구성원 하나짜리 묶음):
// 판정(PrepareImport·PrepareReimport)이 경로·임포터·원본·기존 출력을 채우고, 주 출력 단계가 새
// 주 출력을 만들고, StageImport가 원본을 읽어 임포터를 부르고 결과·기록 입력을 만들며, 저장
// 단계가 무리별로 저장한다. 문맥이 이 상태의 칸을 가리키므로 옮기지 않는다(UniquePtr로 둔다).
struct AssetService::ImportRun {
    // 기존 출력 하나(주 출력은 빈 key)다: 재임포트의 기록·고아 출력, 또는 주 출력 단계가 미리
    // 만든 새 주 출력(created).
    struct Existing {
        explicit Existing(Allocator& allocator) noexcept : key(allocator), path(allocator) {
        }

        Existing(Existing&&) noexcept = default;
        Existing& operator=(Existing&&) noexcept = default;

        String key;
        String path;
        AssetId id{};
        TypeId type{};
        ObjectHandle asset{};
        bool created = false;
    };

    ImportRun(Allocator& allocator, const ProjectLayout& layout) noexcept
        : roots(allocator, layout), ordered(allocator), numbers(allocator), resolved(allocator),
          inspection(allocator), recorded(allocator), existing(allocator), read(allocator),
          contextSources(allocator), options(allocator), optionsRecord(allocator),
          pending(allocator), lostOutputs(allocator), keptSources(allocator),
          recordSources(allocator), recordOutputs(allocator), recordTags(allocator),
          ownedRecord(allocator) {
    }

    ImportRun(const ImportRun&) = delete;
    ImportRun& operator=(const ImportRun&) = delete;

    // 입력(호출자 소유).
    const AssetImportGroupMember* member = nullptr;
    AssetImportResult* result = nullptr;
    // 판정이 채운다.
    Optional<LogicalPath> path;
    AssetId mainId{};
    AssetImporter* importer = nullptr;
    AssetSourceRoots roots;
    const AssetAliasTable* aliases = nullptr;
    // 원본(판정 순서 — 고정 역할 → 접두 역할)과 그 경로 문자열(재임포트가 기록에서 푼 것).
    Array<AssetImportSourceInput> ordered;
    // ordered와 짝인 파일 번호다(미리 보지 않는 임포터면 비었다).
    Array<int32> numbers;
    Array<String> resolved;
    // 미리 본 주 원본과 임포터의 답이다(InspectSources — ordered가 답의 역할 문자열을 가리킨다).
    // StageImport가 읽은 byte를 가져간다(하나씩 읽는 임포터가 미리 봤으면 비었다).
    Optional<asset_database_detail::LoadedSource> inspected;
    AssetImportInspection inspection;
    // 재임포트의 옛 소유 기록(옵션·태그를 임포터 실행이 끝날 때까지 가리킨다).
    ImportRecord recorded;
    Span<const uint8> recordedOptions{};
    Span<const ImportTag> previousTags{};
    Array<Existing> existing;
    // StageImport가 채운다.
    Array<asset_database_detail::LoadedSource> read;
    Array<AssetImportSource> contextSources;
    asset_database_detail::OptionsValue options;
    Array<uint8> optionsRecord;
    // 이번 구성원의 경고(절대 경로·임포터 경고·고아 출력 — 성공할 때만 넘긴다).
    Array<EditorWarning> pending;
    // 재임포트의 기록 출력 가운데 파일을 잃은 것과, 그것을 가리킬 수 있는 출력의 짝이다. 이 참조가
    // 끊긴 것은 막지 않는다. 임포트가 출력을 다시 만들고 참조를 다시 쓰기 때문이다(Docs/Design/Font
    // 16.8절). 다시 쓰지 않은 것은 저장이 막는다.
    Array<EditorApprovedDrop> lostOutputs;
    UniquePtr<asset_database_detail::ImportContext> context;
    // 열린 채 재임포트의 쓰기 문이다(RunImportGroup이 소유한다 — 없으면 보통 임포트).
    asset_database_detail::OpenWriteGate* gate = nullptr;
    // 문서가 여전히 가리키지만 지금 파일이 없는, 없어도 되는 기록 원본이다(recorded를 가리킨다).
    // 하나라도 있으면 이번에 만들지 않은 기록 출력도 기록에 남긴다.
    Array<const ImportSource*> keptSources;
    Array<ImportSourceInput> recordSources;
    Array<ImportOutputInput> recordOutputs;
    Array<ImportTagInput> recordTags;
    // 주 출력의 소유 기록 byte다(저장 전에 만든다 — 저장 사이에 할당이 실패하지 않게).
    Array<uint8> ownedRecord;
    // 주 출력까지 저장했는지다(기존 파일 교체 뒤의 실패에서 결과를 남긴다).
    bool mainSaved = false;
};

} // namespace rocks
