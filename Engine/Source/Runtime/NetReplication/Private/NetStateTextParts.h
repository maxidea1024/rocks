#pragma once

#include <NetReplication/NetSchema.h>
#include <NetReplication/NetScopeHistory.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateText.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

namespace rocks::net {

inline constexpr double NanosecondsPerSecond = 1e9;

inline const char* YesNo(bool value) noexcept {
    return value ? "yes" : "no";
}

// 권한 쪽의 연결 번호를 사람에게 보일 번호로 바꾼다.
inline uint32 ShownConnection(const NetObjectTextOptions& options, uint32 connection) noexcept {
    const bool listed = connection != 0 && connection <= options.shownConnections.Size() &&
                        options.shownConnections[connection - 1] != 0;
    return listed ? options.shownConnections[connection - 1] : connection;
}

// 따옴표로 묶은 필터의 이름이다. 이름이 없으면 ""다.
void AppendFilterName(StringBuilderBase& out, ObjectRegistry& registry, Name name) noexcept;

// 필터나 우선순위를 묻는 중에 부른 진단의 답이다.
inline constexpr StringView NetJudgingText =
    "the server is choosing what to send; ask again after this pass\n";

StringView RecordStateName(NetRecordState state) noexcept;

// "left 12 passes ago: its cell is not loaded there"다. revision은 지금의 패스다.
void AppendScopeChange(StringBuilderBase& out, const NetScopeChange& change,
                       uint32 revision) noexcept;

// 모든 필드의 값을 가장 많이 쓸 때의 bit 수다. NetDelta 필드의 단위 mask도 센다.
ROCKS_NETREPLICATION_API uint64 MostBits(const NetSchema& schema) noexcept;

// 문자 하나를 escape해 붙인다. quote는 글을 묶은 따옴표다.
void AppendEscaped(StringBuilderBase& out, char32_t point, char32_t quote) noexcept;

// 마디 하나의 값을 글로 쓴다. 앞의 상태가 없어도 되는 값 하나짜리만 준다. cell은 그 마디의 칸이다.
// 부동소수점 환경은 부르는 쪽이 정한다(WithExactReals).
void DescribeNodeValue(const NetValueNode& node, const uint8* cell,
                       StringBuilderBase& out) noexcept;

// 부분의 이름이다: "Door", 실행 중에 더했으면 "DoorHandle (added #1)", schema가 물려받은 타입의
// 것이면 "DoorHandle (added #1) as Component". type은 실제 타입이고 schema의 것과 같으면 null이다.
void AppendPartName(StringBuilderBase& out, TypeRegistry& types, StringView schema, uint32 serial,
                    TypeId type) noexcept;

// net.dump_state가 쓰는 부분 하나다. 양쪽이 같은 함수로 써야 글이 같다.
struct NetStatePart {
    usize number = 0;
    uint32 serial = 0;
    TypeId type{};
    const NetSchema* schema = nullptr;
    Span<const uint8> state{};
    // 이 연결이 가졌어야 하는 필드다.
    NetFieldMask fields{};
    // 그 가운데 값 대신 "(initial only)"를 쓸 것이다.
    NetFieldMask initial{};
    NetAudience audience = NetAudience::Observer;
    NetReferenceCodec* references = nullptr;
};

// 레벨에 놓인 그대로라 값이 가지 않은 객체의, 부분 대신 적는 줄이다.
inline constexpr StringView StateAsPlaced = "  as placed\n";

void AppendStateObject(StringBuilderBase& out, NetObjectId id, StringView schema, bool owned,
                       bool controlling) noexcept;
void AppendStatePart(StringBuilderBase& out, const NetStatePart& part) noexcept;

// 괄호 안의 표시들이다: "", " (closed)", " (closed, dirty)".
class NetTextNotes {
public:
    explicit NetTextNotes(StringBuilderBase& out) noexcept : out_(out) {
    }

    ~NetTextNotes() {
        if (any_) {
            out_.Append(")");
        }
    }

    NetTextNotes(const NetTextNotes&) = delete;
    NetTextNotes& operator=(const NetTextNotes&) = delete;

    // 다음 표시의 앞부분을 쓴다. 이어서 out에 붙인다.
    StringBuilderBase& Next() noexcept {
        out_.Append(any_ ? ", " : " (");
        any_ = true;
        return out_;
    }

    // 방금 쓴 표시에 잇는다.
    void Append(StringView more) noexcept {
        out_.Append(more);
    }

    void AddIf(bool on, StringView note) noexcept {
        if (on) {
            Next().Append(note);
        }
    }

private:
    StringBuilderBase& out_;
    bool any_ = false;
};

} // namespace rocks::net
