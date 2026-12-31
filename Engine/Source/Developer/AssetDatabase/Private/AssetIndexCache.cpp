#include "AssetDatabaseInternal.h"
#include <Core/AtomicFileWrite.h>

#include <AssetDatabase/AssetIndexCache.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageFormat.h>
#include <AssetRuntime/PackageTags.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Text/Unicode.h>
#include <Object/AssetId.h>
#include <ContentHashing/ContentHasher.h>

// 색인 캐시의 형식·검사·읽기·쓰기다(Docs/Design/AssetSystem 7.1절 16 A2d1).
namespace rocks {

namespace {

// 파일 첫 4 byte다("RKAI").
constexpr uint32 CacheMagic = 0x49414b52u;
// 헤더 byte 수다: magic·버전 셋·Unicode·호환 주부·정규화 플래그와 예약 셋·customVersions·마운트
// 루트·도구 빌드 ID·항목 수·본문 byte·본문 SHA-256.
constexpr usize DigestBytes = 32;
constexpr usize ReservedBytes = 3;
constexpr usize HeaderBytes = 4 + 4 * 3 + DigestBytes + 2 * 2 + 1 + ReservedBytes + DigestBytes +
                              DigestBytes + DigestBytes + 4 + 8 + DigestBytes;
// 항목 하나의 최소 byte(빈 이름·의존·태그 없음·요약 없음)다 — 항목 수 상한의 근거.
constexpr usize GuidBytes = 16;
constexpr usize MinEntryBytes = 1 + 4 + DigestBytes + GuidBytes * 2 + 1 + 4 + 4 + 1;
// 의존 하나·태그 하나의 최소 byte다.
constexpr usize DependencyBytes = GuidBytes + 4 + GuidBytes + 1;
constexpr usize MinTagBytes = 4 + 4;

void WriteGuid(ByteWriter& writer, Guid value) noexcept {
    writer.WriteU64LE(value.high);
    writer.WriteU64LE(value.low);
}

Guid ReadGuid(ByteReader& reader) noexcept {
    Guid value;
    value.high = reader.ReadU64LE();
    value.low = reader.ReadU64LE();
    return value;
}

void WriteDigest(ByteWriter& writer, const ContentHash& digest) noexcept {
    writer.WriteBytes(Span<const uint8>(digest.bytes, DigestBytes));
}

bool ReadDigest(ByteReader& reader, ContentHash& out) noexcept {
    return reader.ReadInto(Span<uint8>(out.bytes, DigestBytes));
}

// 도구 빌드 ID(빌드 지문 — 32 byte, 해시와 같은 칸 크기)다.
void WriteFingerprint(ByteWriter& writer, const BuildFingerprint& fingerprint) noexcept {
    writer.WriteBytes(Span<const uint8>(fingerprint.bytes, BuildFingerprint::Bytes));
}

bool ReadFingerprint(ByteReader& reader, BuildFingerprint& out) noexcept {
    return reader.ReadInto(Span<uint8>(out.bytes, BuildFingerprint::Bytes));
}

void WriteText(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

// 길이 붙은 UTF-8 문자열을 읽어 out에 둔다. 형식 위반은 false(reader 실패로 표시), 할당 실패는 그
// 오류다.
Result<bool> ReadText(ByteReader& reader, String& out) noexcept {
    const uint32 bytes = reader.ReadU32LE();
    const Span<const uint8> raw = reader.Take(bytes);
    if (reader.Failed()) {
        return Result<bool>::Success(false);
    }

    const StringView text(reinterpret_cast<const char*>(raw.Data()), raw.Size());
    if (!text.IsValidUtf8()) {
        reader.MarkFailed();
        return Result<bool>::Success(false);
    }

    if (auto assigned = out.TryAssign(text); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    return Result<bool>::Success(true);
}

bool IsKnownDependencyKind(uint32 kind) noexcept {
    return kind >= static_cast<uint32>(PackageDependencyKind::Hard) &&
           kind <= static_cast<uint32>(PackageDependencyKind::ImportOwner);
}

// (마운트, 이름 byte) 순 비교다(항목 정렬·Find).
int CompareCached(AssetMount leftMount, StringView left, AssetMount rightMount,
                  StringView right) noexcept {
    if (leftMount != rightMount) {
        return leftMount < rightMount ? -1 : 1;
    }

    return StringView::CompareBytes(left, right);
}

// 파일 자신의 진단이다(같은 id·경로 진단은 게시가 다시 정하므로 캐시를 막지 않는다).
bool IsFileDiagnostic(const AssetIndexDiagnostic& diagnostic) noexcept {
    return diagnostic.code != AssetDiagnosticCode::DuplicateAssetId &&
           diagnostic.code != AssetDiagnosticCode::DuplicatePath;
}

// 항목 하나를 읽는다(의미 검사 포함). 형식 위반은 false다.
Result<bool> ReadEntry(ByteReader& reader, AssetIndexCacheEntry& entry) noexcept {
    const uint8 mount = reader.ReadU8();
    if (reader.Failed() || mount >= AssetMountIndex(AssetMount::FirstPlugin) + MaxPluginMounts) {
        return Result<bool>::Success(false);
    }

    entry.mount = static_cast<AssetMount>(mount);
    auto named = ReadText(reader, entry.fileName);
    if (!named || !named.Value()) {
        return named;
    }

    if (!ReadDigest(reader, entry.fingerprint.digest)) {
        return Result<bool>::Success(false);
    }

    entry.id = AssetId{ReadGuid(reader)};
    entry.type = ReadGuid(reader);
    const uint8 readOnly = reader.ReadU8();
    const uint8 hasContentHash = reader.ReadU8();
    if (!ReadDigest(reader, entry.contentHash)) {
        return Result<bool>::Success(false);
    }

    entry.contentHashBytes = reader.ReadU64LE();
    entry.contentHashTicks = static_cast<int64>(reader.ReadU64LE());
    entry.hasContentHash = hasContentHash == 1;
    const uint32 dependencies = reader.ReadU32LE();
    if (reader.Failed() || readOnly > 1 || hasContentHash > 1 || entry.id.IsNull() ||
        entry.type == TypeId{} || entry.fileName.IsEmpty() ||
        !entry.fileName.View().EndsWith(EditorPackageExtension) ||
        dependencies > reader.Remaining() / DependencyBytes) {
        return Result<bool>::Success(false);
    }

    entry.readOnly = readOnly == 1;
    if (auto reserved = entry.dependencies.TryReserve(dependencies); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (uint32 index = 0; index < dependencies; ++index) {
        PackageDependencyEntry dependency;
        dependency.asset = AssetId{ReadGuid(reader)};
        const uint32 kind = reader.ReadU32LE();
        dependency.expectedType = ReadGuid(reader);
        const uint8 required = reader.ReadU8();
        // 개수는 위에서 남은 byte로 묶었으므로 읽기는 실패하지 않는다.
        if (!IsKnownDependencyKind(kind) || required > 1) {
            return Result<bool>::Success(false);
        }

        dependency.kind = static_cast<PackageDependencyKind>(kind);
        dependency.required = required == 1;
        (void)entry.dependencies.TryPushBack(dependency);
    }

    // export 타입 목록(A5c): 1개 이상, 엄격 오름차순.
    const uint32 exportTypes = reader.ReadU32LE();
    if (reader.Failed() || exportTypes == 0 || exportTypes > reader.Remaining() / GuidBytes) {
        return Result<bool>::Success(false);
    }

    if (auto reserved = entry.exportTypes.TryReserve(exportTypes); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (uint32 index = 0; index < exportTypes; ++index) {
        const TypeId type = ReadGuid(reader);
        if (!entry.exportTypes.IsEmpty() &&
            !GuidLess(entry.exportTypes[entry.exportTypes.Size() - 1], type)) {
            return Result<bool>::Success(false);
        }

        (void)entry.exportTypes.TryPushBack(type);
    }

    const uint32 tags = reader.ReadU32LE();
    if (reader.Failed() || tags > reader.Remaining() / MinTagBytes) {
        return Result<bool>::Success(false);
    }

    if (auto reserved = entry.tags.TryReserve(tags); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (uint32 index = 0; index < tags; ++index) {
        PackageTag tag(entry.tags.GetAllocator());
        auto key = ReadText(reader, tag.key);
        if (!key || !key.Value()) {
            return key;
        }

        auto value = ReadText(reader, tag.value);
        if (!value || !value.Value()) {
            return value;
        }

        // Tags 규칙: 키는 비지 않고 키·값은 길이 상한 안이며 (키, 값) 순으로 엄격 증가(같은 쌍 없음
        // — PackageTags가 쓰는 순서).
        if (tag.key.IsEmpty() || tag.key.ByteCount() > MaxPackageTagKeyBytes ||
            tag.value.ByteCount() > PackageMaxStringBytes) {
            return Result<bool>::Success(false);
        }

        if (!entry.tags.IsEmpty()) {
            const PackageTag& previous = entry.tags[entry.tags.Size() - 1];
            int compared = StringView::CompareBytes(previous.key.View(), tag.key.View());
            if (compared == 0) {
                compared = StringView::CompareBytes(previous.value.View(), tag.value.View());
            }

            if (compared >= 0) {
                return Result<bool>::Success(false);
            }
        }

        (void)entry.tags.TryPushBack(Move(tag));
    }

    const uint8 present = reader.ReadU8();
    if (reader.Failed() || present > 1) {
        return Result<bool>::Success(false);
    }

    entry.importRecord.present = present == 1;
    if (entry.importRecord.present) {
        entry.importRecord.owner = AssetId{ReadGuid(reader)};
        entry.importRecord.importerId = ReadGuid(reader);
        auto name = ReadText(reader, entry.importRecord.importerName);
        if (!name || !name.Value()) {
            return name;
        }

        entry.importRecord.importerVersion = reader.ReadU32LE();
        const uint8 generated = reader.ReadU8();
        const uint32 outputs = reader.ReadU32LE();
        if (reader.Failed() || generated > 1 || outputs > MaxImportOutputs) {
            return Result<bool>::Success(false);
        }

        entry.importRecord.generated = generated == 1;

        if (auto reserved = entry.importRecord.outputs.TryReserve(outputs); !reserved) {
            return Result<bool>::Failure(reserved.Error());
        }

        for (uint32 index = 0; index < outputs; ++index) {
            (void)entry.importRecord.outputs.TryPushBack(AssetId{ReadGuid(reader)});
        }

        if (reader.Failed()) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

} // namespace

AssetIndexCacheKey MakeAssetIndexCacheKey(const PackageReadOptions& options) noexcept {
    AssetIndexCacheKey key;
    const StringView unicode = UnicodeVersionText();
    key.unicode = ContentHasher::Hash(
        Span<const uint8>(reinterpret_cast<const uint8*>(unicode.Data()), unicode.ByteCount()));
    const EngineVersion compatible = options.engineVersion.CompatibleBaseline();
    key.compatibleMajor = compatible.majorVersion;
    key.compatibleMinor = compatible.minorVersion;
    ContentHasher customs;
    for (const PackageCustomVersion& custom : options.customVersions) {
        uint8 bytes[GuidBytes + 4];
        StoreLittleEndian<uint64>(bytes, custom.id.high);
        StoreLittleEndian<uint64>(bytes + 8, custom.id.low);
        StoreLittleEndian<uint32>(bytes + GuidBytes, custom.version);
        customs.Update(Span<const uint8>(bytes, sizeof(bytes)));
    }

    key.customVersions = customs.Finish();
    return key;
}

AssetIndexCacheKey MakeAssetIndexCacheKey(const PackageReadOptions& options,
                                          const ProjectLayout& layout) noexcept {
    AssetIndexCacheKey key = MakeAssetIndexCacheKey(options);
    // 번호 순서로 마운트마다 (이름, 루트)를 넣는다. 텍스트는 byte 수 8 byte와 그 byte다(없는
    // 마운트의 루트는 길이 0). 플러그인을 켜거나 끄거나 옮기면 키가 바뀐다(4.8절 6).
    ContentHasher roots;
    for (usize index = 0; index < layout.MountCount(); ++index) {
        const AssetMount mount = AssetMountAt(index);
        const StringView texts[] = {layout.MountName(mount), layout.ContentDirectory(mount)};
        for (StringView text : texts) {
            uint8 head[sizeof(uint64)];
            StoreLittleEndian<uint64>(head, text.ByteCount());
            roots.Update(Span<const uint8>(head, sizeof(head)));
            roots.Update(
                Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
        }
    }

    key.roots = roots.Finish();
    return key;
}

AssetIndexCache::AssetIndexCache(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator) {
}

Result<bool> AssetIndexCache::Parse(Span<const uint8> bytes,
                                    const AssetIndexCacheKey& key) noexcept {
    entries_.Clear();
    toolBuildId_ = BuildFingerprint{};
    auto empty = [&]() noexcept {
        entries_.Clear();
        return Result<bool>::Success(false);
    };
    if (bytes.Size() < HeaderBytes || bytes.Size() > MaxAssetIndexCacheBytes) {
        return empty();
    }

    ByteReader reader(bytes);
    AssetIndexCacheKey stored;
    const uint32 magic = reader.ReadU32LE();
    stored.formatVersion = reader.ReadU32LE();
    stored.schemaVersion = reader.ReadU32LE();
    stored.semanticVersion = reader.ReadU32LE();
    (void)ReadDigest(reader, stored.unicode);
    stored.compatibleMajor = reader.ReadU16LE();
    stored.compatibleMinor = reader.ReadU16LE();
    const uint8 normalizes = reader.ReadU8();
    stored.normalizesNames = normalizes == 1;
    bool reservedZero = true;
    for (usize index = 0; index < ReservedBytes; ++index) {
        reservedZero = reservedZero && reader.ReadU8() == 0;
    }

    (void)ReadDigest(reader, stored.customVersions);
    (void)ReadDigest(reader, stored.roots);
    (void)ReadFingerprint(reader, toolBuildId_);
    const uint32 count = reader.ReadU32LE();
    const uint64 bodyBytes = reader.ReadU64LE();
    ContentHash bodyDigest;
    (void)ReadDigest(reader, bodyDigest);
    // 헤더 칸은 위 크기 검사로 모두 읽힌다(reader가 실패하지 않는다).
    if (magic != CacheMagic || normalizes > 1 || !reservedZero || !(stored == key) ||
        bodyBytes != bytes.Size() - HeaderBytes || count > bodyBytes / MinEntryBytes) {
        return empty();
    }

    const Span<const uint8> body(bytes.Data() + HeaderBytes, bytes.Size() - HeaderBytes);
    if (!(ContentHasher::Hash(body) == bodyDigest)) {
        return empty();
    }

    if (auto reserved = entries_.TryReserve(count); !reserved) {
        entries_.Clear();
        return Result<bool>::Failure(reserved.Error());
    }

    ByteReader items(body);
    for (uint32 index = 0; index < count; ++index) {
        AssetIndexCacheEntry entry(*allocator_);
        auto read = ReadEntry(items, entry);
        if (!read) {
            entries_.Clear();
            return Result<bool>::Failure(read.Error());
        }

        // (마운트, 이름 byte) 순으로 엄격 증가한다(같은 이름 둘 없음 — Find 이진 검색).
        if (!read.Value() ||
            (!entries_.IsEmpty() && CompareCached(entries_[entries_.Size() - 1].mount,
                                                  entries_[entries_.Size() - 1].fileName.View(),
                                                  entry.mount, entry.fileName.View()) >= 0)) {
            return empty();
        }

        (void)entries_.TryPushBack(Move(entry));
    }

    if (items.Remaining() != 0) {
        return empty();
    }

    return Result<bool>::Success(true);
}

Result<bool> AssetIndexCache::Load(platform::FileSystem& files, const ProjectLayout& layout,
                                   const PackageReadOptions& options) noexcept {
    entries_.Clear();
    String path(*allocator_);
    const StringView pieces[] = {layout.IntermediateDirectory(), "/", AssetIndexCacheFileName};
    for (StringView piece : pieces) {
        if (auto appended = path.TryAppend(piece); !appended) {
            return Result<bool>::Failure(appended.Error());
        }
    }

    platform::File file;
    if (auto opened = file.Open(files, path.View().Data(), path.View().ByteCount(),
                                platform::FileOpenMode::ReadExisting);
        !opened) {
        return Result<bool>::Success(false);
    }

    uint64 size = 0;
    if (auto sized = file.Size(size); !sized || size > MaxAssetIndexCacheBytes) {
        (void)file.Close();
        return Result<bool>::Success(false);
    }

    Array<uint8> bytes(*allocator_);
    if (auto resized = bytes.TryResize(static_cast<usize>(size)); !resized) {
        (void)file.Close();
        return Result<bool>::Failure(resized.Error());
    }

    const platform::FileTransfer read = file.ReadExact(bytes.Data(), bytes.Size());
    (void)file.Close();
    if (!read.status) {
        return Result<bool>::Success(false);
    }

    return Parse(bytes.View(), MakeAssetIndexCacheKey(options, layout));
}

const AssetIndexCacheEntry*
AssetIndexCache::Find(AssetMount mount, StringView fileName,
                      const PackageFingerprint& fingerprint) const noexcept {
    const usize at = algo::LowerBound(
        entries_.View(), fileName,
        [mount](const AssetIndexCacheEntry& entry, StringView key) noexcept {
            return CompareCached(entry.mount, entry.fileName.View(), mount, key) < 0;
        });
    if (at == entries_.Size() || entries_[at].mount != mount ||
        entries_[at].fileName.View() != fileName || !(entries_[at].fingerprint == fingerprint)) {
        return nullptr;
    }

    return &entries_[at];
}

Result<void> EncodeAssetIndexCache(const AssetIndex& index, const AssetIndexCacheKey& key,
                                   Array<uint8>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    // 파일 자신의 진단이 있는 (마운트, 이름)(정렬)이다 — 그 파일은 넣지 않는다(다음 시작에 다시
    // 읽는다).
    struct Excluded {
        AssetMount mount;
        StringView name;
    };

    Array<Excluded> excluded(allocator);
    for (const AssetIndexDiagnostic& diagnostic : index.Diagnostics()) {
        if (IsFileDiagnostic(diagnostic)) {
            if (auto pushed =
                    excluded.TryPushBack(Excluded{diagnostic.mount, diagnostic.fileName.View()});
                !pushed) {
                return pushed;
            }
        }
    }

    algo::Sort(excluded.View(), [](const Excluded& left, const Excluded& right) noexcept {
        return CompareCached(left.mount, left.name, right.mount, right.name) < 0;
    });
    auto isExcluded = [&](AssetMount mount, StringView name) noexcept {
        const usize at = algo::LowerBound(
            excluded.View(), name, [mount](const Excluded& left, StringView key) noexcept {
                return CompareCached(left.mount, left.name, mount, key) < 0;
            });
        return at != excluded.Size() && excluded[at].mount == mount && excluded[at].name == name;
    };

    Array<const AssetIndexEntry*> entries(allocator);
    if (auto reserved = entries.TryReserve(index.Count()); !reserved) {
        return reserved;
    }

    for (usize position = 0; position < index.Count(); ++position) {
        if (!isExcluded(index.At(position).mount, index.At(position).fileName.View())) {
            (void)entries.TryPushBack(&index.At(position));
        }
    }

    algo::Sort(entries.View(),
               [](const AssetIndexEntry* left, const AssetIndexEntry* right) noexcept {
                   return CompareCached(left->mount, left->fileName.View(), right->mount,
                                        right->fileName.View()) < 0;
               });

    const usize start = out.Size();
    ByteWriter writer(out);
    writer.WriteU32LE(CacheMagic);
    writer.WriteU32LE(key.formatVersion);
    writer.WriteU32LE(key.schemaVersion);
    writer.WriteU32LE(key.semanticVersion);
    WriteDigest(writer, key.unicode);
    writer.WriteU16LE(key.compatibleMajor);
    writer.WriteU16LE(key.compatibleMinor);
    writer.WriteU8(key.normalizesNames ? 1 : 0);
    writer.WriteZeros(ReservedBytes);
    WriteDigest(writer, key.customVersions);
    WriteDigest(writer, key.roots);
    WriteFingerprint(writer, build::ToolBuildId());
    writer.WriteU32LE(static_cast<uint32>(entries.Size()));
    const usize bodyBytesAt = out.Size();
    writer.WriteU64LE(0);
    const usize digestAt = out.Size();
    writer.WriteZeros(DigestBytes);
    const usize bodyStart = out.Size();
    for (const AssetIndexEntry* entry : entries) {
        writer.WriteU8(static_cast<uint8>(entry->mount));
        WriteText(writer, entry->fileName.View());
        WriteDigest(writer, entry->fingerprint.digest);
        WriteGuid(writer, entry->id.value);
        WriteGuid(writer, entry->type);
        writer.WriteU8(entry->readOnly ? 1 : 0);
        writer.WriteU8(entry->hasContentHash ? 1 : 0);
        WriteDigest(writer, entry->contentHash);
        writer.WriteU64LE(entry->contentHashBytes);
        writer.WriteU64LE(static_cast<uint64>(entry->contentHashTicks));
        writer.WriteU32LE(static_cast<uint32>(entry->dependencies.Size()));
        for (const PackageDependencyEntry& dependency : entry->dependencies) {
            WriteGuid(writer, dependency.asset.value);
            writer.WriteU32LE(static_cast<uint32>(dependency.kind));
            WriteGuid(writer, dependency.expectedType);
            writer.WriteU8(dependency.required ? 1 : 0);
        }

        // 색인 항목은 대표 export가 있어 export 타입이 늘 1개 이상이다(읽기는 0을 형식 위반으로
        // 캐시 전체를 버린다).
        ROCKS_ASSERT(!entry->exportTypes.IsEmpty());
        writer.WriteU32LE(static_cast<uint32>(entry->exportTypes.Size()));
        for (TypeId type : entry->exportTypes) {
            WriteGuid(writer, type);
        }

        writer.WriteU32LE(static_cast<uint32>(entry->tags.Size()));
        for (const PackageTag& tag : entry->tags) {
            WriteText(writer, tag.key.View());
            WriteText(writer, tag.value.View());
        }

        writer.WriteU8(entry->importRecord.present ? 1 : 0);
        if (entry->importRecord.present) {
            WriteGuid(writer, entry->importRecord.owner.value);
            WriteGuid(writer, entry->importRecord.importerId);
            WriteText(writer, entry->importRecord.importerName.View());
            writer.WriteU32LE(entry->importRecord.importerVersion);
            writer.WriteU8(entry->importRecord.generated ? 1 : 0);
            writer.WriteU32LE(static_cast<uint32>(entry->importRecord.outputs.Size()));
            for (AssetId output : entry->importRecord.outputs) {
                WriteGuid(writer, output.value);
            }
        }
    }

    if (auto status = writer.Status(); !status) {
        out.TryResize(start).IsOk();
        return status;
    }

    const Span<const uint8> body(out.Data() + bodyStart, out.Size() - bodyStart);
    const ContentHash digest = ContentHasher::Hash(body);
    writer.PatchLittleEndian<uint64>(bodyBytesAt, static_cast<uint64>(body.Size()));
    for (usize index = 0; index < DigestBytes; ++index) {
        out[digestAt + index] = digest.bytes[index];
    }

    return Result<void>::Success();
}

Result<void> WriteAssetIndexCache(platform::FileSystem& files, const ProjectLayout& layout,
                                  const AssetDatabaseLock& lock, const AssetIndex& index,
                                  const PackageReadOptions& options) noexcept {
    if (!lock.IsHeldFor(layout)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = layout.GetAllocator();
    Array<uint8> bytes(allocator);
    if (auto encoded = EncodeAssetIndexCache(index, MakeAssetIndexCacheKey(options, layout), bytes);
        !encoded) {
        return encoded;
    }

    auto written = WriteFileAtomically(files, allocator, layout.IntermediateDirectory(),
                                       AssetIndexCacheFileName, bytes.View());
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks
