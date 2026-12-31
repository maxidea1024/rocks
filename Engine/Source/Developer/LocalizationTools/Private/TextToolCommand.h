#pragma once

#include "CodeFormatMatch.h"

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureTag.h>
#include <LocalizationTools/MetadataTextGather.h>
#include <LocalizationTools/TextSync.h>
#include <LocalizationTools/TextSyncAssetSource.h>
#include <Platform/File.h>
#include <TextCatalog/CatalogFiles.h>

// text-* 명령이 함께 쓰는 부분이다(Docs/Design/Localization 7.7절 "LZ3i 구현 규칙" — 도구 명령
// 공통, 7.3절 "루트와 모듈 찾기"). 인자 `--root`·`--project`, 저장소·프로젝트의 루트와 모듈 찾기,
// lexer로 코드 문구 모으기, 진단·실패 줄 출력, 언어 폴더 목록을 한 곳에서 한다. 명령마다 자기
// 인자를 읽고 이 객체를 쓴다. 모듈 안에서만 쓴다(내보내지 않는다).
namespace rocks {

struct CodeTextValues;

namespace sparks {
class DiagnosticList;
class SourceSet;
} // namespace sparks

// 종료 코드다(모든 text-* 명령이 같다).
inline constexpr int32 TextToolExitSuccess = 0;
inline constexpr int32 TextToolExitFailed = 1;
inline constexpr int32 TextToolExitUsage = 2;

// 모은 `Invariant` 자리 하나다(text-check `--invariants`).
struct TextToolInvariant {
    TextToolInvariant() noexcept;

    String file;
    uint32 line = 0;
    uint32 column = 0;
    String source;
};

// 모은 에셋의 코드 문구(CodeLiteral) 자리 하나다(text-check CodeLiteral 키 검사 — 7.3절 "LZ5c3e1
// 구현 규칙"). asset은 `<논리 경로> <AssetId>`, field는 에셋 안 자리, file은 패키지 파일(진단
// 위치)이고 engine은 엔진 쪽(`/Engine`·엔진 플러그인) 에셋인지다.
struct TextAssetCodeUse {
    TextAssetCodeUse() noexcept;

    String key;
    String asset;
    String field;
    String file;
    bool engine = false;
};

// 에셋 모으기의 수다(모든 마운트의 합): 열거한 에셋, 모은 에셋 문구(같은 에셋 같은 원문의 여러
// 자리는 따로 센다), 모으지 못한 에셋.
struct TextAssetCounts {
    usize assets = 0;
    usize texts = 0;
    usize failures = 0;
};

class TextToolCommand {
public:
    // name은 명령 이름(출력 줄 헤더 — "text-sync"), usage는 사용법 줄(끝에 줄바꿈)이다. 둘 다
    // 정적 문자열이다.
    TextToolCommand(StringView name, StringView usage, CommandletOutput& output) noexcept;
    // files로 읽고 쓴다(시험이 파일 시스템을 바꿔 끼운다). files는 이 객체보다 오래 산다.
    TextToolCommand(StringView name, StringView usage, CommandletOutput& output,
                    platform::FileSystem& files) noexcept;
    TextToolCommand(const TextToolCommand&) = delete;
    TextToolCommand& operator=(const TextToolCommand&) = delete;

