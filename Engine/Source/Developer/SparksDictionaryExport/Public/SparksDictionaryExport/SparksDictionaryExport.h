#pragma once

#include <AssetRuntime/CookedManifest.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

// Sparks 리터럴 사전(`*.sparkdict.json`) 내보내기다(Docs/Design/ScriptRuntime/24-EI5h.ko.md 28.2절
// h-D1·28.6절 h2-D3, 25-EI4-Plan.ko.md 29.34절 c5-D5). 컴파일러·언어 서버가 `Tag`·`Action`·`CVar`·
// `Asset` 리터럴을 대조하는 파일을 살아 있는 엔진 사전(태그 사전·입력 액션 이름 사전·설정 문맥)과
// 쿠킹 매니페스트에서 쓴다.
//
// 언제 쓰나: Rocks Strata가 에디터 시작·사전 원천이 바뀔 때, Sandbox가
// `--export-sparks-dictionary <path>`로 부른다.
//
// 사용 예:
//   SparksDictionarySources sources;
//   sources.tags = &engine.Tags();
//   sources.actions = &instance.ActionNames();
//   sources.settings = &settings;
//   auto written = ExportSparksDictionary(platform::PhysicalFileSystem(), allocator,
//                                         "Intermediate/Sparks", "Engine.sparkdict.json", sources);
//
// 스레드: settings가 있으면 그 문맥의 소유 스레드에서 부른다(ConfigContext::ForEachVariable).

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

namespace rocks::tags {
class TagDictionary;
} // namespace rocks::tags

namespace rocks::input {
class ActionNameDictionary;
} // namespace rocks::input

namespace rocks::sparks {

// Sparks에 노출된 에셋 타입 하나다(binding schema `*.sparkbind.json`의 `kind: "asset"` 타입 — id는
// 엔진 TypeId, name은 schema 이름). 엔진 TypeRegistry는 ScriptType 지정을 모르므로(MetaCompiler만
// 안다) 부르는 쪽이 schema에서 모아 넘긴다. name은 쓰는 동안 살아 있어야 한다.
struct SparksDictionaryAssetType {
    TypeId id{};
    StringView name;
};

// 에셋 원천이다(29.34절 c5-D5). manifest가 null이면 `assets` 절을 쓰지 않는다. 대표 타입이 types에
// 없는 에셋(노출되지 않은 타입)과 경로 힌트가 빈 에셋은 뺀다.
// 사용 예:
//   const SparksDictionaryAssetType types[] = {{prefabTypeId, "PrefabAsset"}};
//   sources.assets.manifest = &manifest;
//   sources.assets.types = types;
struct SparksDictionaryAssets {
    const CookedManifest* manifest = nullptr;
    Span<const SparksDictionaryAssetType> types;
};

// 사전 원천이다(빌림 — 쓰는 동안 살아 있어야 한다). 없는(nullptr) 원천은 그 절을 쓰지 않는다
// (컴파일러는 그 종류를 대조하지 않는다 — h-D1).
struct SparksDictionarySources {
    const tags::TagDictionary* tags = nullptr;
    const input::ActionNameDictionary* actions = nullptr;
    const config::ConfigContext* settings = nullptr;
    SparksDictionaryAssets assets;
};

// 사전 파일 글자를 out에 붙인다(Canonical JSON — 절 순서 format·tags·actions·cvars·assets, 이름은
// byte 순, 태그는 자동 부모 포함 전체, redirect는 옛 이름 byte 순·최종 대상 이름, CVar 타입은
// Sparks 타입 이름 — Name 변수는 뺀다, 에셋은 경로 byte 순의 경로·대표 타입 schema 이름). 같은
// 원천이면 같은 byte다. 오류: settings의 WrongThread 등 ForEachVariable 오류, 할당 실패.
ROCKS_SPARKSDICTIONARYEXPORT_API Result<void>
WriteSparksDictionary(const SparksDictionarySources& sources, StringBuilderBase& out) noexcept;

// 내보내기 결과다. written이 false면 파일이 이미 같은 byte라 다시 쓰지 않았다(빌드 캐시가 바뀌지
// 않게). notDurable은 WriteFileAtomically와 같다.
struct SparksDictionaryExportOutcome {
    bool written = false;
    bool notDurable = false;
};

// directory/fileName에 사전을 원자 교체로 쓴다(폴더가 없으면 만든다). 오류: WriteSparksDictionary의
// 오류, 파일 IO 오류(WriteFileAtomically), 할당 실패.
ROCKS_SPARKSDICTIONARYEXPORT_API Result<SparksDictionaryExportOutcome>
ExportSparksDictionary(platform::FileSystem& files, Allocator& allocator, StringView directory,
                       StringView fileName, const SparksDictionarySources& sources) noexcept;

} // namespace rocks::sparks
