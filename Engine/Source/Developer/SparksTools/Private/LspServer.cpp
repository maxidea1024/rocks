#include <Core/Algorithms.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Formatter.h>
#include <SparksTools/LanguageServer.h>
#include "LevelScriptPlanner.h"
#include "LspFraming.h"
#include "LspOut.h"
#include "LspServer.h"
#include "LspText.h"
#include "Workspace.h"

// 언어 서버의 수명·문서 저장소·분석·진단 발행·요청
// 분기다(Docs/Design/SparksTools/06-LanguageServer.ko.md 10.3–10.5절).
namespace rocks::sparks::tools {

namespace {

using namespace detail;

// JSON-RPC·LSP 오류 코드다(10.2절).
constexpr int64 LspParseError = -32700;
constexpr int64 LspInvalidRequest = -32600;
constexpr int64 LspMethodNotFound = -32601;
constexpr int64 LspInvalidParams = -32602;
constexpr int64 LspServerNotInitialized = -32002;
constexpr int64 LspRequestFailed = -32803; // 올바른 요청이지만 할 수 없다(LSP 3.17)

// 종료 코드(RunCommand와 같은 뜻 — 10.3절)다.
constexpr int32 LspExitClean = 0;
constexpr int32 LspExitUnclean = 1;
constexpr int32 LspExitUsage = 2;
constexpr int32 LspExitError = 3;

constexpr usize LspJsonInlineBytes = 1024;
constexpr usize LspLogInlineBytes = 256;
constexpr uint32 MaxLspDocuments = 4096;
constexpr int64 LspSyncFull = 1;
constexpr int64 LspFileChanged = 2; // FileChangeType.Changed(만듦 1·지움 3)
constexpr int64 LspSeverityError = 1;
constexpr StringView LspServerName = "sparks-lsp";
constexpr StringView LspSource = "sparks";
constexpr StringView LspFixPrefix = "\nfix: ";
constexpr StringView LspEmptyList = "[]";
constexpr StringView LspSourceExtension = ".spark";
constexpr StringView LspUriMessage = "the request needs 'textDocument.uri'";
constexpr StringView LspPositionMessage = "the request needs 'textDocument.uri' and 'position'";
constexpr StringView LspRangeMessage = "the request needs 'textDocument.uri' and 'range'";
constexpr StringView LspQuickFixKind = "quickfix";
constexpr StringView LspUsage = "usage: sparks-lsp [--stdio] [--schema <folder>]...\n";
constexpr char LspSortDigitBase = '0';

// 열린 문서 하나다.
struct LspDocument {
    explicit LspDocument(Allocator& allocator) noexcept
        : uri(allocator), key(allocator), text(allocator) {
    }

    String uri;
    String key; // 경로 비교 key(file URI가 아니면 빈 글자)
    String text;
    int64 version = 0;
};

// 지난 발행 하나(URI와 진단 배열 JSON)다.
struct LspPublished {
    explicit LspPublished(Allocator& allocator) noexcept : uri(allocator), json(allocator) {
    }

    String uri;
    String json;
};

// 분석 한 번의 결과다(10.4절).
struct LspAnalysis {
    explicit LspAnalysis(Allocator& allocator) noexcept
        : workspace(allocator), sources(allocator), diagnostics(allocator),
          compilation(allocator, sources), modules(allocator), packages(allocator),
          keys(allocator) {
    }

    Workspace workspace;
    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    Array<uint32> modules;
    Array<uint32> packages;
    Array<String> keys; // SourceSet 번호마다 경로 key(작업 공간 파일이 아니면 빈 글자)
    bool compiled = false;
};

class LspServer;

// 열린 레벨 스크립트의 내용을 바꿔 가며 서버의 작업 공간을 컴파일한다(열린 문서는 그 내용으로).
class LspLevelScriptCompiler final : public LevelScriptCompiler {
public:
    LspLevelScriptCompiler(LspServer& server, const LspDocument& document) noexcept
        : server_(server), document_(document) {
    }

    Result<bool> Compile(StringView text, LevelScriptCompiled& out,
                         StringBuilderBase& problem) noexcept override;

private:
    LspServer& server_;
    const LspDocument& document_;
    UniquePtr<LspAnalysis> analysis_;
};

class LspServer final {
public:
    LspServer(Allocator& allocator, platform::FileSystem& files, MessageChannel& channel,
              Span<const StringView> schemas) noexcept
        : allocator_(allocator), files_(files), channel_(channel), schemas_(allocator),
          roots_(allocator), documents_(allocator), published_(allocator), lastProblem_(allocator) {
        // 명령줄 schema 폴더는 작업 디렉터리 기준이다(발행 URI가 절대 경로여야 한다).
        for (const StringView schema : schemas) {
            outOfMemory_ = outOfMemory_ || !AddSchema(schema, {});
        }
    }

    bool RanOutOfMemory() const noexcept {
        return outOfMemory_;
    }

    int32 ExitCode() const noexcept {
        return shutdown_ ? LspExitClean : LspExitUnclean;
    }

    // 메시지 하나를 처리한다. 값 false는 exit(ExitCode). 실패: 입출력·할당.
    Result<bool> Handle(StringView body) noexcept;

private:
    template <typename Fill>
    Result<void> Send(Fill&& fill) noexcept;
    Result<void> Respond(JsonValue id, JsonValue result) noexcept;
    Result<void> Fail(JsonValue id, int64 code, StringView message) noexcept;
    void Log(StringView line) noexcept;

    Result<void> Initialize(JsonValue id, JsonValue params) noexcept;
    Result<void> SemanticTokens(JsonValue id, JsonValue params) noexcept;
    Result<void> Hover(JsonValue id, JsonValue params) noexcept;
    Result<void> Definition(JsonValue id, JsonValue params) noexcept;
    Result<void> Formatting(JsonValue id, JsonValue params) noexcept;
    Result<void> Completion(JsonValue id, JsonValue params) noexcept;
    Result<void> CodeAction(JsonValue id, JsonValue params) noexcept;
    Result<void> EditLevelScript(JsonValue id, JsonValue params, bool event) noexcept;
    static bool PositionOf(JsonValue place, LspPosition& position) noexcept;
    Result<void> AppendDiagnostic(LspOut& out, const SourceFile& file,
                                  const Diagnostic& diagnostic) noexcept;
    Result<bool> Build(LspAnalysis& analysis, const LspDocument* replaced, StringView replacement,
                       CompilationStage stage, StringBuilderBase& problem) noexcept;
    static uint32 ModuleOfKey(const LspAnalysis& analysis, StringView key) noexcept;
    friend class LspLevelScriptCompiler;
    Result<uint32> ModuleOfUri(StringView uri) noexcept;
    Result<bool> UriOfSource(uint32 source, String& uri) noexcept;
    static bool PositionParams(JsonValue params, StringView& uri, LspPosition& position) noexcept;
    Result<void> Opened(JsonValue params) noexcept;
    Result<void> Changed(JsonValue params) noexcept;
    Result<void> Closed(JsonValue params) noexcept;
    Result<void> WatchedFilesChanged(JsonValue params) noexcept;
    Result<bool> IsOpenDocumentSave(JsonValue change) noexcept;
    Result<void> Analyze() noexcept;
    Result<void> Publish() noexcept;
    Result<void> AddRoot(StringView uri) noexcept;
    Result<void> AddSchema(StringView folder, StringView base) noexcept;
    LspDocument* FindDocument(StringView uri) noexcept;
    Result<void> AppendDiagnostics(LspOut& out, uint32 source) noexcept;

