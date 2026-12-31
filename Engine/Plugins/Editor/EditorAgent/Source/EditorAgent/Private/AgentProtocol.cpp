#include "AgentProtocol.h"

#include "EditorAgentLog.h"

#include <Core/Build/BuildInfo.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

namespace {

constexpr int32 RpcParseError = -32700;
constexpr int32 RpcInvalidRequest = -32600;
constexpr int32 RpcMethodNotFound = -32601;
constexpr int32 RpcInvalidParams = -32602;
constexpr int32 RpcUnsupportedVersion = -32022;

constexpr StringView AgentServerName = "rocks-strata";
constexpr StringView MetaVersionKey = "io.modelcontextprotocol/protocolVersion";
constexpr StringView MetaServerInfoKey = "io.modelcontextprotocol/serverInfo";

// 도구 목록은 플러그인과 함께만 바뀐다.
constexpr int64 ToolListLifetimeMilliseconds = 3'600'000;

} // namespace

// JSON-RPC 요청 하나다.
struct AgentProtocol::Request {
    JsonValue id;
    StringView method;
    JsonValue params;
    // 요청마다 판을 싣는 세대인지다.
    bool modern = false;
};

// 답 한 줄을 쓰는 쪽이다. JsonWriter가 첫 오류를 기억하므로 쓰기 하나하나는 보지 않고 Finish에서
// 한 번 본다.
class AgentProtocol::Reply {
public:
    explicit Reply(StringBuilderBase& out) noexcept
        : writer_(out, JsonWriterOptions{.compact = true}) {
    }

    void Begin() noexcept {
        static_cast<void>(writer_.BeginObject());
    }

    void Begin(StringView key) noexcept {
        Key(key);
        Begin();
    }

    void BeginList(StringView key) noexcept {
        Key(key);
        static_cast<void>(writer_.BeginArray());
    }

    void EndList() noexcept {
        static_cast<void>(writer_.EndArray());
    }

    void End() noexcept {
        static_cast<void>(writer_.EndObject());
    }

    void Text(StringView value) noexcept {
        static_cast<void>(writer_.String(value));
    }

    void Text(StringView key, StringView value) noexcept {
        Key(key);
        Text(value);
    }

    void Number(StringView key, int64 value) noexcept {
        Key(key);
        static_cast<void>(writer_.Int64(value));
    }

    void Flag(StringView key, bool value) noexcept {
        Key(key);
        static_cast<void>(writer_.Bool(value));
    }

    void Value(StringView key, JsonValue value) noexcept {
        Key(key);
        static_cast<void>(value.IsValid() ? writer_.Value(value) : writer_.Null());
    }

    // 답의 머리(`{"jsonrpc":"2.0","id":…`)를 쓴다. id가 없으면 null이다.
    void Open(JsonValue id) noexcept {
        Begin();
        Text("jsonrpc", "2.0");
        Value("id", id);
    }

    // 결과 객체를 연다. 두 세대가 함께 읽는다: 옛 세대는 resultType을 모르는 값으로 넘긴다.
    void OpenResult() noexcept {
        Begin("result");
        Text("resultType", "complete");
    }

    // 오류 객체를 연다. 이어서 Begin("data")를 쓸 수 있다.
    void OpenError(int32 code, StringView message) noexcept {
        Begin("error");
        Number("code", code);
        Text("message", message);
    }

    void Error(int32 code, StringView message) noexcept {
        OpenError(code, message);
        End();
    }

    void ServerInfo(StringView key) noexcept {
        char version[EngineVersion::TextBytes];
        const usize bytes = build::CurrentEngineVersion().ToChars(version);
        Begin(key);
        Text("name", AgentServerName);
        Text("version", StringView(version, bytes));
        End();
    }

    // 답을 닫는다. 쓰는 동안의 첫 오류를 돌려준다.
    Result<void> Close() noexcept {
        End();
        return writer_.Finish();
    }

private:
    void Key(StringView key) noexcept {
        static_cast<void>(writer_.Key(key));
    }

    JsonWriter writer_;
};

AgentProtocol::AgentProtocol(Allocator& allocator, AgentToolHost& host) noexcept
    : allocator_(allocator), host_(host) {
}

bool AgentProtocol::Handle(uint64 connection, StringView message,
                           StringBuilderBase& answer) noexcept {
    answer.Clear();
    StringBuilder<1024> line(allocator_);
    Reply reply(line);
    JsonDocument document(allocator_);
    const JsonError parsed = document.Parse(message);
    const JsonValue root = document.Root();
    if (!parsed.Succeeded()) {
        reply.Open({});
        reply.Error(RpcParseError, JsonErrorMessage(parsed.code));
    } else if (!root.IsObject() || !root.Find("method").IsString()) {
        // 이 서버는 요청을 보내지 않으므로 method가 없는 메시지(답)는 올 일이 없다.
        reply.Open({});
        reply.Error(RpcInvalidRequest, "Expected one JSON-RPC request object");
    } else {
        Request request;
        request.id = root.Find("id");
        request.method = root.Find("method").GetString();
        request.params = root.Find("params");
        if (!request.id.IsValid()) {
            // 알림이다. 모든 호출이 그 자리에서 끝나므로 취소 알림도 할 일이 없다.
            return false;
        }

        reply.Open(request.id);
        Dispatch(connection, request, reply);
    }

    auto closed = reply.Close();
    if (closed) {
        // JsonWriter는 문서 끝에 줄바꿈을 붙인다. 줄을 나누는 것은 보내는 쪽(AgentServer::Send)이라
        // 여기서는 뗀다. 두면 답마다 빈 줄이 하나 더 나간다.
        closed = answer.TryAppend(line.View().SliceBytes(0, line.ByteCount() - 1));
    }

    if (!closed) {
        Log::Error(LogEditorAgent, "The answer to agent {Agent} could not be written ({Error})",
                   connection, ErrorCodeName(closed.Error()));
        return false;
    }

    return true;
}

