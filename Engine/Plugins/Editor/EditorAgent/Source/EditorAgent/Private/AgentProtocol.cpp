#include "AgentProtocol.h"

#include "AgentChatJson.h"
#include "EditorAgentLog.h"

#include <Core/Build/BuildInfo.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/Base64.h>
#include <Core/Move.h>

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

// Claude Code가 부름을 대화에 알릴 때 쓴 ID를 싣는 자리다.
constexpr StringView MetaToolUseKey = "claudecode/toolUseId";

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
    : allocator_(allocator), host_(host), pending_(allocator) {
}

AgentProtocol::Outcome AgentProtocol::Handle(uint64 connection, StringView message,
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
            return Notified(connection, request) ? Outcome::Silent : Outcome::Refused;
        }

        reply.Open(request.id);
        if (!Dispatch(connection, request, reply)) {
            return Outcome::Silent;
        }
    }

    return Close(connection, reply, line, answer) ? Outcome::Answered : Outcome::Silent;
}

bool AgentProtocol::Close(uint64 connection, Reply& reply, const StringBuilderBase& line,
                          StringBuilderBase& answer) noexcept {
    auto closed = reply.Close();
    if (closed) {
        // JsonWriter는 문서 끝에 줄바꿈을 붙인다. 줄을 나누는 것은 보내는 쪽(AgentServer::Send)이라
        // 여기서는 뗀다. 두면 답마다 빈 줄이 하나 더 나간다.
        closed = answer.TryAppend(line.View().SliceBytes(0, line.ByteCount() - 1));
    }

    if (!closed) {
        Log::Error(LogEditorAgent, "The answer to agent {Agent} could not be written ({Error})",
                   connection, ErrorCodeName(closed.Error()));
    }

    return static_cast<bool>(closed);
}

bool AgentProtocol::Notified(uint64 connection, const Request& request) noexcept {
    const JsonValue params = request.params.IsObject() ? request.params : JsonValue();
    if (request.method == "rocks/chat") {
        const JsonValue token = params.IsValid() ? params.Find("token") : JsonValue();
        return host_.Identify(connection, AgentChatTextOf(token));
    }

    if (request.method == "notifications/cancelled" && params.IsValid()) {
        Cancel(connection, params);
    }

    return true;
}

void AgentProtocol::Cancel(uint64 connection, JsonValue params) noexcept {
    String id(allocator_);
    const JsonValue given = params.Find("requestId");
    if (!given.IsValid() || !AgentChatWriteExact(given, id)) {
        return;
    }

    for (usize index = 0; index < pending_.Size(); ++index) {
        if (pending_[index].connection == connection && pending_[index].id.View() == id.View()) {
            const uint64 ticket = pending_[index].ticket;
            // 범위가 맞으므로 실패하지 않는다.
            static_cast<void>(pending_.TryRemoveAt(index));
            host_.Cancel(ticket);
            return;
        }
    }
}

void AgentProtocol::Forget(uint64 connection) noexcept {
    for (usize index = pending_.Size(); index > 0; --index) {
        if (pending_[index - 1].connection == connection) {
            const uint64 ticket = pending_[index - 1].ticket;
            static_cast<void>(pending_.TryRemoveAt(index - 1));
            host_.Cancel(ticket);
        }
    }
}

bool AgentProtocol::Finish(const AgentFinishedCall& call, uint64& connection,
                           StringBuilderBase& answer) noexcept {
    answer.Clear();
    usize index = 0;
    while (index < pending_.Size() && pending_[index].ticket != call.ticket) {
        ++index;
    }

    if (index == pending_.Size()) {
        return false;
    }

    const Pending pending = Move(pending_[index]);
    static_cast<void>(pending_.TryRemoveAt(index));
    connection = pending.connection;
    // 이 서버가 받았던 ID라 늘 읽힌다.
    JsonDocument id(allocator_);
    static_cast<void>(id.Parse(pending.id.View()));
    Array<char> image(allocator_);
    if (!call.image.IsEmpty()) {
        const auto size = Base64EncodedSize(call.image.Size());
        Result<usize> encoded = Result<usize>::Failure(ErrorCode::OutOfMemory);
        if (size && image.TryResize(size.Value())) {
            encoded = TryBase64Encode(call.image.View(), Span<char>(image.Data(), image.Size()));
        }

        if (!encoded) {
            // 글만 보낸다.
            image.Clear();
        }
    }

    StringBuilder<1024> line(allocator_);
    Reply reply(line);
    reply.Open(id.Root());
    WriteCallResult(reply, call.failed, call.text.View(),
                    StringView(image.Data(), image.Size()));
    return Close(connection, reply, line, answer);
}