    Allocator& allocator_;
    platform::FileSystem& files_;
    MessageChannel& channel_;
    Array<String> schemas_;
    Array<String> roots_;
    Array<LspDocument> documents_;
    Array<LspPublished> published_;
    UniquePtr<LspAnalysis> analysis_;
    String lastProblem_; // 마지막으로 기록한 작업 공간 읽기 실패(같은 문구는 다시 쓰지 않는다)
    bool initialized_ = false;
    bool shutdown_ = false;
    bool outOfMemory_ = false;
};

template <typename Fill>
Result<void> LspServer::Send(Fill&& fill) noexcept {
    StringBuilder<LspJsonInlineBytes> text(allocator_);
    JsonWriterOptions options;
    options.compact = true;
    JsonWriter writer(text, options);
    LspOut out(writer);
    out.Object().Key("jsonrpc").Text("2.0");
    if (auto filled = fill(out); !filled) {
        return filled;
    }

    out.End();
    if (auto finished = writer.Finish(); !finished) {
        return finished;
    }

    StringView body = text.View();
    while (body.EndsWith("\n")) {
        body = StringView(body.Data(), body.ByteCount() - 1);
    }

    return LspWriteFrame(channel_, allocator_, body);
}

Result<void> LspServer::Respond(JsonValue id, JsonValue result) noexcept {
    return Send([&](LspOut& out) noexcept {
        out.Key("id").Value(id).Key("result");
        if (result.IsValid()) {
            out.Value(result);
        } else {
            out.Null();
        }

        return Result<void>::Success();
    });
}

Result<void> LspServer::Fail(JsonValue id, int64 code, StringView message) noexcept {
    return Send([&](LspOut& out) noexcept {
        out.Key("id");
        if (id.IsValid()) {
            out.Value(id);
        } else {
            out.Null();
        }

        out.Key("error").Object().Key("code").Number(code).Key("message").Text(message).End();
        return Result<void>::Success();
    });
}

void LspServer::Log(StringView line) noexcept {
    StringBuilder<LspLogInlineBytes> text(allocator_);
    text.AppendFormat("{}: {}\n", LspServerName, line);
    if (!text.HasFailed()) {
        channel_.Log(text.View());
    }
}

LspDocument* LspServer::FindDocument(StringView uri) noexcept {
    for (LspDocument& document : documents_) {
        if (document.uri.View() == uri) {
            return &document;
        }
    }

    return nullptr;
}

Result<void> LspServer::AddRoot(StringView uri) noexcept {
    String path(allocator_);
    auto converted = LspPathFromUri(uri, path);
    if (!converted) {
        return Result<void>::Failure(converted.Error());
    }

    if (!converted.Value()) {
        Log("a workspace folder is not a file URI; it is ignored");
        return Result<void>::Success();
    }

    return roots_.TryPushBack(Move(path));
}

Result<void> LspServer::AddSchema(StringView folder, StringView base) noexcept {
    String full(allocator_);
    if (auto made = LspFullPath(folder, base, full); !made) {
        return made;
    }

    return schemas_.TryPushBack(Move(full));
}

Result<void> LspServer::Initialize(JsonValue id, JsonValue params) noexcept {
    if (initialized_) {
        return Fail(id, LspInvalidRequest, "the server is already initialized");
    }

    if (!params.IsObject()) {
        return Fail(id, LspInvalidParams, "'initialize' needs an object of parameters");
    }

    const JsonValue folders = params.Find("workspaceFolders");
    const JsonValue root = params.Find("rootUri");
    if (folders.IsValid() && folders.IsArray()) {
        for (usize at = 0; at < folders.Size(); ++at) {
            const JsonValue uri =
                folders.At(at).IsObject() ? folders.At(at).Find("uri") : JsonValue();
            if (uri.IsValid() && uri.IsString()) {
                if (auto added = AddRoot(uri.GetString()); !added) {
                    return added;
                }
            }
        }
    } else if (root.IsValid() && root.IsString()) {
        if (auto added = AddRoot(root.GetString()); !added) {
            return added;
        }
    }

    // 초기화 옵션의 schema 폴더(첫 작업 공간 뿌리 기준 — 뿌리가 없으면 작업 디렉터리 — 또는 절대
    // 경로).
    const JsonValue options = params.Find("initializationOptions");
    const JsonValue schemas =
        options.IsValid() && options.IsObject() ? options.Find("schemas") : JsonValue();
    if (schemas.IsValid() && schemas.IsArray()) {
        for (usize at = 0; at < schemas.Size(); ++at) {
            if (!schemas.At(at).IsString()) {
                continue;
            }

            const StringView base = roots_.IsEmpty() ? StringView() : roots_[0].View();
            if (auto added = AddSchema(schemas.At(at).GetString(), base); !added) {
                return added;
            }
        }
    }

    if (roots_.IsEmpty()) {
        Log("no workspace folder is open; documents are not analyzed");
    }

    initialized_ = true;
    return Send([&](LspOut& out) noexcept {
        out.Key("id").Value(id).Key("result").Object().Key("capabilities").Object();
        out.Key("positionEncoding").Text("utf-16");
        out.Key("textDocumentSync")
            .Object()
            .Key("openClose")
            .Flag(true)
            .Key("change")
            .Number(LspSyncFull)
            .End();
        out.Key("hoverProvider").Flag(true).Key("definitionProvider").Flag(true);
        out.Key("documentFormattingProvider").Flag(true);
        out.Key("completionProvider").Object().Key("triggerCharacters").Array();
        out.Text(".").Text("@").Text("\"").EndArray().End();
        out.Key("codeActionProvider").Object().Key("codeActionKinds").Array();
        out.Text(LspQuickFixKind).EndArray().End();
        out.Key("semanticTokensProvider").Object().Key("legend").Object();
        out.Key("tokenTypes").Array();
        for (const StringView type : LspTokenTypes) {
            out.Text(type);
        }

        out.EndArray().Key("tokenModifiers").Array();
        for (const StringView modifier : LspTokenModifiers) {
            out.Text(modifier);
        }

        out.EndArray().End().Key("full").Flag(true).End();
        out.End().Key("serverInfo").Object().Key("name").Text(LspServerName).End().End();
        return Result<void>::Success();
    });
}

Result<void> LspServer::Opened(JsonValue params) noexcept {
    const JsonValue document = params.IsObject() ? params.Find("textDocument") : JsonValue();
    const JsonValue uri =
        document.IsValid() && document.IsObject() ? document.Find("uri") : JsonValue();
    const JsonValue text =
        document.IsValid() && document.IsObject() ? document.Find("text") : JsonValue();
    const JsonValue version =
        document.IsValid() && document.IsObject() ? document.Find("version") : JsonValue();
    if (!uri.IsValid() || !uri.IsString() || !text.IsValid() || !text.IsString()) {
        Log("'textDocument/didOpen' has no uri or text; it is ignored");
        return Result<void>::Success();
    }

    LspDocument* existing = FindDocument(uri.GetString());
    if (existing == nullptr) {
        if (documents_.Size() >= MaxLspDocuments) {
            Log("too many open documents; the document is ignored");
            return Result<void>::Success();
        }

        if (auto pushed = documents_.TryPushBack(LspDocument(allocator_)); !pushed) {
            return pushed;
        }

        existing = &documents_[documents_.Size() - 1];
        String path(allocator_);
        auto converted = LspPathFromUri(uri.GetString(), path);
        if (!converted) {
            return Result<void>::Failure(converted.Error());
        }

        if (!existing->uri.TryAssign(uri.GetString()) ||
            (converted.Value() && !LspPathKey(path.View(), existing->key))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    auto number =
        version.IsValid() && version.IsNumber() ? version.TryGetInt64() : Result<int64>::Success(0);
    existing->version = number ? number.Value() : 0;
    if (auto assigned = existing->text.TryAssign(text.GetString()); !assigned) {
        return assigned;
    }

    return Analyze();
}

Result<void> LspServer::Changed(JsonValue params) noexcept {
    const JsonValue document = params.IsObject() ? params.Find("textDocument") : JsonValue();
    const JsonValue uri =
        document.IsValid() && document.IsObject() ? document.Find("uri") : JsonValue();
    const JsonValue changes = params.IsObject() ? params.Find("contentChanges") : JsonValue();
    LspDocument* existing =
        uri.IsValid() && uri.IsString() ? FindDocument(uri.GetString()) : nullptr;
    if (existing == nullptr || !changes.IsValid() || !changes.IsArray() || changes.Size() == 0) {
        Log("'textDocument/didChange' names no open document or has no change; it is ignored");
        return Result<void>::Success();
    }

    // 전체 내용 동기화(change 1)라 마지막 변경의 text가 새 내용이다.
    const JsonValue last = changes.At(changes.Size() - 1);
    const JsonValue text = last.IsObject() ? last.Find("text") : JsonValue();
    if (!text.IsValid() || !text.IsString() || last.Find("range").IsValid()) {
        Log("'textDocument/didChange' is not a full-content change; it is ignored");
        return Result<void>::Success();
    }

    const JsonValue version = document.Find("version");
    auto number =
        version.IsValid() && version.IsNumber() ? version.TryGetInt64() : Result<int64>::Success(0);
    existing->version = number ? number.Value() : existing->version;
    if (auto assigned = existing->text.TryAssign(text.GetString()); !assigned) {
        return assigned;
    }

    return Analyze();
}

Result<void> LspServer::Closed(JsonValue params) noexcept {
    const JsonValue document = params.IsObject() ? params.Find("textDocument") : JsonValue();
    const JsonValue uri =
        document.IsValid() && document.IsObject() ? document.Find("uri") : JsonValue();
    if (!uri.IsValid() || !uri.IsString()) {
        Log("'textDocument/didClose' has no uri; it is ignored");
        return Result<void>::Success();
    }

    for (usize at = 0; at < documents_.Size(); ++at) {
        if (documents_[at].uri.View() == uri.GetString()) {
            for (usize next = at + 1; next < documents_.Size(); ++next) {
                documents_[next - 1] = Move(documents_[next]);
            }

            static_cast<void>(documents_.TryPopBack());
            return Analyze();
        }
    }

    return Result<void>::Success();
}

// 디스크의 파일이 바뀌었다(10.4절 — schema·사전, 다른 도구가 고친 원문). 분석이 디스크를 다시
// 읽으므로 무엇이 바뀌었는지는 보지 않는다.
Result<void> LspServer::WatchedFilesChanged(JsonValue params) noexcept {
    const JsonValue changes = params.IsObject() ? params.Find("changes") : JsonValue();
    if (!changes.IsValid() || !changes.IsArray()) {
        Log("'workspace/didChangeWatchedFiles' has no changes; it is ignored");
        return Result<void>::Success();
    }

    for (usize at = 0; at < changes.Size(); ++at) {
        auto saved = IsOpenDocumentSave(changes.At(at));
        if (!saved) {
            return Result<void>::Failure(saved.Error());
        }

        if (!saved.Value()) {
            return Analyze();
        }
    }

    return Result<void>::Success();
}

// 열린 문서의 내용만 바뀐 항목인지다. 분석은 편집기 내용으로 덮으므로 결과가 같다.
Result<bool> LspServer::IsOpenDocumentSave(JsonValue change) noexcept {
    const JsonValue uri = change.IsObject() ? change.Find("uri") : JsonValue();
    const JsonValue type = change.IsObject() ? change.Find("type") : JsonValue();
    if (!uri.IsValid() || !uri.IsString() || !type.IsValid() || !type.IsNumber()) {
        return Result<bool>::Success(false);
    }

    auto kind = type.TryGetInt64();
    if (!kind || kind.Value() != LspFileChanged) {
        return Result<bool>::Success(false);
    }

    String path(allocator_);
    auto converted = LspPathFromUri(uri.GetString(), path);
    if (!converted) {
        return Result<bool>::Failure(converted.Error());
    }

    String key(allocator_);
    if (!converted.Value()) {
        return Result<bool>::Success(false);
    }

    if (auto made = LspPathKey(path.View(), key); !made) {
        return Result<bool>::Failure(made.Error());
    }

    for (const LspDocument& document : documents_) {
        if (document.key.View() == key.View()) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<bool> LspServer::Build(LspAnalysis& analysis, const LspDocument* replaced,
                              StringView replacement, CompilationStage stage,
                              StringBuilderBase& problem) noexcept {
    {
        Array<StringView> paths(allocator_);
        Array<StringView> schemas(allocator_);
        for (const String& root : roots_) {
            if (auto pushed = paths.TryPushBack(root.View()); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }

        for (const String& schema : schemas_) {
            if (auto pushed = schemas.TryPushBack(schema.View()); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }

        bool ioFailure = false;
        auto loaded =
            analysis.workspace.Load(files_, paths.View(), schemas.View(), problem, ioFailure);
        if (!loaded) {
            return Result<bool>::Failure(loaded.Error());
        }

        if (problem.HasFailed()) {
            return Result<bool>::Failure(problem.Status().Error());
        }

        analysis.compiled = loaded.Value();
    }

    if (!analysis.compiled) {
        return Result<bool>::Success(false);
    }

    auto keyOf = [](StringView path, String& key) noexcept { return LspPathKey(path, key); };
    for (const LspDocument& document : documents_) {
        if (document.key.IsEmpty()) {
            continue;
        }

        const StringView text = &document == replaced ? replacement : document.text.View();
        auto overlaid = analysis.workspace.Overlay(document.key.View(), text, keyOf);
        if (!overlaid) {
            return Result<bool>::Failure(overlaid.Error());
        }
    }

    if (auto added =
            analysis.workspace.AddTo(analysis.sources, analysis.compilation, analysis.diagnostics,
                                     analysis.modules, analysis.packages);
        !added) {
        return Result<bool>::Failure(added.Error());
    }

    if (auto staged = analysis.compilation.SetLastStage(stage); !staged) {
        return Result<bool>::Failure(staged.Error());
    }

    if (auto checked = analysis.compilation.Check(analysis.diagnostics); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    analysis.diagnostics.Sort(analysis.sources);
    // SourceSet 번호마다 작업 공간 파일의 경로 key(진단 경로로 맞춘다).
    for (uint32 source = 0; source < analysis.sources.Count(); ++source) {
        if (auto pushed = analysis.keys.TryPushBack(String(allocator_)); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    for (uint32 source = 0; source < analysis.sources.Count(); ++source) {
        const StringView display = analysis.sources.Get(SourceId{source}).Path();
        for (const WorkspaceFile& file : analysis.workspace.Files()) {
            if (file.path.View() == display) {
                if (auto made = LspPathKey(file.full.View(), analysis.keys[source]); !made) {
                    return Result<bool>::Failure(made.Error());
                }

                break;
            }
        }
    }

    return Result<bool>::Success(true);
}

Result<void> LspServer::Analyze() noexcept {
    // 작업 공간이 없으면 분석하지 않는다(10.3절) — 발행한 진단도 없으므로 지울 것도 없다.
    if (roots_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto made = UniquePtr<LspAnalysis>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    StringBuilder<LspLogInlineBytes> problem(allocator_);
    auto built = Build(*made.Value(), nullptr, StringView(), CompilationStage::All, problem);
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    // 읽기 실패는 문구가 바뀔 때만 기록한다(문서 알림마다 같은 줄을 쓰지 않게).
    const StringView reason = built.Value() ? StringView() : problem.View();
    if (reason != lastProblem_.View()) {
        if (!reason.IsEmpty()) {
            Log(reason);
        }

        if (auto assigned = lastProblem_.TryAssign(reason); !assigned) {
            return assigned;
        }
    }

    analysis_ = Move(made.Value());
    return Publish();
}

Result<void> LspServer::AppendDiagnostics(LspOut& out, uint32 source) noexcept {
    const LspAnalysis& analysis = *analysis_;
    const SourceFile& file = analysis.sources.Get(SourceId{source});
    out.Array();
    for (const Diagnostic& diagnostic : analysis.diagnostics.View()) {
        if (diagnostic.Source().index != source) {
            continue;
        }

        if (auto appended = AppendDiagnostic(out, file, diagnostic); !appended) {
            return appended;
        }
    }

    out.EndArray();
    return Result<void>::Success();
}

// 진단 하나의 LSP Diagnostic 객체다(발행과 빠른 수정이 같은 모양을 쓴다).
Result<void> LspServer::AppendDiagnostic(LspOut& out, const SourceFile& file,
                                         const Diagnostic& diagnostic) noexcept {
    LspPosition begin;
    LspPosition end;
    if (diagnostic.HasSpan()) {
        begin = LspPositionOf(file, diagnostic.Span().begin);
        end = LspPositionOf(file, diagnostic.Span().end);
    }

    StringBuilder<DiagnosticCodeDigits + 2> code(allocator_);
    StringBuilder<LspJsonInlineBytes> message(allocator_);
    message.Append(diagnostic.Message());
    if (!diagnostic.Explanation().IsEmpty()) {
        message.Append("\n").Append(diagnostic.Explanation());
    }

    if (!diagnostic.Fix().IsEmpty()) {
        message.Append(LspFixPrefix).Append(diagnostic.Fix());
    }

    if (auto appended = AppendDiagnosticCode(code, static_cast<uint32>(diagnostic.Code()));
        !appended) {
        return appended;
    }

    if (message.HasFailed()) {
        return Result<void>::Failure(message.Status().Error());
    }

    out.Object().Key("range").Object().Key("start").Position(begin).Key("end").Position(end);
    out.End().Key("severity").Number(LspSeverityError).Key("code").Text(code.View());
    out.Key("source").Text(LspSource).Key("message").Text(message.View()).End();

    return Result<void>::Success();
}

Result<void> LspServer::Publish() noexcept {
    // 이번 발행 대상: 작업 공간 파일과 열린 문서(URI byte 순).
    struct Target {
        explicit Target(Allocator& allocator) noexcept : uri(allocator), json(allocator) {
        }

        String uri;
        String json;
        uint32 source = NumericLimits<uint32>::Max();
        const LspDocument* document = nullptr;
        bool clear = false; // 지난 발행에만 있던 URI의 지움
    };

    Array<Target> targets(allocator_);
    Array<uint8> covered(allocator_); // 문서마다 작업 공간 파일 대상이 있는지
    if (auto sized = covered.TryResize(documents_.Size()); !sized) {
        return sized;
    }

    for (uint8& flag : covered) {
        flag = 0;
    }

    const LspAnalysis& analysis = *analysis_;
    for (uint32 source = 0; source < analysis.keys.Size(); ++source) {
        if (analysis.keys[source].IsEmpty()) {
            continue;
        }

        if (auto pushed = targets.TryPushBack(Target(allocator_)); !pushed) {
            return pushed;
        }

        Target& target = targets[targets.Size() - 1];
        target.source = source;
        for (usize at = 0; at < documents_.Size(); ++at) {
            if (documents_[at].key.View() == analysis.keys[source].View()) {
                target.document = &documents_[at];
                covered[at] = 1;
            }
        }

        if (target.document != nullptr) {
            if (auto assigned = target.uri.TryAssign(target.document->uri.View()); !assigned) {
                return assigned;
            }
        } else if (auto made = LspUriFromPath(analysis.keys[source].View(), target.uri); !made) {
            return made;
        }
    }

    for (usize at = 0; at < documents_.Size(); ++at) {
        if (covered[at] != 0) {
            continue;
        }

        if (auto pushed = targets.TryPushBack(Target(allocator_)); !pushed) {
            return pushed;
        }

        Target& target = targets[targets.Size() - 1];
        target.document = &documents_[at];
        if (auto assigned = target.uri.TryAssign(documents_[at].uri.View()); !assigned) {
            return assigned;
        }
    }

    for (Target& target : targets) {
        StringBuilder<LspJsonInlineBytes> text(allocator_);
        JsonWriterOptions options;
        options.compact = true;
        JsonWriter writer(text, options);
        LspOut out(writer);
        if (target.source != NumericLimits<uint32>::Max()) {
            if (auto appended = AppendDiagnostics(out, target.source); !appended) {
                return appended;
            }
        } else {
            out.Array().EndArray();
        }

        if (auto finished = writer.Finish(); !finished) {
            return finished;
        }

        StringView json = text.View();
        while (json.EndsWith("\n")) {
            json = StringView(json.Data(), json.ByteCount() - 1);
        }

        if (auto assigned = target.json.TryAssign(json); !assigned) {
            return assigned;
        }
    }

    // 지난 발행에만 있던 URI(지운 파일·닫은 새 문서·다른 철자로 다시 연 문서)는 빈 목록 대상이다.
    // 지움을 먼저 보낸다: 두 철자를 한 key로 보는 클라이언트에서 지움이 새 진단을 덮지 않게.
    for (const LspPublished& entry : published_) {
        bool present = false;
        for (const Target& target : targets) {
            present = present || target.uri.View() == entry.uri.View();
        }

        if (present) {
            continue;
        }

        if (auto pushed = targets.TryPushBack(Target(allocator_)); !pushed) {
            return pushed;
        }

        Target& target = targets[targets.Size() - 1];
        target.clear = true;
        if (!target.uri.TryAssign(entry.uri.View()) || !target.json.TryAssign(LspEmptyList)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    algo::Sort(targets.View(), [](const Target& left, const Target& right) noexcept {
        if (left.clear != right.clear) {
            return left.clear;
        }

        return StringView::CompareBytes(left.uri.View(), right.uri.View()) < 0;
    });

    // published_에는 빈 목록이 아닌 URI만 둔다(없음 = 빈 목록).
    for (const Target& target : targets) {
        LspPublished* previous = nullptr;
        for (LspPublished& entry : published_) {
            previous = entry.uri.View() == target.uri.View() ? &entry : previous;
        }

        const bool same = previous != nullptr ? previous->json.View() == target.json.View()
                                              : target.json.View() == LspEmptyList;
        if (same) {
            continue;
        }

        if (auto sent = Send([&](LspOut& out) noexcept {
                out.Key("method").Text("textDocument/publishDiagnostics").Key("params").Object();
                out.Key("uri").Text(target.uri.View());
                if (target.document != nullptr) {
                    out.Key("version").Number(target.document->version);
                }

                // 미리 만든 배열 JSON을 값으로 다시 읽어 넣는다(같은 byte가 나온다).
                JsonDocument parsed(allocator_);
                const JsonError error = parsed.Parse(target.json.View());
                if (!error.Succeeded()) {
                    return Result<void>::Failure(error.code == JsonErrorCode::OutOfMemory
                                                     ? ErrorCode::OutOfMemory
                                                     : ErrorCode::InvalidArgument);
                }

                out.Key("diagnostics").Value(parsed.Root()).End();
                return Result<void>::Success();
            });
            !sent) {
            return sent;
        }

        if (target.json.View() == LspEmptyList) {
            // previous는 있다(없었으면 same). 표에서 뺀다.
            const usize at = static_cast<usize>(previous - published_.Data());
            for (usize next = at + 1; next < published_.Size(); ++next) {
                published_[next - 1] = Move(published_[next]);
            }

            static_cast<void>(published_.TryPopBack());
            continue;
        }

        if (previous == nullptr) {
            if (auto pushed = published_.TryPushBack(LspPublished(allocator_)); !pushed) {
                return pushed;
            }

            previous = &published_[published_.Size() - 1];
            if (auto assigned = previous->uri.TryAssign(target.uri.View()); !assigned) {
                return assigned;
            }
        }

        if (auto assigned = previous->json.TryAssign(target.json.View()); !assigned) {
            return assigned;
        }
    }

    return Result<void>::Success();
}

Result<void> LspServer::SemanticTokens(JsonValue id, JsonValue params) noexcept {
    const JsonValue document = params.IsObject() ? params.Find("textDocument") : JsonValue();
    const JsonValue uri =
        document.IsValid() && document.IsObject() ? document.Find("uri") : JsonValue();
    if (!uri.IsValid() || !uri.IsString()) {
        return Fail(id, LspInvalidParams, LspUriMessage);
    }

    auto module = ModuleOfUri(uri.GetString());
    if (!module) {
        return Result<void>::Failure(module.Error());
    }

    Array<uint32> data(allocator_);
    if (module.Value() != NoModule) {
        const LspAnalysis& analysis = *analysis_;
        if (auto appended = LspAppendSemanticTokens(analysis.compilation, analysis.sources,
                                                    module.Value(), data);
            !appended) {
            return appended;
        }
    }

    return Send([&](LspOut& out) noexcept {
        out.Key("id").Value(id).Key("result").Object().Key("data").Array();
        for (const uint32 value : data) {
            out.Number(value);
        }

        out.EndArray().End();
        return Result<void>::Success();
    });
}

Result<uint32> LspServer::ModuleOfUri(StringView uri) noexcept {
    // 문서의 모듈(URI의 경로 key)을 마지막 분석에서 찾는다.
    String path(allocator_);
    String key(allocator_);
    auto converted = LspPathFromUri(uri, path);
    if (!converted) {
        return Result<uint32>::Failure(converted.Error());
    }

    if (converted.Value()) {
        if (auto made = LspPathKey(path.View(), key); !made) {
            return Result<uint32>::Failure(made.Error());
        }
    }

    if (!analysis_ || !analysis_->compiled || key.IsEmpty()) {
        return Result<uint32>::Success(NoModule);
    }

    return Result<uint32>::Success(ModuleOfKey(*analysis_, key.View()));
}

uint32 LspServer::ModuleOfKey(const LspAnalysis& analysis, StringView key) noexcept {
    for (uint32 module = 0; module < analysis.compilation.ModuleCount(); ++module) {
        const uint32 source = analysis.compilation.ModuleSource(module).index;
        if (source < analysis.keys.Size() && analysis.keys[source].View() == key) {
            return module;
        }
    }

    return NoModule;
}

Result<bool> LspServer::UriOfSource(uint32 source, String& uri) noexcept {
    const LspAnalysis& analysis = *analysis_;
    if (source >= analysis.keys.Size() || analysis.keys[source].IsEmpty()) {
        return Result<bool>::Success(false);
    }

    for (const LspDocument& document : documents_) {
        if (document.key.View() == analysis.keys[source].View()) {
            if (auto assigned = uri.TryAssign(document.uri.View()); !assigned) {
                return Result<bool>::Failure(assigned.Error());
            }

            return Result<bool>::Success(true);
        }
    }

    if (auto made = LspUriFromPath(analysis.keys[source].View(), uri); !made) {
        return Result<bool>::Failure(made.Error());
    }

    return Result<bool>::Success(true);
}

bool LspServer::PositionParams(JsonValue params, StringView& uri, LspPosition& position) noexcept {
    const JsonValue document = params.IsObject() ? params.Find("textDocument") : JsonValue();
    const JsonValue text =
        document.IsValid() && document.IsObject() ? document.Find("uri") : JsonValue();
    const JsonValue place = params.IsObject() ? params.Find("position") : JsonValue();
    if (!text.IsValid() || !text.IsString() || !PositionOf(place, position)) {
        return false;
    }

    uri = text.GetString();
    return true;
}

// LSP Position 객체(0 이상 uint32 범위 정수 line·character)다.
bool LspServer::PositionOf(JsonValue place, LspPosition& position) noexcept {
    if (!place.IsValid() || !place.IsObject()) {
        return false;
    }

    const JsonValue line = place.Find("line");
    const JsonValue character = place.Find("character");
    if (!line.IsValid() || !line.IsNumber() || !character.IsValid() || !character.IsNumber()) {
        return false;
    }

    auto lineNumber = line.TryGetUInt64();
    auto characterNumber = character.TryGetUInt64();
    if (!lineNumber || !characterNumber || lineNumber.Value() > NumericLimits<uint32>::Max() ||
        characterNumber.Value() > NumericLimits<uint32>::Max()) {
        return false;
    }

    position.line = static_cast<uint32>(lineNumber.Value());
    position.character = static_cast<uint32>(characterNumber.Value());
    return true;
}

Result<void> LspServer::Hover(JsonValue id, JsonValue params) noexcept {
    StringView uri;
    LspPosition position;
    if (!PositionParams(params, uri, position)) {
        return Fail(id, LspInvalidParams, LspPositionMessage);
    }

    auto module = ModuleOfUri(uri);
    if (!module) {
        return Result<void>::Failure(module.Error());
    }

    if (module.Value() == NoModule) {
        return Respond(id, JsonValue());
    }

    const LspAnalysis& analysis = *analysis_;
    const SourceFile& file =
        analysis.sources.Get(analysis.compilation.ModuleSource(module.Value()));
    LspNamed named;
    const uint32 offset = LspOffsetOf(file, position);
    StringBuilder<LspJsonInlineBytes> value(allocator_);
    const bool symbol = LspNameAt(analysis.compilation, module.Value(), offset, named);
    auto shown = symbol ? LspAppendHover(analysis.compilation, analysis.sources, named, value)
                        : LspAppendArgumentHover(analysis.compilation, analysis.sources,
                                                 module.Value(), offset, named.token, value);
    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    if (!shown.Value()) {
        return Respond(id, JsonValue());
    }

    if (symbol) {
        if (auto noted = LspAppendValidateNote(analysis.compilation, analysis.sources,
                                               module.Value(), named, value);
            !noted) {
            return noted;
        }
    }

    const SourceSpan span =
        analysis.compilation.ModuleTree(module.Value())->Tokens()[named.token].span;
    return Send([&](LspOut& out) noexcept {
        out.Key("id").Value(id).Key("result").Object().Key("contents").Object();
        out.Key("kind").Text("markdown").Key("value").Text(value.View()).End();
        out.Key("range").Object().Key("start").Position(LspPositionOf(file, span.begin));
        out.Key("end").Position(LspPositionOf(file, span.end)).End().End();
        return Result<void>::Success();
    });
}

Result<void> LspServer::Definition(JsonValue id, JsonValue params) noexcept {
    StringView uri;
    LspPosition position;
    if (!PositionParams(params, uri, position)) {
        return Fail(id, LspInvalidParams, LspPositionMessage);
    }

    auto module = ModuleOfUri(uri);
    if (!module) {
        return Result<void>::Failure(module.Error());
    }

    if (module.Value() == NoModule) {
        return Respond(id, JsonValue());
    }

    const LspAnalysis& analysis = *analysis_;
    const SourceFile& file =
        analysis.sources.Get(analysis.compilation.ModuleSource(module.Value()));
    LspNamed named;
    SourceId source;
    SourceSpan span;
    if (!LspNameAt(analysis.compilation, module.Value(), LspOffsetOf(file, position), named) ||
        !LspDefinition(analysis.compilation, named, source, span)) {
        return Respond(id, JsonValue());
    }

    String target(allocator_);
    auto made = UriOfSource(source.index, target);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (!made.Value()) {
        return Respond(id, JsonValue());
    }

    const SourceFile& destination = analysis.sources.Get(source);
    return Send([&](LspOut& out) noexcept {
        out.Key("id").Value(id).Key("result").Object().Key("uri").Text(target.View());
        out.Key("range").Object().Key("start").Position(LspPositionOf(destination, span.begin));
        out.Key("end").Position(LspPositionOf(destination, span.end)).End().End();
        return Result<void>::Success();
    });
}

Result<void> LspServer::Formatting(JsonValue id, JsonValue params) noexcept {
    const JsonValue document = params.IsObject() ? params.Find("textDocument") : JsonValue();
    const JsonValue uri =
        document.IsValid() && document.IsObject() ? document.Find("uri") : JsonValue();
    if (!uri.IsValid() || !uri.IsString()) {
        return Fail(id, LspInvalidParams, LspUriMessage);
    }

    // 열린 `.spark` 문서만(11.5절). 옵션은 받고 무시한다(단일 공식 서식).
    const LspDocument* open = FindDocument(uri.GetString());
    if (open == nullptr ||
        !open->key.View().EndsWith(LspSourceExtension, StringComparison::CaseSensitive)) {
        return Respond(id, JsonValue());
    }

    SourceSet sources(allocator_);
    DiagnosticList diagnostics(allocator_);
    auto added = sources.TryAdd(open->key.View(), open->text.View(), diagnostics);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    const SourceFile& file = sources.Get(added.Value());
    StringBuilder<LspJsonInlineBytes> formatted(allocator_);
    bool changed = false;
    if (file.IsUsable()) {
        auto done = FormatSource(allocator_, sources, added.Value(), diagnostics, formatted);
        if (!done) {
            return Result<void>::Failure(done.Error());
        }

        // BOM 뒤 내용과 비교한다(formatter는 BOM을 뗀다 — 편집 범위도 BOM 뒤부터다).
        const StringView content(file.Text().Data() + file.ContentBegin(),
                                 file.Text().ByteCount() - file.ContentBegin());
        changed = done.Value() && formatted.View() != content;
    }

    const LspPosition end = LspPositionOf(file, static_cast<uint32>(file.Text().ByteCount()));
    return Send([&](LspOut& out) noexcept {
        out.Key("id").Value(id).Key("result").Array();
        if (changed) {
            out.Object().Key("range").Object().Key("start").Position(LspPosition());
            out.Key("end").Position(end).End().Key("newText").Text(formatted.View()).End();
        }

        out.EndArray();
        return Result<void>::Success();
    });
}

Result<void> LspServer::Completion(JsonValue id, JsonValue params) noexcept {
    StringView uri;
    LspPosition position;
    if (!PositionParams(params, uri, position)) {
        return Fail(id, LspInvalidParams, LspPositionMessage);
    }

    // 열린 `.spark` 문서만(11.6절). 그 밖은 빈 목록이다.
    const LspDocument* open = FindDocument(uri);
    Array<LspCompletionItem> items(allocator_);
    UniquePtr<LspAnalysis> snapshot; // 후보 글자가 가리키는 컴파일(응답을 쓸 때까지 산다)
    bool incomplete = false;
    // 리터럴 인자 자리면 후보마다 [literalStart, literalEnd)를 이름으로 바꾸는 textEdit를 싣는다
    // (ScriptRuntime 24장 28.8절 h3-D2).
    bool literal = false;
    LspPosition literalStart;
    LspPosition literalEnd;
    if (open != nullptr && !open->key.IsEmpty() && analysis_ && analysis_->compiled &&
        open->key.View().EndsWith(LspSourceExtension, StringComparison::CaseSensitive)) {
        SourceSet sources(allocator_);
        DiagnosticList diagnostics(allocator_);
        auto added = sources.TryAdd(open->key.View(), open->text.View(), diagnostics);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        const SourceFile& file = sources.Get(added.Value());
        const uint32 offset = LspOffsetOf(file, position);
        auto inside = file.IsUsable()
                          ? LspInCommentOrString(allocator_, sources, added.Value(), offset)
                          : Result<bool>::Success(true);
        if (!inside) {
            return Result<void>::Failure(inside.Error());
        }

        // 커서 앞 식별자 글자(접두)는 그대로 두고 그 뒤에 구멍을 넣는다.
        const StringView text = open->text.View();
        uint32 begin = offset;
        while (begin > file.ContentBegin() && LspIsNameByte(text.Data()[begin - 1])) {
            --begin;
        }

        const StringView prefix(text.Data() + begin, offset - begin);
        const bool digit = !prefix.IsEmpty() && prefix.Data()[0] >= '0' && prefix.Data()[0] <= '9';
        if (inside.Value() && file.IsUsable()) {
            // 문자열 안: 검증 리터럴 인자면 그 이름 후보(h3-D1 — 원문 그대로 컴파일한다).
            auto made = UniquePtr<LspAnalysis>::TryMake(allocator_, allocator_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            snapshot = Move(made.Value());
            StringBuilder<LspLogInlineBytes> problem(allocator_);
            auto built = Build(*snapshot, open, text, CompilationStage::Types, problem);
            if (!built) {
                return Result<void>::Failure(built.Error());
            }

            const uint32 module =
                built.Value() ? ModuleOfKey(*snapshot, open->key.View()) : NoModule;
            Array<LspLiteralArgument> arguments(allocator_);
            if (module != NoModule) {
                if (auto collected = LspCollectLiteralArguments(
                        snapshot->compilation, snapshot->sources, module, arguments);
                    !collected) {
                    return collected;
                }
            }

            for (const LspLiteralArgument& argument : arguments) {
                if (offset < argument.contentBegin || offset > argument.contentEnd) {
                    continue;
                }

                // 사전 이름에는 escape·따옴표가 없다(접두에 있으면 후보가 없다).
                const StringView typed(text.Data() + argument.contentBegin,
                                       offset - argument.contentBegin);
                bool escaped = false;
                for (usize at = 0; at < typed.ByteCount(); ++at) {
                    escaped = escaped || typed.Data()[at] == '\\' || typed.Data()[at] == '"';
                }

                if (escaped) {
                    break;
                }

                auto collected = LspCollectLiteralCompletions(allocator_, snapshot->compilation,
                                                              module, argument, typed, items);
                if (!collected) {
                    return Result<void>::Failure(collected.Error());
                }

                incomplete = collected.Value();
                literal = true;
                literalStart = LspPositionOf(file, argument.contentBegin);
                literalEnd = LspPositionOf(file, offset);
                break;
            }
        } else if (!inside.Value() && !digit) {
            String content(allocator_);
            if (!content.TryAppend(StringView(text.Data(), offset)) ||
                !content.TryAppend(LspCompletionHole) ||
                !content.TryAppend(StringView(text.Data() + offset, text.ByteCount() - offset))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            auto made = UniquePtr<LspAnalysis>::TryMake(allocator_, allocator_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            snapshot = Move(made.Value());
            StringBuilder<LspLogInlineBytes> problem(allocator_);
            auto built = Build(*snapshot, open, content.View(), CompilationStage::Types, problem);
            if (!built) {
                return Result<void>::Failure(built.Error());
            }

            const uint32 module =
                built.Value() ? ModuleOfKey(*snapshot, open->key.View()) : NoModule;
            const SyntaxTree* tree =
                module == NoModule ? nullptr : snapshot->compilation.ModuleTree(module);
            uint32 hole = NoToken;
            for (uint32 at = 0; tree != nullptr && at < tree->Tokens().Size(); ++at) {
                const Token& token = tree->Tokens()[at];
                if (token.kind == TokenKind::Identifier && token.span.begin == begin &&
                    token.span.end >= offset + LspCompletionHole.ByteCount()) {
                    hole = at;
                }
            }

            if (hole != NoToken) {
                auto collected =
                    LspCollectCompletions(allocator_, snapshot->compilation, snapshot->sources,
                                          module, hole, prefix, items);
                if (!collected) {
                    return Result<void>::Failure(collected.Error());
                }

                incomplete = collected.Value();
            }
        }
    }

    // 항목마다 detail·sortText를 미리 만든다(Send 안에서 실패를 돌려주지 않게).
    Array<String> details(allocator_);
    Array<String> sorts(allocator_);
    for (const LspCompletionItem& item : items) {
        StringBuilder<LspLogInlineBytes> detail(allocator_);
        if (auto appended = LspAppendCompletionDetail(snapshot->compilation, item, detail);
            !appended) {
            return appended;
        }

        const char digit = static_cast<char>(LspSortDigitBase + item.rank);
        String sort(allocator_);
        String line(allocator_);
        if (!sort.TryAppend(StringView(&digit, 1)) || !sort.TryAppend(item.label) ||
            !line.TryAssign(detail.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (!details.TryPushBack(Move(line)) || !sorts.TryPushBack(Move(sort))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Send([&](LspOut& out) noexcept {
        out.Key("id").Value(id).Key("result").Object().Key("isIncomplete").Flag(incomplete);
        out.Key("items").Array();
        for (usize at = 0; at < items.Size(); ++at) {
            const LspCompletionItem& item = items[at];
            out.Object().Key("label").Text(item.label).Key("kind").Number(item.kind);
            out.Key("detail").Text(details[at].View()).Key("sortText").Text(sorts[at].View());
            if (!item.filterText.IsEmpty()) {
                out.Key("filterText").Text(item.filterText);
            }

            if (literal) {
                out.Key("filterText").Text(item.label).Key("textEdit").Object();
                out.Key("range").Object().Key("start").Position(literalStart);
                out.Key("end").Position(literalEnd).End();
                out.Key("newText").Text(item.label).End();
            }

            out.End();
        }

        out.EndArray().End();
        return Result<void>::Success();
    });
}

Result<void> LspServer::CodeAction(JsonValue id, JsonValue params) noexcept {
    const JsonValue document = params.IsObject() ? params.Find("textDocument") : JsonValue();
    const JsonValue uri =
        document.IsValid() && document.IsObject() ? document.Find("uri") : JsonValue();
    const JsonValue range = params.IsObject() ? params.Find("range") : JsonValue();
    LspPosition start;
    LspPosition end;
    if (!uri.IsValid() || !uri.IsString() || !range.IsValid() || !range.IsObject() ||
        !PositionOf(range.Find("start"), start) || !PositionOf(range.Find("end"), end)) {
        return Fail(id, LspInvalidParams, LspRangeMessage);
    }

    // `context.only`가 quickfix를 담지 않으면 빈 목록(11.7절). kind는 `.`으로 나뉜 계층이라
    // `quickfix`·그 앞 계층(빈 글자 — 모든 kind)이 담는다.
    const JsonValue context = params.Find("context");
    const JsonValue only =
        context.IsValid() && context.IsObject() ? context.Find("only") : JsonValue();
    bool wanted = true;
    if (only.IsValid() && only.IsArray()) {
        wanted = false;
        for (usize at = 0; at < only.Size(); ++at) {
            const StringView kind = only.At(at).IsString() ? only.At(at).GetString() : "-";
            wanted = wanted || kind.IsEmpty() || kind == LspQuickFixKind;
        }
    }

    // 열린 `.spark` 문서의 마지막 분석 진단 중 범위와 겹치는 것(빈 범위면 그 자리를 담는 것).
    const LspDocument* open = FindDocument(uri.GetString());
    auto module = ModuleOfUri(uri.GetString());
    if (!module) {
        return Result<void>::Failure(module.Error());
    }

    struct Entry {
        const Diagnostic* diagnostic = nullptr;
        usize firstFix = 0;
        usize fixCount = 0;
    };

    Array<Entry> entries(allocator_);
    Array<LspFix> fixes(allocator_);
    const SourceFile* file = nullptr;
    if (wanted && open != nullptr && module.Value() != NoModule &&
        open->key.View().EndsWith(LspSourceExtension, StringComparison::CaseSensitive)) {
        const LspAnalysis& analysis = *analysis_;
        const SourceId source = analysis.compilation.ModuleSource(module.Value());
        file = &analysis.sources.Get(source);
        uint32 begin = LspOffsetOf(*file, start);
        uint32 last = LspOffsetOf(*file, end);
        if (begin > last) {
            const uint32 swap = begin;
            begin = last;
            last = swap;
        }

        for (const Diagnostic& diagnostic : analysis.diagnostics.View()) {
            // 빈 범위는 그 자리를 담거나 경계에 닿는 진단, 아닌 범위는 반열린 구간으로 겹치는 진단.
            const SourceSpan span = diagnostic.Span();
            const bool overlaps = begin == last ? span.begin <= begin && begin <= span.end
                                                : span.begin < last && begin < span.end;
            if (diagnostic.Source().index != source.index || !diagnostic.HasSpan() || !overlaps) {
                continue;
            }

            Entry entry;
            entry.diagnostic = &diagnostic;
            entry.firstFix = fixes.Size();
            if (auto collected = LspCollectFixes(allocator_, analysis.compilation, analysis.sources,
                                                 module.Value(), diagnostic, fixes);
                !collected) {
                return collected;
            }

            entry.fixCount = fixes.Size() - entry.firstFix;
            if (entry.fixCount != 0) {
                if (auto pushed = entries.TryPushBack(entry); !pushed) {
                    return pushed;
                }
            }
        }

        // 태그 redirect의 옛 이름은 진단 없는 수정이다(ScriptRuntime 24장 28.8절 h3-D3).
        const usize redirectFirst = fixes.Size();
        if (auto collected =
                LspCollectRedirectFixes(allocator_, analysis.compilation, analysis.sources,
                                        module.Value(), begin, last, fixes);
            !collected) {
            return collected;
        }

        for (usize at = redirectFirst; at < fixes.Size(); ++at) {
            Entry entry;
            entry.firstFix = at;
            entry.fixCount = 1;
            if (auto pushed = entries.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }
    }

    return Send([&](LspOut& out) noexcept {
        out.Key("id").Value(id).Key("result").Array();
        for (const Entry& entry : entries) {
            for (usize at = entry.firstFix; at < entry.firstFix + entry.fixCount; ++at) {
                const LspFix& fix = fixes[at];
                out.Object().Key("title").Text(fix.title.View()).Key("kind").Text(LspQuickFixKind);
                if (entry.diagnostic != nullptr) {
                    out.Key("diagnostics").Array();
                    if (auto appended = AppendDiagnostic(out, *file, *entry.diagnostic);
                        !appended) {
                        return appended;
                    }

                    out.EndArray();
                }

                out.Key("isPreferred").Flag(entry.fixCount == 1);
                out.Key("edit").Object().Key("changes").Object().Key(uri.GetString()).Array();
                out.Object().Key("range").Object();
                out.Key("start").Position(LspPositionOf(*file, fix.begin));
                out.Key("end").Position(LspPositionOf(*file, fix.end)).End();
                out.Key("newText").Text(fix.text.View()).End();
                out.EndArray().End().End().End();
            }
        }

        out.EndArray();
        return Result<void>::Success();
    });
}

Result<bool> LspLevelScriptCompiler::Compile(StringView text, LevelScriptCompiled& out,
                                             StringBuilderBase& problem) noexcept {
    analysis_.Reset();
    auto made = UniquePtr<LspAnalysis>::TryMake(server_.allocator_, server_.allocator_);
    if (!made) {
        return Result<bool>::Failure(made.Error());
    }

    analysis_ = Move(made.Value());
    auto built = server_.Build(*analysis_, &document_, text, CompilationStage::Rules, problem);
    if (!built || !built.Value()) {
        return built;
    }

    out.compilation = &analysis_->compilation;
    out.sources = &analysis_->sources;
    out.diagnostics = &analysis_->diagnostics;
    out.module = LspServer::ModuleOfKey(*analysis_, document_.key.View());
    return Result<bool>::Success(true);
}

// `sparks/levelScript/addReference`·`addEvent`다(Docs/Design/SparksLevelScriptCommands.ko.md 2절).
// 편집을 답으로만 돌려준다(적용·저장은 클라이언트).
Result<void> LspServer::EditLevelScript(JsonValue id, JsonValue params, bool event) noexcept {
    // 값이 있으면 문자열이어야 한다. 없는 값은 빈 글자다.
    bool valid = params.IsValid() && params.IsObject();
    auto text = [&valid](JsonValue object, StringView key) noexcept {
        const JsonValue value = object.Find(key);
        if (!value.IsValid()) {
            return StringView();
        }

        valid = valid && value.IsString();
        return value.IsString() ? value.GetString() : StringView();
    };

    StringView uri;
    LevelScriptEditRequest request;
    if (valid) {
        uri = text(params, "uri");
        request.className = text(params, "class");
        const JsonValue reference = event ? params.Find("reference") : params;
        if (reference.IsValid()) {
            valid = valid && reference.IsObject();
            if (reference.IsObject()) {
                request.reference.name = text(reference, "name");
                request.reference.type = text(reference, "type");
                request.reference.module = text(reference, "import");
                valid =
                    valid && !request.reference.name.IsEmpty() && !request.reference.type.IsEmpty();
            }
        }

        if (event) {
            request.field = text(params, "field");
            request.event = text(params, "event");
            valid = valid && !request.field.IsEmpty() && !request.event.IsEmpty();
        }
    }

    if (!valid || uri.IsEmpty() || request.className.IsEmpty()) {
        return Fail(id, LspInvalidParams,
                    event ? StringView("the request needs 'uri', 'class', 'field' and 'event'")
                          : StringView("the request needs 'uri', 'class', 'name' and 'type'"));
    }

    const LspDocument* open = FindDocument(uri);
    if (open == nullptr ||
        !open->key.View().EndsWith(LspSourceExtension, StringComparison::CaseSensitive)) {
        return Fail(id, LspRequestFailed, "The level script is not open in the editor.");
    }

    if (roots_.IsEmpty()) {
        return Fail(id, LspRequestFailed, "No workspace folder is open.");
    }

    LspLevelScriptCompiler compiler(*this, *open);
    LevelScriptEdit edit(allocator_);
    auto planned = PlanLevelScriptEdit(allocator_, compiler, open->text.View(), request, edit);
    if (!planned) {
        return Result<void>::Failure(planned.Error());
    }

    if (!planned.Value()) {
        return Fail(id, LspRequestFailed, edit.problem.View());
    }

    // 편집 위치는 편집 전 원문, 커서는 편집한 원문 기준이다.
    SourceSet sources(allocator_);
    DiagnosticList diagnostics(allocator_);
    auto before = sources.TryAdd(open->key.View(), open->text.View(), diagnostics);
    auto after = sources.TryAdd(open->key.View(), edit.text.View(), diagnostics);
    if (!before || !after) {
        return Result<void>::Failure(!before ? before.Error() : after.Error());
    }

    return Send([&](LspOut& out) noexcept {
        out.Key("id").Value(id).Key("result").Object();
        out.Key("version").Number(open->version).Key("edits").Array();
        for (const LevelScriptInsertion& insertion : edit.insertions) {
            const LspPosition at = LspPositionOf(sources.Get(before.Value()), insertion.at);
            out.Object().Key("range").Object().Key("start").Position(at);
            out.Key("end").Position(at).End();
            out.Key("newText").Text(insertion.text.View()).End();
        }

        out.EndArray().Key("cursor");
        out.Position(LspPositionOf(sources.Get(after.Value()), edit.cursor)).End();
        return Result<void>::Success();
    });
}

Result<bool> LspServer::Handle(StringView body) noexcept {
    JsonDocument document(allocator_);
    const JsonError error = document.Parse(body);
    if (error.code == JsonErrorCode::OutOfMemory) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    auto done = [](Result<void> result) noexcept {
        return result ? Result<bool>::Success(true) : Result<bool>::Failure(result.Error());
    };
    if (!error.Succeeded()) {
        return done(Fail(JsonValue(), LspParseError, "the message is not JSON"));
    }

    const JsonValue root = document.Root();
    const JsonValue method = root.IsObject() ? root.Find("method") : JsonValue();
    const JsonValue id = root.IsObject() ? root.Find("id") : JsonValue();
    const bool validId = id.IsValid() && (id.IsString() || id.IsNumber());
    if (root.IsObject() && !method.IsValid() && id.IsValid() &&
        (root.Find("result").IsValid() || root.Find("error").IsValid())) {
        return Result<bool>::Success(true); // 클라이언트 응답(서버는 요청을 보내지 않는다)
    }

    if (!root.IsObject() || !method.IsValid() || !method.IsString() || (id.IsValid() && !validId)) {
        return done(Fail(validId ? id : JsonValue(), LspInvalidRequest,
                         "the message is not a JSON-RPC request or notification"));
    }

    const StringView name = method.GetString();
    const JsonValue params = root.Find("params");
    const bool request = id.IsValid();
    if (!request) {
        if (name == "exit") {
            return Result<bool>::Success(false);
        }

        if (!initialized_ || shutdown_) {
            return Result<bool>::Success(true);
        }

        if (name == "initialized") {
            return done(Analyze());
        }

        if (name == "textDocument/didOpen") {
            return done(Opened(params));
        }

        if (name == "textDocument/didChange") {
            return done(Changed(params));
        }

        if (name == "textDocument/didClose") {
            return done(Closed(params));
        }

        if (name == "workspace/didChangeWatchedFiles") {
            return done(WatchedFilesChanged(params));
        }

        return Result<bool>::Success(true); // 모르는 알림·`$/` 알림은 무시한다
    }

    if (name == "initialize") {
        return done(Initialize(id, params));
    }

    if (!initialized_) {
        return done(Fail(id, LspServerNotInitialized, "the server is not initialized"));
    }

    if (shutdown_) {
        return done(Fail(id, LspInvalidRequest, "the server is shutting down"));
    }

    if (name == "shutdown") {
        shutdown_ = true;
        return done(Respond(id, JsonValue()));
    }

    if (name == "textDocument/semanticTokens/full") {
        return done(SemanticTokens(id, params));
    }

    if (name == "textDocument/hover") {
        return done(Hover(id, params));
    }

    if (name == "textDocument/definition") {
        return done(Definition(id, params));
    }

    if (name == "textDocument/formatting") {
        return done(Formatting(id, params));
    }

    if (name == "textDocument/completion") {
        return done(Completion(id, params));
    }

    if (name == "textDocument/codeAction") {
        return done(CodeAction(id, params));
    }

    if (name == "sparks/levelScript/addReference") {
        return done(EditLevelScript(id, params, false));
    }

    if (name == "sparks/levelScript/addEvent") {
        return done(EditLevelScript(id, params, true));
    }

    return done(Fail(id, LspMethodNotFound, "the method is not supported"));
}

} // namespace

int32 RunLanguageServer(Allocator& allocator, platform::FileSystem& files,
                        Span<const StringView> arguments, MessageChannel& channel) noexcept {
    Array<StringView> schemas(allocator);
    for (usize at = 0; at < arguments.Size(); ++at) {
        if (arguments[at] == "--stdio") {
            continue;
        }

        if (arguments[at] == "--schema" && at + 1 < arguments.Size()) {
            if (!schemas.TryPushBack(arguments[++at])) {
                return LspExitError;
            }

            continue;
        }

        StringBuilder<LspLogInlineBytes> text(allocator);
        text.AppendFormat("{}: unknown argument '{}'\n", LspServerName, arguments[at]);
        text.Append(LspUsage);
        if (!text.HasFailed()) {
            channel.Log(text.View());
        }

        return LspExitUsage;
    }

    LspServer server(allocator, files, channel, schemas.View());
    if (server.RanOutOfMemory()) {
        return LspExitError;
    }

    LspReader reader(allocator);
    for (;;) {
        StringView body;
        StringView problem;
        auto frame = reader.Next(channel, body, problem);
        if (!frame) {
            return LspExitError;
        }

        if (frame.Value() != LspFrame::Message) {
            StringBuilder<LspLogInlineBytes> text(allocator);
            text.AppendFormat("{}: {}\n", LspServerName,
                              frame.Value() == LspFrame::End ? StringView("the input ended "
                                                                          "without 'exit'")
                                                             : problem);
            if (!text.HasFailed()) {
                channel.Log(text.View());
            }

            return LspExitUnclean;
        }

        auto handled = server.Handle(body);
        if (!handled) {
            return LspExitError;
        }

        if (!handled.Value()) {
            return server.ExitCode();
        }
    }
}

} // namespace rocks::sparks::tools
