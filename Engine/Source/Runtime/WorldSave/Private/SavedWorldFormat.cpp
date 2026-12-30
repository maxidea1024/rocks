#include "SavedWorldFormat.h"

#include <Core/Algorithms.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <string.h>

namespace rocks::world_save {

namespace {

constexpr uint8 SavedWorldMagic[4] = {'R', 'W', 'S', 'T'};
constexpr usize GuidBytes = 16;
constexpr usize CountBytes = 4;
// 항목 하나의 가장 작은 크기다. 앞에 적힌 수가 남은 byte로 될 수 있는지 먼저 본다.
constexpr usize MinObjectBytes = CountBytes + GuidBytes + CountBytes;
constexpr usize RemovedBytes = GuidBytes + 1;
constexpr usize MinActorBytes = GuidBytes + 1 + CountBytes;
// 읽기 전에 미리 잡는 Actor 자리의 상한이다.
constexpr usize MaxActorReserve = 4096;
constexpr usize MinSpawnBytes = 4 * GuidBytes + 4 + 1 + 2 * CountBytes;

int ComparePaths(StringView left, StringView right) noexcept {
    const usize common =
        left.ByteCount() < right.ByteCount() ? left.ByteCount() : right.ByteCount();
    const int order = common == 0 ? 0 : memcmp(left.Data(), right.Data(), common);
    if (order != 0) {
        return order;
    }

    return left.ByteCount() < right.ByteCount() ? -1 : left.ByteCount() > right.ByteCount();
}

// 한 Actor 안 객체의 순서다(이름 경로, 타입).
bool ObjectLess(const SavedObject& left, const SavedObject& right) noexcept {
    const int order = ComparePaths(left.path.View(), right.path.View());
    return order != 0 ? order < 0 : GuidLess(left.type, right.type);
}

class SavedWorldWriter {
public:
    SavedWorldWriter(Allocator& allocator, Array<uint8>& out) noexcept
        : allocator_(allocator), writer_(out) {
    }

    Result<void> Write(const SavedWorld& saved, Span<const SavedSpawn> live) noexcept {
        writer_.WriteBytes(SavedWorldMagic);
        writer_.WriteU32LE(SavedWorldFormatVersion);
        if (auto removed = WriteRemoved(saved.removed); !removed) {
            return removed;
        }

        if (auto spawns = WriteSpawns(saved.spawned.View(), live); !spawns) {
            return spawns;
        }

        if (auto actors = WriteActors(saved.actors); !actors) {
            return actors;
        }

        return writer_.Status();
    }

private:
    void WriteGuid(const Guid& value) noexcept {
        writer_.WriteU64BE(value.high);
        writer_.WriteU64BE(value.low);
    }

    void WriteCount(usize count) noexcept {
        writer_.WriteU32LE(static_cast<uint32>(count));
    }

    void WriteTransform(const Transform& value) noexcept {
        const double parts[] = {value.rotation.x,    value.rotation.y,    value.rotation.z,
                                value.rotation.w,    value.translation.x, value.translation.y,
                                value.translation.z, value.scale.x,       value.scale.y,
                                value.scale.z};
        for (const double part : parts) {
            writer_.WriteF64LE(part);
        }
    }

    // values를 정렬해 쓴다.
    void WriteGuids(Array<Guid>& values) noexcept {
        values.Sort(&GuidLess);
        WriteCount(values.Size());
        for (const Guid& value : values) {
            WriteGuid(value);
        }
    }

    Result<void> WriteRemoved(const HashMap<Guid, bool>& removed) noexcept {
        struct Entry {
            Guid entity;
            bool onClients = false;
        };
        Array<Entry> entries(allocator_);
        ErrorCode failure = ErrorCode::None;
        removed.ForEach([&](const Guid& entity, bool onClients) noexcept {
            if (auto pushed = entries.TryPushBack(Entry{entity, onClients}); !pushed) {
                failure = pushed.Error();
            }
        });
        if (failure != ErrorCode::None) {
            return Result<void>::Failure(failure);
        }

        entries.Sort([](const Entry& left, const Entry& right) noexcept {
            return GuidLess(left.entity, right.entity);
        });
        WriteCount(entries.Size());
        for (const Entry& entry : entries) {
            WriteGuid(entry.entity);
            writer_.WriteU8(entry.onClients ? 1 : 0);
        }

        return Result<void>::Success();
    }