void AgentProtocol::Dispatch(uint64 connection, const Request& request, Reply& reply) noexcept {
    Request current = request;
    if (request.params.IsValid() && !request.params.IsObject()) {
        reply.Error(RpcInvalidParams, "params must be an object");
        return;
    }

    const JsonValue meta = request.params.IsValid() ? request.params.Find("_meta") : JsonValue();
    const JsonValue version =
        meta.IsValid() && meta.IsObject() ? meta.Find(MetaVersionKey) : JsonValue();
    if (version.IsValid() && version.IsString()) {
        current.modern = true;
        if (version.GetString() != AgentModernVersion) {
            reply.OpenError(RpcUnsupportedVersion, "Unsupported protocol version");
            reply.Begin("data");
            reply.BeginList("supported");
            reply.Text(AgentModernVersion);
            reply.EndList();
            reply.Text("requested", version.GetString());
            reply.End();
            reply.End();
            return;
        }
    }

    if (request.method == "tools/call") {
        CallTool(connection, current, reply);
    } else if (request.method == "tools/list") {
        ListTools(current, reply);
    } else if (request.method == "server/discover") {
        Discover(connection, reply);
    } else if (request.method == "initialize" && !current.modern) {
        Initialize(connection, current, reply);
    } else if (request.method == "ping" && !current.modern) {
        reply.Begin("result");
        reply.End();
    } else {
        reply.Error(RpcMethodNotFound, "Method not found");
    }
}

void AgentProtocol::WriteInstructions(uint64 connection, Reply& reply) noexcept {
    StringBuilder<2048> text(allocator_);
    host_.WriteInstructions(connection, text);
    reply.Text("instructions", text.View());
}

void AgentProtocol::Initialize(uint64 connection, const Request& request, Reply& reply) noexcept {
    // 아는 판이면 그대로, 모르는 판이면 가장 새 판으로 답한다. 맞지 않으면 클라이언트가 끊는다.
    StringView agreed = AgentLegacyVersions[0];
    const JsonValue wanted =
        request.params.IsValid() ? request.params.Find("protocolVersion") : JsonValue();
    for (const StringView known : AgentLegacyVersions) {
        if (wanted.IsValid() && wanted.IsString() && wanted.GetString() == known) {
            agreed = known;
        }
    }

    reply.Begin("result");
    reply.Text("protocolVersion", agreed);
    reply.Begin("capabilities");
    reply.Begin("tools");
    reply.End();
    reply.End();
    reply.ServerInfo("serverInfo");
    WriteInstructions(connection, reply);
    reply.End();
}

void AgentProtocol::Discover(uint64 connection, Reply& reply) noexcept {
    reply.OpenResult();
    reply.BeginList("supportedVersions");
    reply.Text(AgentModernVersion);
    reply.EndList();
    reply.Begin("capabilities");
    reply.Begin("tools");
    reply.End();
    reply.End();
    reply.Begin("_meta");
    reply.ServerInfo(MetaServerInfoKey);
    reply.End();
    WriteInstructions(connection, reply);
    // 안내 글에 지금 상태가 들어 있으므로 저장해 두고 쓰면 안 된다.
    reply.Number("ttlMs", 0);
    reply.Text("cacheScope", "private");
    reply.End();
}

void AgentProtocol::ListTools(const Request& request, Reply& reply) noexcept {
    reply.OpenResult();
    reply.BeginList("tools");
    for (const AgentTool& tool : host_.Tools()) {
        // 도구의 인자 스키마는 상수라 늘 읽힌다(시험이 모든 도구를 본다).
        JsonDocument schema(allocator_);
        static_cast<void>(schema.Parse(tool.schema));
        reply.Begin();
        reply.Text("name", tool.name);
        reply.Text("description", tool.description);
        reply.Value("inputSchema", schema.Root());
        if (tool.readOnly) {
            reply.Begin("annotations");
            reply.Flag("readOnlyHint", true);
            reply.End();
        }

        reply.End();
    }

    reply.EndList();
    if (request.modern) {
        reply.Number("ttlMs", ToolListLifetimeMilliseconds);
        reply.Text("cacheScope", "public");
    }

    reply.End();
}

void AgentProtocol::CallTool(uint64 connection, const Request& request, Reply& reply) noexcept {
    const JsonValue name = request.params.IsValid() ? request.params.Find("name") : JsonValue();
    if (!name.IsValid() || !name.IsString()) {
        reply.Error(RpcInvalidParams, "tools/call needs a tool name");
        return;
    }

    const JsonValue arguments = request.params.Find("arguments");
    if (arguments.IsValid() && !arguments.IsObject()) {
        reply.Error(RpcInvalidParams, "arguments must be an object");
        return;
    }

    StringBuilder<4096> text(allocator_);
    const AgentCallStatus status = host_.Call(connection, name.GetString(), arguments, text);
    if (status == AgentCallStatus::UnknownTool) {
        reply.Error(RpcInvalidParams, "Unknown tool");
        return;
    }

    const bool failed = status == AgentCallStatus::Failed || text.HasFailed();
    reply.OpenResult();
    reply.BeginList("content");
    reply.Begin();
    reply.Text("type", "text");
    reply.Text("text", text.HasFailed() ? StringView("The editor ran out of memory") : text.View());
    reply.End();
    reply.EndList();
    if (failed) {
        reply.Flag("isError", true);
    }

    reply.End();
}

} // namespace rocks::editor
