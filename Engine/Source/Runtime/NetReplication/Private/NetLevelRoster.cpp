#include "NetLevelWire.h"

#include <Base/Guid.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <NetReplication/NetLevelRoster.h>
#include <NetReplication/NetReplicationMessages.h>

namespace rocks::net {
namespace {

constexpr uint64 RosterFormatVersion = 1;

Result<void> WriteHexField(JsonWriter& json, StringView key, uint64 value) noexcept {
    char digits[17];
    FixedStringBuilder text{Span<char>(digits)};
    if (auto written = text.TryAppendFormat("{:016x}", value); !written) {
        return written;
    }

    (void)json.Key(key);
    return json.String(text.View());
}

template <usize Count>
Result<void> WriteNumberList(JsonWriter& json, StringView key,
                             const double (&values)[Count]) noexcept {
    (void)json.Key(key);
    (void)json.BeginArray();
    for (const double value : values) {
        (void)json.Double(value);
    }

    return json.EndArray();
}

// 하나라도 없거나 형식이 다르면 거짓이다.
bool ReadHexField(JsonValue parent, StringView key, uint64& out) noexcept {
    const JsonValue value = parent.Find(key);
    if (!value.IsValid() || value.Type() != JsonType::String) {
        return false;
    }

    const StringView text = value.GetString();
    if (text.ByteCount() != 16) {
        return false;
    }

    out = 0;
    for (const char digit : text) {
        const uint64 nibble = digit >= '0' && digit <= '9'   ? static_cast<uint64>(digit - '0')
                              : digit >= 'a' && digit <= 'f' ? static_cast<uint64>(digit - 'a') + 10
                                                             : 16;
        if (nibble == 16) {
            return false;
        }

        out = out << 4 | nibble;
    }

    return true;
}

bool ReadCountField(JsonValue parent, StringView key, uint64 most, uint32& out) noexcept {
    const JsonValue value = parent.Find(key);
    if (!value.IsValid()) {
        return false;
    }

    auto number = value.TryGetUInt64();
    if (!number || number.Value() > most) {
        return false;
    }

    out = static_cast<uint32>(number.Value());
    return true;
}

bool ReadFlagField(JsonValue parent, StringView key, bool& out) noexcept {
    const JsonValue value = parent.Find(key);
    if (!value.IsValid() || value.Type() != JsonType::Bool) {
        return false;
    }

    out = value.GetBool();
    return true;
}

template <usize Count>
bool ReadNumberList(JsonValue parent, StringView key, double (&values)[Count]) noexcept {
    const JsonValue list = parent.Find(key);
    if (!list.IsValid() || list.Type() != JsonType::Array || list.Size() != Count) {
        return false;
    }

    for (usize index = 0; index < Count; ++index) {
        auto number = list.At(index).TryGetDouble();
        if (!number) {
            return false;
        }

        values[index] = number.Value();
    }

    return true;
}

Result<void> ReadRosterItem(JsonValue value, NetLevelRosterItem& item) noexcept {
    const auto corrupt = []() noexcept { return Result<void>::Failure(ErrorCode::CorruptData); };
    const JsonValue key = value.Find("key");
    const JsonValue name = value.Find("name");
    if (!key.IsValid() || key.Type() != JsonType::String || !name.IsValid() ||
        name.Type() != JsonType::String) {
        return corrupt();
    }

    auto guid = TryParseGuid(key.GetString());
    if (!guid || guid.Value() == Guid{}) {
        return corrupt();
    }

    item.key = guid.Value();
    if (!ReadHexField(value, "hash", item.rosterHash) ||
        !ReadCountField(value, "members", (uint64{1} << NetLevelMemberCountBits) - 1,
                        item.memberCount) ||
        !ReadFlagField(value, "persistent", item.isPersistent)) {
        return corrupt();
    }

    const JsonValue place = value.Find("place");
    item.isPlaced = place.IsValid();
    if (item.isPlaced && (!ReadNumberList(place, "location", item.place.location) ||
                          !ReadNumberList(place, "rotation", item.place.rotation) ||
                          !ReadNumberList(place, "scale", item.place.scale))) {
        return corrupt();
    }

    return item.name.TryAssign(name.GetString());
}

void WriteReportStart(uint32 worldNumber, bool isReady, uint32 count,
                      NetBitWriter& writer) noexcept {
    WriteLevelHeader(writer, NetLevelReportMessageKind, static_cast<uint8>(worldNumber & 0xFF));
    writer.WriteBool(isReady);
    writer.WriteBits(count, NetLevelItemCountBits);
}

bool FinishReport(NetBitWriter& writer) noexcept {
    writer.AlignToByte();
    return !writer.HasOverflowed();
}

} // namespace

Result<void> WriteNetLevelRoster(const NetLevelRoster& roster, StringBuilderBase& out) noexcept {
    // 앞의 실패는 뒤의 부름이 모두 그대로 돌려준다.
    JsonWriterOptions options;
    options.detectDuplicateKeys = false;
    options.fixedFrames = true;
    JsonWriter json(out, options);
    (void)json.BeginObject();
    (void)json.Key("v");
    (void)json.UInt64(RosterFormatVersion);
    if (auto written = WriteHexField(json, "run", roster.run); !written) {
        return written;
    }

    (void)json.Key("world");
    (void)json.UInt64(roster.worldNumber);
    (void)json.Key("sequence");
    (void)json.UInt64(roster.sequence);
    (void)json.Key("complete");
    (void)json.Bool(roster.isComplete);
    (void)json.Key("waiting");
    (void)json.UInt64(roster.waitingLevels);
    (void)json.Key("levels");
    (void)json.BeginArray();
    for (const NetLevelRosterItem& level : roster.levels) {
        char key[40];
        FixedStringBuilder text{Span<char>(key)};
        if (auto written = text.TryAppendFormat("{}", level.key); !written) {
            return written;
        }

        (void)json.BeginObject();
        (void)json.Key("key");
        (void)json.String(text.View());
        (void)json.Key("name");
        (void)json.String(level.name.View());
        (void)json.Key("members");
        (void)json.UInt64(level.memberCount);
        if (auto written = WriteHexField(json, "hash", level.rosterHash); !written) {
            return written;
        }

        (void)json.Key("persistent");
        (void)json.Bool(level.isPersistent);
        if (level.isPlaced) {
            (void)json.Key("place");
            (void)json.BeginObject();
            (void)WriteNumberList(json, "location", level.place.location);
            (void)WriteNumberList(json, "rotation", level.place.rotation);
            (void)WriteNumberList(json, "scale", level.place.scale);
            (void)json.EndObject();
        }

        if (auto written = json.EndObject(); !written) {
            return written;
        }
    }

    (void)json.EndArray();
    (void)json.EndObject();
    return json.Finish();
}

Result<void> ReadNetLevelRoster(StringView text, NetLevelRoster& roster) noexcept {
    roster.levels.Clear();
    JsonDocument document(NetAllocator());
    if (const JsonError error = document.Parse(text); !error.Succeeded()) {
        return Result<void>::Failure(error.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    const JsonValue root = document.Root();
    constexpr uint64 Most = 0xFFFF'FFFF;
    uint32 version = 0;
    const JsonValue levels = root.Type() == JsonType::Object ? root.Find("levels") : JsonValue{};
    // 레벨의 수에는 상한이 없다. NetMaxLoadedLevels는 접속자 하나가 올리는 수의 것이다.
    if (!levels.IsValid() || levels.Type() != JsonType::Array ||
        !ReadCountField(root, "v", Most, version) || version != RosterFormatVersion ||
        !ReadHexField(root, "run", roster.run) ||
        !ReadCountField(root, "world", Most, roster.worldNumber) ||
        !ReadCountField(root, "sequence", Most, roster.sequence) ||
        !ReadFlagField(root, "complete", roster.isComplete) ||
        !ReadCountField(root, "waiting", Most, roster.waitingLevels)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = roster.levels.TryReserve(levels.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < levels.Size(); ++index) {
        const JsonValue value = levels.At(index);
        if (value.Type() != JsonType::Object) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        NetLevelRosterItem item;
        if (auto read = ReadRosterItem(value, item); !read) {
            return read;
        }

        // key 순이어야 한다. 같은 key도 여기서 걸린다.
        if (!roster.levels.IsEmpty() && !GuidLess(roster.levels.Last().key, item.key)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        (void)roster.levels.TryPushBack(Move(item)); // 자리를 앞에서 잡았다
    }

    return Result<void>::Success();
}

bool WriteLevelLoadedReport(uint32 worldNumber, uint32 serial, const NetLevelRosterItem& level,
                            NetBitWriter& writer) noexcept {
    WriteReportStart(worldNumber, false, 1, writer);
    WriteLevelReportItem(writer, {.serial = serial,
                                  .loaded = true,
                                  .key = level.key,
                                  .memberCount = level.memberCount,
                                  .rosterHash = level.rosterHash,
                                  .placed = level.isPlaced,
                                  .place = level.place});
    return FinishReport(writer);
}

bool WriteLevelUnloadedReport(uint32 worldNumber, uint32 serial, NetBitWriter& writer) noexcept {
    WriteReportStart(worldNumber, false, 1, writer);
    WriteLevelReportItem(writer, {.serial = serial});
    return FinishReport(writer);
}

bool WriteLevelsReadyReport(uint32 worldNumber, NetBitWriter& writer) noexcept {
    WriteReportStart(worldNumber, true, 0, writer);
    return FinishReport(writer);
}

bool ReadLevelReload(Span<const uint8> message, uint32 worldNumber, uint32& serial) noexcept {
    NetBitReader reader(message);
    const auto kind = static_cast<uint8>(reader.ReadBits(NetBitsPerByte));
    const uint8 epoch = ReadLevelEpoch(reader);
    const auto asked = static_cast<uint32>(reader.ReadBits(NetLevelSerialBits));
    if (kind != NetLevelReloadMessageKind || epoch != (worldNumber & NetWorldEpochMask) ||
        !FinishLevelMessage(reader) || asked == 0) {
        return false;
    }

    serial = asked;
    return true;
}

} // namespace rocks::net