    Result<void> WriteActors(const HashMap<Guid, SavedActor>& actors) noexcept {
        struct Entry {
            Guid entity;
            const SavedActor* actor = nullptr;
        };
        Array<Entry> entries(allocator_);
        ErrorCode failure = ErrorCode::None;
        actors.ForEach([&](const Guid& entity, const SavedActor& actor) noexcept {
            if (auto pushed = entries.TryPushBack(Entry{entity, &actor}); !pushed) {
                failure = pushed.Error();
            }
        });
        if (failure != ErrorCode::None) {
            return Result<void>::Failure(failure);
        }

        entries.Sort([](const Entry& left, const Entry& right) noexcept {
            return GuidLess(left.entity, right.entity);
        });
        WriteCount(entries.Size());
        for (const Entry& entry : entries) {
            WriteGuid(entry.entity);
            if (auto written = WriteActor(*entry.actor); !written) {
                return written;
            }
        }

        return Result<void>::Success();
    }

    Result<void> WriteActor(const SavedActor& actor) noexcept {
        writer_.WriteU8(actor.hasRoot ? 1 : 0);
        if (actor.hasRoot) {
            WriteTransform(actor.rootWorld);
        }

        Array<const SavedObject*> objects(allocator_);
        for (const SavedObject& object : actor.objects) {
            if (auto pushed = objects.TryPushBack(&object); !pushed) {
                return pushed;
            }
        }

        objects.Sort([](const SavedObject* left, const SavedObject* right) noexcept {
            return ObjectLess(*left, *right);
        });
        WriteCount(objects.Size());
        for (const SavedObject* object : objects) {
            WriteCount(object->path.ByteCount());
            writer_.WriteBytes(
                Span<const uint8>(reinterpret_cast<const uint8*>(object->path.View().Data()),
                                  object->path.ByteCount()));
            WriteGuid(object->type);
            WriteCount(object->record.Size());
            writer_.WriteBytes(object->record.View());
        }

        return Result<void>::Success();
    }