bool AgentProtocol::Dispatch(uint64 connection, const Request& request, Reply& reply) noexcept {
    Request current = request;
    if (request.params.IsValid() && !request.params.IsObject()) {
        reply.Error(RpcInvalidParams, "params must be an object");
        return true;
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
            return true;
        }
    }

    if (request.method == "tools/call") {
        return CallTool(connection, current, reply);
    }

    if (request.method == "tools/list") {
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

    return true;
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
        if (tool.effect == AgentToolEffect::Reads) {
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

void AgentProtocol::WriteCallResult(Reply& reply, bool failed, StringView text,
                                    StringView image) noexcept {
    reply.OpenResult();
    reply.BeginList("content");
    if (!text.IsEmpty() || image.IsEmpty()) {
        reply.Begin();
        reply.Text("type", "text");
        reply.Text("text", text);
        reply.End();
    }

    if (!image.IsEmpty()) {
        reply.Begin();
        reply.Text("type", "image");
        reply.Text("data", image);
        reply.Text("mimeType", "image/png");
        reply.End();
    }

    reply.EndList();
    if (failed) {
        reply.Flag("isError", true);
    }

    reply.End();
}

bool AgentProtocol::CallTool(uint64 connection, const Request& request, Reply& reply) noexcept {
    const JsonValue name = request.params.IsValid() ? request.params.Find("name") : JsonValue();
    if (!name.IsValid() || !name.IsString()) {
        reply.Error(RpcInvalidParams, "tools/call needs a tool name");
        return true;
    }

    const JsonValue arguments = request.params.Find("arguments");
    if (arguments.IsValid() && !arguments.IsObject()) {
        reply.Error(RpcInvalidParams, "arguments must be an object");
        return true;
    }

    // 부르는 사이에 답이 올 수 있으므로 자리를 먼저 잡는다.
    Pending pending(allocator_);
    pending.connection = connection;
    pending.ticket = ++lastTicket_;
    const uint64 ticket = pending.ticket;
    Result<void> kept = AgentChatWriteExact(request.id, pending.id);
    if (kept) {
        kept = pending_.TryPushBack(Move(pending));
    }

    if (!kept) {
        WriteCallResult(reply, true, "The editor ran out of memory", {});
        return true;
    }

    const JsonValue meta = request.params.Find("_meta");
    const JsonValue toolUse = meta.IsObject() ? meta.Find(MetaToolUseKey) : JsonValue();
    StringBuilder<4096> text(allocator_);
    const AgentCallStatus status = host_.Call({.connection = connection,
                                               .ticket = ticket,
                                               .name = name.GetString(),
                                               .arguments = arguments,
                                               .toolUse = AgentChatTextOf(toolUse)},
                                              text);
    if (status == AgentCallStatus::Deferred) {
        return false;
    }

    for (usize index = pending_.Size(); index > 0; --index) {
        if (pending_[index - 1].ticket == ticket) {
            static_cast<void>(pending_.TryRemoveAt(index - 1));
            break;
        }
    }

    if (status == AgentCallStatus::UnknownTool) {
        reply.Error(RpcInvalidParams, "Unknown tool");
        return true;
    }

    WriteCallResult(reply, status == AgentCallStatus::Failed || text.HasFailed(),
                    text.HasFailed() ? StringView("The editor ran out of memory") : text.View(),
                    {});
    return true;
}

} // namespace rocks::editor