    template <typename... Args>
    Result<void> Print(CommandletStream stream, StringView format, const Args&... args) noexcept {
        StringBuilder<LineBytes> line(allocator_);
        if (auto formatted = line.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        return output_.write(output_.context, stream, line.View());
    }

    // 마지막 줄을 쓰고 종료 코드 TextToolExitFailed를 돌려준다.
    template <typename... Args>
    Result<int32> Finish(CommandletStream stream, StringView format, const Args&... args) noexcept {
        if (auto printed = Print(stream, format, args...); !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(TextToolExitFailed);
    }

    // IO·할당 실패를 `<명령>: failed (<오류>)[ at <경로>]`로 알리고 TextToolExitFailed를 돌려준다.
    Result<int32> Failed(ErrorCode error) noexcept;

    // IO 실패의 경로를 기억하고 그 실패를 돌려준다(Failed가 함께 알린다).
    Result<void> FailedAt(StringView path, ErrorCode error) noexcept;

    // `<명령>: <까닭>` 줄과 사용법을 표준 오류에 쓰고 TextToolExitUsage를 돌려준다.
    Result<int32> Usage(StringView reason) noexcept;

    // arg가 `--root=`·`--project=`이면 읽고 taken을 참으로 한다. 같은 인자 두 번·빈 값은
    // TextToolExitUsage(줄을 쓴 뒤), 그 밖은 TextToolExitSuccess다.
    Result<int32> TakeRootOption(StringView arg, bool& taken) noexcept;

    // 인자를 다 읽은 뒤 저장소 폴더를 정하고(`--root`가 없으면 엔진 폴더의 부모) `Engine` 폴더와
    // `--project` 폴더가 있는지 본다. 사용법 오류면 TextToolExitUsage다.
    Result<int32> ResolveRoots() noexcept;

    // 모든 루트의 코드 문구를 모은다(엔진, 엔진 플러그인, 프로젝트, 프로젝트 플러그인 순 — 그 뒤
    // 프로젝트의 Sparks 패키지, 7.3절 "LZ6 구현 규칙"). lexer 오류·깊이 초과·틀린 기술자·스크립트
    // 진단은 표준 오류에 쓰고 ScanErrors()로 센다. invariants면 `Invariant`
    // 자리도 모은다. 오류: IO 실패(FailedAt으로 경로를 기억한다)·할당 실패·출력 실패.
    Result<void> Collect(bool invariants) noexcept;

    // Collect 전에 부르면 걷는 모듈 폴더의 안정 ID 등록 파일(`<모듈>.rocksids.json`)도 읽어
    // 루트마다 메타데이터 모듈 목록(MetadataModules)을 만든다(7.3절 "LZ5a2d2a 구현 규칙" —
    // text-sync에 등록부 context가 있을 때). 귀속 파일 오류는 표준 오류에 쓰고 MetadataErrors()로
    // 센다.
    void IncludeMetadata() noexcept {
        collectMetadata_ = true;
    }

    // Collect 전에 부르면 `Format` 호출과 헤더의 상수도 읽는다(text-check 인자 대조 — 7.7절 (3a)).
    // 빌드 규칙(`.Build.cs`)은 읽지 않는다.
    void IncludeFormats() noexcept {
        collectFormats_ = true;
    }

    // Collect처럼 루트(엔진, 엔진 플러그인, 프로젝트, 프로젝트 플러그인 순)만 찾는다(코드는 읽지
    // 않는다 — 번역 파일만 다루는 text-accept·text-status). 오류: IO 실패(FailedAt)·할당 실패.
    Result<void> CollectRoots() noexcept;

    // `--root`·`--project` 대신 폴더를 직접 준다(asset-cook — 7.6절 "LZ5b2c 구현 규칙").
    // engineDirectory는 엔진 디렉터리(Config·Content·Plugins의 부모 — 이름이 `Engine`이 아니어도
    // 된다), projectDirectory는 프로젝트 디렉터리(비면 엔진만)다. 뒤에는 CollectRoots만 부른다
    // (저장소의 코드 폴더를 모른다 — Collect는 계약 위반, Fatal). 엔진 파일의 진단 경로는 엔진
    // 디렉터리의 부모 기준이다(`Engine/Content/…` — 프로젝트 파일과 구별된다). 오류: 빈
    // engineDirectory InvalidArgument, 할당 실패.
    Result<void> UseDirectories(StringView engineDirectory, StringView projectDirectory) noexcept;

    // ListCultures가 담은 pseudo 폴더와 태그가 아닌 폴더를 쿠킹하지 않는다고 하나씩 경고하고
    // warnings를 늘린다. 오류: 출력·할당 실패.
    Result<void> WarnUncookedFolders(const Array<String>& skipped,
                                     const Array<String>& pseudoFolders, usize& warnings) noexcept;

    // 진단 한 줄을 표준 오류에 쓴다(`<경로>:<행>:<열>: error|warning: <메시지>`, 행 0이면
    // `<경로>: …`). 경로는 Shown으로 줄인다.
    Result<void> PrintDiagnostic(bool error, StringView file, uint32 line, uint32 column,
                                 StringView message) noexcept;

    // 모든 루트의 Localization 폴더 바로 아래 언어 폴더(이름이 정규화한 언어 태그이고 원문 언어가
    // 아닌 것)의 합집합을 태그 순으로 out에 담는다. 이름이 정규화한 언어 태그가 아닌 폴더(`ko_KR`·
    // `KO`)는 out에 넣지 않고 그 경로를 skipped에 담는다(알리는 것은 부른 쪽 — text-sync 비교가
    // 이미 경고했을 수 있다). pseudo 언어 폴더(`en-XA`·`pseudo` — pseudo 글은 원문에서 만들고 실행
    // 중에 읽지 않는다, 8.5절)도 out에 넣지 않고 그 경로를 pseudoFolders에 담는다(알리는 것은 부른
    // 쪽). 오류: IO 실패(FailedAt)·할당 실패.
    Result<void> ListCultures(Array<CultureTag>& out, Array<String>& skipped,
                              Array<String>& pseudoFolders) noexcept;

    // `--culture`·`--cultures`(option)로 받은 culture가 번역 언어인지 본다. 원문 언어 en과 pseudo
    // 언어(`en-XA`·`pseudo` — 번역 파일이 없다)는 사용법 오류다. 틀리면 TextToolExitUsage(줄을 쓴
    // 뒤), 맞으면 TextToolExitSuccess다. 오류: 출력 실패.
    Result<int32> CheckTranslationCulture(StringView option, const CultureTag& culture) noexcept;

    // 언어 파일 진단이 이 명령에서 처음인지 보고, 처음이면 기억한다(참). 원문 언어 파일은 언어마다
    // 다시 읽으므로 그 진단은 언어마다 같다 — text-check·text-status가 한 번만
    // 낸다(수준·파일·행·열·메시지가 모두 같으면 같은 진단). 오류: 할당 실패.
    Result<bool> FirstDiagnostic(const TextCatalogDiagnostic& diagnostic) noexcept;

    // date가 비었으면 오늘(UTC) `YYYY-MM-DD`로 채우고, 달력 날짜인지 본다(`--date=` — text-sync·
    // text-export). 틀리면 TextToolExitUsage(줄을 쓴 뒤), 맞으면 TextToolExitSuccess다.
    Result<int32> ResolveDate(String& date) noexcept;

    // path(`<폴더>/<이름>` — `/`로 나눈다)를 bytes로 바꾼다(같은 폴더의 임시 파일을 거쳐 바꿔
    // 넣는다 — WriteFileAtomically). makeFolder면 없는 폴더를 먼저 만든다. 폴더 갱신을 확인하지
    // 못하면 경고 한 줄을 낸다. path에 `/`가 없으면 계약 위반(Fatal)이다. 오류: IO 실패(FailedAt)·
    // 할당 실패.
    Result<void> WriteFile(StringView path, StringView bytes, bool makeFolder) noexcept;

    // path가 폴더면 참이다(없거나 파일이면 거짓). 오류: IO 실패(FailedAt).
    Result<bool> FolderExists(StringView path) noexcept;

    // 저장소·프로젝트 폴더 가운데 path를 담는 가장 긴 폴더 기준의 상대 경로다(없으면 그대로).
    StringView Shown(StringView path) const noexcept;

    platform::FileSystem& Files() noexcept {
        return files_;
    }

    Allocator& TextMemory() noexcept {
        return allocator_;
    }

    Array<TextSyncRoot>& Roots() noexcept {
        return roots_;
    }

    // Roots()와 같은 순서의 플러그인 이름이다(엔진·프로젝트 루트는 빈 값).
    Span<const String> PluginNames() const noexcept {
        return pluginNames_.View();
    }

    // Roots()의 Localization 폴더다(InspectCultureFiles 등에 넘긴다).
    Result<void> LocalizationFolders(Array<StringView>& out) const noexcept;

    Span<const TextToolInvariant> Invariants() const noexcept {
        return invariants_.View();
    }

    // 호출이나 상수가 있는 파일이다(걷기 순서 — IncludeFormats 뒤 Collect).
    Span<const CodeFormatFile> Formats() const noexcept {
        return formats_.View();
    }

    usize Modules() const noexcept {
        return modules_;
    }

    usize Texts() const noexcept {
        return texts_;
    }

    usize ScanErrors() const noexcept {
        return scanErrors_;
    }

    // Roots()의 root번째 루트에서 귀속 파일이 있는 모듈들이다(걷기 순서 — IncludeMetadata 뒤
    // Collect). 전제: root < Roots().Size().
    Span<const MetadataGatherModule> MetadataModules(usize root) const noexcept {
        return metadataModules_[root].View();
    }

    // 걷기가 알린 귀속 파일 오류 수다(꼴 오류·크기 초과 — IncludeMetadata 뒤 Collect).
    usize MetadataErrors() const noexcept {
        return metadataErrors_;
    }

    // 엔진 루트(Roots()의 0번 — 저장소)와 프로젝트 루트(`--project`가 없으면 IndexNone)의 Roots()
    // 자리다(Collect·CollectRoots 뒤 — 7.3절 "LZ5c3d1 구현 규칙"의 마운트 루트).
    static constexpr usize EngineRoot = 0;

    usize ProjectRoot() const noexcept {
        return projectRoot_;
    }

    // Roots()의 root번째 루트의 마운트 이름이다(`/Engine`·`/Game`·`/<플러그인 이름>`). 전제:
    // root < Roots().Size(). 오류: 할당 실패.
    Result<void> MountName(usize root, String& out) const noexcept;

    // Roots()의 root번째 루트가 엔진 쪽(엔진·엔진 플러그인)인지다.
    bool IsEngineSide(usize root) const noexcept {
        return projectRoot_ == IndexNone || root < projectRoot_;
    }

    // Roots()의 root번째 루트의 Content 폴더(Localization 폴더의 부모) 절대 경로를 out에 둔다
    // (Collect·CollectRoots 뒤 — 상대 `--root`·`--project`는 현재 작업 폴더 기준). 전제:
    // root < Roots().Size(). 오류: 작업 폴더 읽기 실패(그 파일 오류), 경로 합치기
    // 오류(Path::MakeAbsolute — 드라이브 상대 경로 등 InvalidArgument), 할당 실패.
    Result<void> ContentFolder(usize root, String& out) const noexcept;

    // 에셋 문구를 모아 루트의 assetDomains에 넣는다(7.3절 "LZ5c3d1 구현 규칙"·"LZ5c3e1 구현
    // 규칙" — Collect 뒤): 루트 차례로 그 마운트(`/Engine`, 엔진 플러그인, `--project`면 `/Game`,
    // 프로젝트 플러그인)를 열거해 path byte 순으로 모으고, domain은 마운트 뒤 첫 구성
    // 요소(`_Root`)다. 공급이 열지 않은 플러그인 루트는 keepAssets로 표시하고, Content 폴더가
    // 있으면 표준 출력에 그 문구를 그대로 둔다고 알린다(Docs/Design/AssetSystem 4.8절 10). 모으지
    // 못한 에셋은 진단(`the texts of asset <path> could not be gathered (<오류>)[: <이유>]`) 뒤
    // counts.failures를 늘리고 계속한다. codeUses가 있으면 코드 문구 자리를 담는다(null이면
    // 버린다). 끝줄·실패 요약 줄은 부른 쪽이 낸다. 반환: TextToolExitSuccess, 또는
    // OutOfMemory·ListAssets 실패·경로 실패를 Failed로 알린 TextToolExitFailed. Result 실패는 공급
    // 계약 위반(InvalidArgument)과 출력 실패다.
    Result<int32> GatherAssets(TextSyncAssetSource& source, Array<TextAssetCodeUse>* codeUses,
                               TextAssetCounts& counts) noexcept;

    // 언어별 에셋 판을 본다(Docs/Design/Localization 6.5절 "LZ5d1 구현 규칙" — text-check
    // --assets, Collect 뒤): GatherAssets와 같은 마운트 차례로 열거해(열지 않는다) 판 경로 오류마다
    // 오류 진단을 내고 errors를 늘린 뒤, 표준 출력에 판 수 줄과 cultures 차례로 언어마다 있음 수
    // 줄·빠진 원본 줄을 낸다. 언어 고르기 실패는 그 언어 줄 대신 오류 줄이다(errors를 늘린다).
    // 반환: TextToolExitSuccess, 또는 할당·ListAssets·경로 실패를 Failed로 알린 TextToolExitFailed.
    // Result 실패는 공급 계약 위반(InvalidArgument — 논리 경로가 아닌 path, 비교 키가 같은 path 둘
    // 포함)과 출력 실패다.
    Result<int32> ReportLocalizedAssets(TextSyncAssetSource& source,
                                        Span<const CultureTag> cultures, usize& errors) noexcept;

    // 루트마다 귀속 파일의 모듈(MetadataModules)로 메타데이터 문구를 모아 metadataDomains에
    // 넣는다(7.3절 "LZ5a2d2a 구현 규칙" — 모으기, "LZ5c3e2a 구현 규칙" — text-sync·text-fix-ids
    // 공용, IncludeMetadata 뒤 Collect 다음). 모으지 못한 항목마다 귀속 파일 자리 진단을 쓴다.
    // errors는 걷기가 센 귀속 파일 오류(MetadataErrors)와 모으지 못한 항목의 합, texts는 모은 문구
    // 수다. 끝줄은 부른 쪽이 낸다. 반환: TextToolExitSuccess, 또는 모으기 실패(할당 등)를 Failed로
    // 알린 TextToolExitFailed. Result 실패는 출력 실패다.
    Result<int32> GatherMetadata(TypeRegistry& types, usize& texts, usize& errors) noexcept;

private:
    // 출력 줄·경로 조립 버퍼의 처음 크기다(넘치면 allocator로 자란다).
    static constexpr usize LineBytes = 512;

    // 폴더를 내려가는 깊이 상한이다(폴더 link 순환을 끝없이 따라가지 않는다).
    static constexpr usize MaxFolderDepth = 32;

    // 걷는 폴더를 담는 Sparks 패키지다(TextToolScripts.cpp). inside가 거짓이면 패키지 밖이고,
    // 패키지인데 domain이 IndexNone이면 manifest를 읽지 못한 패키지다.
    struct ScriptPackage {
        bool inside = false;
        usize root = IndexNone;
        usize domain = IndexNone;
    };

    Result<void> JoinPath(StringView directory, StringView name, String& out) const noexcept;
    // PrintDiagnostic과 같은 줄을 쓰되 shown은 이미 줄인 경로(base_ 기준)라 그대로 쓴다. 상대
    // 경로를 Shown에 다시 넣으면 프로젝트 폴더와 이름이 같은 안쪽 폴더가 잘린다.
    Result<void> PrintShownDiagnostic(bool error, StringView shown, uint32 line, uint32 column,
                                      StringView message) noexcept;
    // 루트를 찾고 walkCode_면 코드 문구도 모은다(Collect·CollectRoots).
    Result<void> Gather() noexcept;
    Result<void> AddRoot(StringView localization, StringView plugin) noexcept;
    Result<void> CollectPlugins(StringView folder) noexcept;
    Result<void> TooDeep(StringView relative) noexcept;
    Result<void> FindPlugins(StringView relative, Array<String>& plugins, usize depth) noexcept;
    Result<void> Walk(StringView relative, bool programs, usize domain, usize depth) noexcept;
    Result<bool> ReadTestOnly(StringView path, StringView shown) noexcept;
    // 플러그인·프로젝트 기술자(path)에서 도구 모듈(종류 Developer·Editor)의 이름을 toolModules_에
    // 담는다(전의 이름은 비운다). 틀린 기술자는 진단 뒤 ScanErrors()로 센다.
    template <typename Descriptor>
    Result<void> ReadToolModules(StringView path) noexcept;
    // 프로젝트 폴더의 기술자로 ReadToolModules를 부른다(기술자가 없으면 모두 게임 모듈이다).
    Result<void> ReadProjectModules() noexcept;
    // 지금 걷는 루트의 모듈(relative — 모듈 폴더, name — 모듈 이름)의 쓰임이다(7.6절 "LZ5b2b 구현
    // 규칙").
    TextDomainUse ModuleUse(StringView relative, StringView name, bool programs) const noexcept;
    Result<void> ScanFile(StringView path, StringView shown, usize domain) noexcept;
    // text(shown의 내용)의 `Format` 호출과 상수를 읽어 formats_에 더한다. scan은 같은 text의
    // 문구다.
    Result<void> ScanFormats(StringView text, StringView shown, usize domain,
                             const CodeTextScanResult& scan) noexcept;
    Result<void> ReadIdsFile(StringView path, StringView shown, StringView module) noexcept;
    // 모은 코드 문구 하나를 domain에 더하고 센다. shown은 진단에 적을 경로다.
    Result<void> AddText(TextSyncDomain& domain, const CodeTextValues& values, StringView shown,
                         uint32 line, uint32 column) noexcept;

    // ---- Sparks 스크립트(TextToolScripts.cpp — 7.3절 "LZ6 구현 규칙") ----
    // 프로젝트(base_) 아래 Sparks 패키지의 문구를 모은다(프로젝트 루트를 더한 뒤).
    Result<void> CollectScripts() noexcept;
    // relative(base_ 기준 — 비면 base_ 자신) 폴더를 걷는다. outer는 바깥 패키지다.
    Result<void> WalkScripts(StringView relative, const ScriptPackage& outer, usize depth) noexcept;
    // relative 폴더의 manifest를 읽어 domain을 더하고 package를 채운다.
    Result<void> AddScriptPackage(StringView relative, StringView full,
                                  ScriptPackage& package) noexcept;
    // `.spark` 파일 하나의 문구를 package의 domain에 더한다.
    Result<void> ScanScript(StringView path, StringView shown,
                            const ScriptPackage& package) noexcept;
    // 파일을 읽어 sources에 더한다(첫 파일). usable은 뒤 단계를 돌려도 되는지다.
    Result<void> ReadScriptFile(StringView path, StringView shown, sparks::SourceSet& sources,
                                sparks::DiagnosticList& diagnostics, bool& usable) noexcept;
    // 진단을 `<경로>:<행>:<열>: error: <코드>: <메시지>`로 쓰고 ScanErrors()로 센다.
    Result<void> PrintScriptDiagnostics(const sparks::SourceSet& sources,
                                        const sparks::DiagnosticList& diagnostics) noexcept;
    // 패키지 폴더(base_를 붙인 경로)가 속한 roots_ 자리다: 그 폴더를 담는 프로젝트 플러그인, 없으면
    // 프로젝트 루트. 최상위 `Plugins`의 대소문자는 가리지 않는다.
    usize ScriptRoot(StringView package) const noexcept;
    // root번째 루트의 에셋을 정렬해 entries에, 마운트 접두(`/Engine/`)를 prefix에 둔다. 공급이 열지
    // 않은 플러그인 루트면 mounted가 거짓이고 entries는 빈다(GatherAssets·ReportLocalizedAssets
    // 공용 — TextToolAssets.cpp). announceUnread가 참이면 그 루트에 콘텐츠가 있을 때 읽지 않는다고
    // 한 줄로 알린다. 반환은 GatherAssets와 같다.
    Result<int32> ListRootAssets(TextSyncAssetSource& source, usize root, bool announceUnread,
                                 String& prefix, Array<TextSyncAssetEntry>& entries,
                                 bool& mounted) noexcept;
    // 에셋 하나를 모아 root의 domain에 붙인다(GatherAssets — TextToolAssets.cpp).
    Result<int32> GatherAssetEntry(TextSyncAssetSource& source, const TextSyncAssetEntry& entry,
                                   StringView prefix, bool engine, TextSyncRoot& root,
                                   Array<TextAssetCodeUse>* codeUses,
                                   TextAssetCounts& counts) noexcept;

    Allocator& allocator_;
    platform::FileSystem& files_;
    CommandletOutput& output_;
    StringView name_;
    StringView usage_;
    String repository_;
    String project_;
    // UseDirectories가 받은 엔진 디렉터리다(비면 repository_의 `Engine`). 있으면 repository_는 그
    // 부모이고 경로를 줄여 보일 때만 쓴다.
    String engineDirectory_;
    bool rootGiven_ = false;
    bool projectGiven_ = false;
    // IO 실패한 경로다(Failed가 알린다).
    String failedPath_;
    // 지금 걷는 루트의 기준 폴더(저장소 또는 프로젝트)다.
    StringView base_;
    // 지금 걷는 플러그인·프로젝트의 도구 모듈 이름이다(ReadToolModules).
    Array<String> toolModules_;
    bool collectInvariants_ = false;
    // 루트를 찾으며 코드도 걷는지다(CollectRoots는 걷지 않는다).
    bool walkCode_ = true;
    // 모듈 폴더의 귀속 파일도 읽는지다(IncludeMetadata).
    bool collectMetadata_ = false;
    // `Format` 호출도 읽는지다(IncludeFormats).
    bool collectFormats_ = false;
    Array<TextSyncRoot> roots_;
    // roots_ 안 프로젝트 루트의 자리다(없으면 IndexNone).
    usize projectRoot_ = IndexNone;
    // roots_와 같은 순서의 메타데이터 모듈 목록이다.
    Array<Array<MetadataGatherModule>> metadataModules_;
    Array<String> pluginNames_;
    Array<TextToolInvariant> invariants_;
    Array<CodeFormatFile> formats_;
    // 낸 언어 파일 진단(정렬 — FirstDiagnostic)이다.
    Array<String> shownDiagnostics_;
    Array<uint8> bytes_;
    usize modules_ = 0;
    usize texts_ = 0;
    usize scanErrors_ = 0;
    usize metadataErrors_ = 0;
};

} // namespace rocks