    Result<void> WriteSpawns(Span<const SavedSpawn> saved, Span<const SavedSpawn> live) noexcept {
        struct Entry {
            const SavedSpawn* spawn = nullptr;
            bool live = false;
        };
        Array<Entry> entries(allocator_);
        auto add = [&](Span<const SavedSpawn> list, bool isLive) noexcept -> Result<void> {
            for (const SavedSpawn& spawn : list) {
                if (auto pushed = entries.TryPushBack(Entry{&spawn, isLive}); !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        };
        if (auto added = add(live, true); !added) {
            return added;
        }

        if (auto added = add(saved, false); !added) {
            return added;
        }

        entries.Sort([](const Entry& left, const Entry& right) noexcept {
            if (left.spawn->id != right.spawn->id) {
                return GuidLess(left.spawn->id, right.spawn->id);
            }

            return left.live && !right.live;
        });
        // id가 같은 것은 앞의 것만 남긴다.
        usize count = 0;
        for (const Entry& entry : entries) {
            if (count == 0 || entries[count - 1].spawn->id != entry.spawn->id) {
                entries[count++] = entry;
            }
        }

        WriteCount(count);
        for (usize index = 0; index < count; ++index) {
            if (auto written = WriteSpawn(*entries[index].spawn); !written) {
                return written;
            }
        }

        return Result<void>::Success();
    }

    Result<void> WriteSpawn(const SavedSpawn& spawn) noexcept {
        WriteGuid(spawn.id);
        writer_.WriteU8(static_cast<uint8>(spawn.kind));
        WriteGuid(spawn.source);
        WriteGuid(spawn.level.instance);
        WriteGuid(spawn.level.asset.value);
        writer_.WriteU32LE(static_cast<uint32>(spawn.level.cell));
        if (spawn.kind == SavedSpawnKind::Prefab) {
            WriteTransform(spawn.transform);
        }

        Array<Guid> removed(allocator_);
        if (auto copied = removed.TryAppend(spawn.removed.View()); !copied) {
            return copied;
        }

        WriteGuids(removed);
        return WriteActors(spawn.actors);
    }

    Allocator& allocator_;
    ByteWriter writer_;
};

class SavedWorldReader {
public:
    SavedWorldReader(Allocator& allocator, Span<const uint8> bytes) noexcept
        : allocator_(allocator), reader_(bytes) {
    }

    Result<SavedWorld> Read() noexcept {
        using Out = Result<SavedWorld>;
        const Span<const uint8> magic = reader_.Take(sizeof(SavedWorldMagic));
        if (reader_.Failed() || memcmp(magic.Data(), SavedWorldMagic, magic.Size()) != 0) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        const uint32 version = reader_.ReadU32LE();
        if (reader_.Failed() || version == 0) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        if (version != SavedWorldFormatVersion) {
            return Out::Failure(ErrorCode::Unsupported);
        }

        SavedWorld saved(allocator_);
        if (auto read = ReadRemoved(saved.removed); !read) {
            return Out::Failure(read.Error());
        }

        if (auto read = ReadSpawns(saved.spawned); !read) {
            return Out::Failure(read.Error());
        }

        if (auto read = ReadActors(saved.actors); !read) {
            return Out::Failure(read.Error());
        }

        return reader_.AtEnd() ? Out::Success(Move(saved)) : Out::Failure(ErrorCode::CorruptData);
    }

private:
    static Result<void> Corrupt() noexcept {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Guid ReadGuid() noexcept {
        Guid value;
        value.high = reader_.ReadU64BE();
        value.low = reader_.ReadU64BE();
        return value;
    }

    // 항목 수다. 남은 byte에 들어갈 수 없는 수면 실패로 만든다.
    usize ReadCount(usize minItemBytes) noexcept {
        const usize count = reader_.ReadU32LE();
        if (count > reader_.Remaining() / minItemBytes) {
            reader_.MarkFailed();
            return 0;
        }

        return count;
    }

    // 앞 항목보다 큰 Guid다. 빈 값이나 순서가 어긋난 값이면 실패로 만든다.
    Guid ReadKey(const Guid& previous) noexcept {
        const Guid value = ReadGuid();
        if (!GuidLess(previous, value)) {
            reader_.MarkFailed();
        }

        return value;
    }

    Transform ReadTransform() noexcept {
        Transform value;
        double* parts[] = {&value.rotation.x,    &value.rotation.y,    &value.rotation.z,
                           &value.rotation.w,    &value.translation.x, &value.translation.y,
                           &value.translation.z, &value.scale.x,       &value.scale.y,
                           &value.scale.z};
        for (double* part : parts) {
            *part = reader_.ReadF64LE();
        }

        if (!reader_.Failed() && !value.IsValid()) {
            reader_.MarkFailed();
        }

        return value;
    }

    Result<void> ReadGuids(Array<Guid>& out) noexcept {
        const usize count = ReadCount(GuidBytes);
        if (auto reserved = out.TryReserve(count); !reserved) {
            return reserved;
        }

        Guid previous;
        for (usize index = 0; index < count; ++index) {
            previous = ReadKey(previous);
            if (auto pushed = out.TryPushBack(previous); !pushed) {
                return pushed;
            }
        }

        return reader_.Failed() ? Corrupt() : Result<void>::Success();
    }

    Result<void> ReadRemoved(HashMap<Guid, bool>& out) noexcept {
        const usize count = ReadCount(RemovedBytes);
        if (auto reserved = out.Reserve(count < MaxActorReserve ? count : MaxActorReserve);
            !reserved) {
            return reserved;
        }

        Guid previous;
        for (usize index = 0; index < count; ++index) {
            previous = ReadKey(previous);
            const uint8 onClients = reader_.ReadU8();
            if (reader_.Failed() || onClients > 1) {
                return Corrupt();
            }

            if (auto inserted = out.Insert(previous, onClients != 0); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        return reader_.Failed() ? Corrupt() : Result<void>::Success();
    }

    Result<void> ReadActors(HashMap<Guid, SavedActor>& out) noexcept {
        const usize count = ReadCount(MinActorBytes);
        // 깨진 파일의 수만 믿고 크게 잡지 않는다. 더 있으면 넣으면서 늘어난다.
        if (auto reserved = out.Reserve(count < MaxActorReserve ? count : MaxActorReserve);
            !reserved) {
            return reserved;
        }

        Guid previous;
        for (usize index = 0; index < count; ++index) {
            previous = ReadKey(previous);
            SavedActor actor(allocator_);
            if (auto read = ReadActor(actor); !read) {
                return read;
            }

            if (auto inserted = out.Insert(previous, Move(actor)); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        return reader_.Failed() ? Corrupt() : Result<void>::Success();
    }

    Result<void> ReadActor(SavedActor& out) noexcept {
        const uint8 hasRoot = reader_.ReadU8();
        if (reader_.Failed() || hasRoot > 1) {
            return Corrupt();
        }

        out.hasRoot = hasRoot != 0;
        if (out.hasRoot) {
            out.rootWorld = ReadTransform();
        }

        const usize count = ReadCount(MinObjectBytes);
        for (usize index = 0; index < count; ++index) {
            SavedObject object(allocator_);
            const Span<const uint8> path = reader_.Take(reader_.ReadU32LE());
            const StringView text(reinterpret_cast<const char*>(path.Data()), path.Size());
            object.type = ReadGuid();
            const Span<const uint8> record = reader_.Take(reader_.ReadU32LE());
            if (reader_.Failed() || record.Size() == 0 || !text.IsValidUtf8()) {
                return Corrupt();
            }

            if (auto named = object.path.TryAssign(text); !named) {
                return named;
            }

            if (auto copied = object.record.TryAppend(record); !copied) {
                return copied;
            }

            if (index != 0 && !ObjectLess(out.objects[index - 1], object)) {
                return Corrupt();
            }

            if (auto pushed = out.objects.TryPushBack(Move(object)); !pushed) {
                return pushed;
            }
        }

        return reader_.Failed() ? Corrupt() : Result<void>::Success();
    }

    Result<void> ReadSpawns(Array<SavedSpawn>& out) noexcept {
        const usize count = ReadCount(MinSpawnBytes);
        Guid previous;
        for (usize index = 0; index < count; ++index) {
            previous = ReadKey(previous);
            SavedSpawn spawn(allocator_);
            spawn.id = previous;
            if (auto read = ReadSpawn(spawn); !read) {
                return read;
            }

            if (auto pushed = out.TryPushBack(Move(spawn)); !pushed) {
                return pushed;
            }
        }

        return reader_.Failed() ? Corrupt() : Result<void>::Success();
    }

    Result<void> ReadSpawn(SavedSpawn& out) noexcept {
        const uint8 kind = reader_.ReadU8();
        out.source = ReadGuid();
        out.level.instance = ReadGuid();
        out.level.asset.value = ReadGuid();
        out.level.cell = static_cast<int32>(reader_.ReadU32LE());
        if (reader_.Failed() || out.source == Guid{} || out.level.cell < NoStreamingCell ||
            (kind != static_cast<uint8>(SavedSpawnKind::Class) &&
             kind != static_cast<uint8>(SavedSpawnKind::Prefab))) {
            return Corrupt();
        }

        out.kind = static_cast<SavedSpawnKind>(kind);
        if (out.kind == SavedSpawnKind::Prefab) {
            out.transform = ReadTransform();
        }

        if (auto read = ReadGuids(out.removed); !read) {
            return read;
        }

        if (auto read = ReadActors(out.actors); !read) {
            return read;
        }

        // 클래스로 만든 것은 자기 자신 하나다.
        const bool single =
            out.removed.IsEmpty() && out.actors.Count() == 1 && out.actors.Contains(out.id);
        return out.kind == SavedSpawnKind::Prefab || single ? Result<void>::Success() : Corrupt();
    }

    Allocator& allocator_;
    ByteReader reader_;
};

} // namespace

Result<void> WriteSavedWorld(Allocator& allocator, const SavedWorld& saved,
                             Span<const SavedSpawn> live, Array<uint8>& out) noexcept {
    out.Clear();
    SavedWorldWriter writer(allocator, out);
    auto written = writer.Write(saved, live);
    if (!written) {
        out.Clear();
    }

    return written;
}

Result<SavedWorld> ReadSavedWorld(Allocator& allocator, Span<const uint8> bytes) noexcept {
    return SavedWorldReader(allocator, bytes).Read();
}

} // namespace rocks::world_save
