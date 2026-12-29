#include <RenderData/EditorPicking.h>

#include <Platform/Memory.h>
#include <RenderData/RenderIdAllocator.h>
#include <RenderData/RenderInstanceLods.h>
#include <Shared/EditorPickLayout.h>

namespace rocks::render {

static_assert(RenderIdAllocator::DefaultMaxGeneration < EditorPickElementGenerationValue,
              "render instance generations never reach the editor pick element marker");
static_assert(RenderIdIndexLimit <= EditorPickTerrainMarker,
              "render id indexes never reach the editor pick terrain marker");
static_assert(RenderMaxInstanceLods == EditorPickMaxLodValue,
              "every instance LOD number fits the editor pick entry");

namespace {

int32 MinOf(int32 a, int32 b) noexcept {
    return a < b ? a : b;
}

int32 MaxOf(int32 a, int32 b) noexcept {
    return a > b ? a : b;
}

// little endian uint32 하나(texel 하나 — RGBA8 byte 순)다.
uint32 ReadTexel(Span<const uint8> bytes, usize texel) noexcept {
    const usize at = texel * 4;
    return static_cast<uint32>(bytes[at]) | (static_cast<uint32>(bytes[at + 1]) << 8) |
           (static_cast<uint32>(bytes[at + 2]) << 16) | (static_cast<uint32>(bytes[at + 3]) << 24);
}

// little endian uint32 하나를 texel 하나에 쓴다.
void WriteTexel(Span<uint8> bytes, usize texel, uint32 value) noexcept {
    const usize at = texel * 4;
    bytes[at] = static_cast<uint8>(value & 0xFFu);
    bytes[at + 1] = static_cast<uint8>((value >> 8) & 0xFFu);
    bytes[at + 2] = static_cast<uint8>((value >> 16) & 0xFFu);
    bytes[at + 3] = static_cast<uint8>(value >> 24);
}

} // namespace

static_assert(static_cast<uint32>(EditorPickKind::Point) == EditorPickKindPointValue &&
                  static_cast<uint32>(EditorPickKind::Rect) == EditorPickKindRectValue &&
                  static_cast<uint32>(EditorPickStatus::Ok) == EditorPickStatusOkValue &&
                  static_cast<uint32>(EditorPickStatus::Rejected) == EditorPickStatusRejectedValue,
              "EditorPickKind and EditorPickStatus must match Shared/EditorPickLayout.h");
static_assert(EditorPickReadbackTag == EditorPickMagic,
              "The editor pick readback tag is the result magic");
static_assert(EditorPickMaxElementProxies == EditorPickMaxElementProxiesValue &&
                  EditorPickMaxElementProxies <= EditorPickElementIdMask,
              "The element proxy limit must match Shared/EditorPickLayout.h");

bool ClipEditorPickRequest(const EditorPickRequest& request, IntVec2 outputSize,
                           EditorPickRegion& out) noexcept {
    if (outputSize.x <= 0 || outputSize.y <= 0) {
        return false;
    }

    int32 minX = 0;
    int32 minY = 0;
    int32 maxX = 0;
    int32 maxY = 0;
    if (request.kind == EditorPickKind::Point) {
        // 점이 출력 사각형 밖이면 거부다(UE GetHitProxy도 viewport 밖 클릭을 받지 않는다).
        if (request.point.x < 0 || request.point.y < 0 || request.point.x >= outputSize.x ||
            request.point.y >= outputSize.y) {
            return false;
        }

        minX = request.point.x - EditorPickRadius;
        minY = request.point.y - EditorPickRadius;
        maxX = request.point.x + EditorPickRadius;
        maxY = request.point.y + EditorPickRadius;
    } else {
        minX = MinOf(request.rectMin.x, request.rectMax.x);
        minY = MinOf(request.rectMin.y, request.rectMax.y);
        maxX = MaxOf(request.rectMin.x, request.rectMax.x);
        maxY = MaxOf(request.rectMin.y, request.rectMax.y);
    }

    // 끝 픽셀 포함 사각형을 [0, 출력 − 1]로 자른다(UE GetElementHandlesInRect).
    minX = MaxOf(minX, 0);
    minY = MaxOf(minY, 0);
    maxX = MinOf(maxX, outputSize.x - 1);
    maxY = MinOf(maxY, outputSize.y - 1);
    if (minX > maxX || minY > maxY) {
        return false;
    }

    out.origin = IntVec2(minX, minY);
    out.size = IntVec2(maxX - minX + 1, maxY - minY + 1);
    return true;
}

uint32 EditorPickResultHeight(uint32 capacity) noexcept {
    const uint64 texels = static_cast<uint64>(EditorPickHeaderTexels) +
                          static_cast<uint64>(capacity) * EditorPickEntryTexels;
    const uint64 rows = (texels + EditorPickResultWidth - 1) / EditorPickResultWidth;
    return rows == 0 ? 1u : static_cast<uint32>(rows);
}

Result<void> EncodeEditorPickResult(const EditorPickResult& result, Array<uint8>& out) noexcept {
    const uint64 maxEntries =
        (static_cast<uint64>(0xFFFF'FFFFu) - EditorPickHeaderTexels) / EditorPickEntryTexels;
    const bool point = result.kind == EditorPickKind::Point;
    const usize instanceCount = result.instances.Size();
    const usize elementCount = result.elements.Size();
    const usize terrainCount = result.terrains.Size();
    const usize slotCount = result.instanceSlots.Size();
    const usize entries = point ? instanceCount : instanceCount + elementCount + terrainCount;
    if (entries > maxEntries || (slotCount != 0 && slotCount != instanceCount) ||
        (point && elementCount != 0 && elementCount != instanceCount) ||
        (point && terrainCount != 0 && terrainCount != instanceCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < slotCount; ++index) {
        const EditorPickInstanceSlot& slot = result.instanceSlots[index];
        if (slot.IsNull() ? slot.slot != 0 : result.instances[index].IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (usize index = 0; index < terrainCount; ++index) {
        const RenderTerrainId terrain = result.terrains[index];
        // 점 지도의 한 칸에는 한 종류만 있다.
        const bool shared = point && !terrain.IsNull() &&
                            (!result.instances[index].IsNull() ||
                             (elementCount != 0 && result.elements[index] != 0));
        if (shared || (!point && terrain.IsNull()) ||
            terrain.slot.index >= EditorPickTerrainMarker) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (usize index = 0; point && index < elementCount; ++index) {
        if (result.elements[index] != 0 && !result.instances[index].IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!result.sections.IsEmpty() && (!point || result.sections.Size() != instanceCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 섹션은 인스턴스 칸에만 있다(49.10절 SP-RN2d). 위에서 한 칸에 한 종류임을 확인했다.
    for (usize index = 0; index < result.sections.Size(); ++index) {
        if (result.sections[index] != EditorPickNoSection &&
            (result.instances[index].IsNull() ||
             result.sections[index] >= EditorPickMaxSectionValue)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!result.lods.IsEmpty() && (!point || result.lods.Size() != instanceCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < result.lods.Size(); ++index) {
        if (result.lods[index] != EditorPickNoLod &&
            (result.instances[index].IsNull() || result.lods[index] >= EditorPickMaxLodValue)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const uint32 element : result.elements) {
        if (element > EditorPickMaxElementProxies || (!point && element == 0)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const uint32 count = static_cast<uint32>(entries);
    const usize bytes =
        static_cast<usize>(EditorPickResultHeight(count)) * EditorPickResultWidth * 4;
    out.Clear();
    if (auto resized = out.TryResize(bytes); !resized) {
        return resized;
    }

    const Span<uint8> texels = out.View();
    WriteTexel(texels, EditorPickHeaderMagic, EditorPickMagic);
    WriteTexel(texels, EditorPickHeaderVersion, EditorPickFormatVersion);
    WriteTexel(texels, EditorPickHeaderRequestLow,
               static_cast<uint32>(result.request & 0xFFFF'FFFFu));
    WriteTexel(texels, EditorPickHeaderRequestHigh, static_cast<uint32>(result.request >> 32));
    WriteTexel(texels, EditorPickHeaderViewIndex, result.view.slot.index);
    WriteTexel(texels, EditorPickHeaderViewGeneration, result.view.slot.generation);
    WriteTexel(texels, EditorPickHeaderKindStatus,
               static_cast<uint32>(result.kind) | (static_cast<uint32>(result.status) << 8));
    WriteTexel(texels, EditorPickHeaderOriginX, static_cast<uint32>(result.origin.x));
    WriteTexel(texels, EditorPickHeaderOriginY, static_cast<uint32>(result.origin.y));
    WriteTexel(texels, EditorPickHeaderSizeX, static_cast<uint32>(result.size.x));
    WriteTexel(texels, EditorPickHeaderSizeY, static_cast<uint32>(result.size.y));
    WriteTexel(texels, EditorPickHeaderCount, count);
    WriteTexel(texels, EditorPickHeaderDepthValid, result.depthValid ? 1u : 0u);
    WriteTexel(texels, EditorPickHeaderSceneDepth, platform::BitCast<uint32>(result.sceneDepth));
    WriteTexel(texels, EditorPickHeaderFrameLow, static_cast<uint32>(result.frame & 0xFFFF'FFFFu));
    WriteTexel(texels, EditorPickHeaderFrameHigh, static_cast<uint32>(result.frame >> 32));
    for (uint32 entry = 0; entry < count; ++entry) {
        const usize texel =
            EditorPickHeaderTexels + static_cast<usize>(entry) * EditorPickEntryTexels;
        // Point는 칸마다 있는 종류, Rect는 인스턴스·요소·지형 순이다. 앞 종류를 지난 번호는 뺄셈이
        // 감겨 뒤 배열의 범위를 벗어나므로 아래 비교가 거른다.
        const usize elementAt = point ? entry : entry - instanceCount;
        const usize terrainAt = point ? entry : elementAt - elementCount;
        const uint32 element = (point || entry >= instanceCount) && elementAt < elementCount
                                   ? result.elements[elementAt]
                                   : 0u;
        if (element != 0) {
            WriteTexel(texels, texel, element);
            WriteTexel(texels, texel + 1, EditorPickElementGenerationValue);
            continue;
        }

        const RenderTerrainId terrain =
            (point || entry >= instanceCount + elementCount) && terrainAt < terrainCount
                ? result.terrains[terrainAt]
                : RenderTerrainId{};
        if (!terrain.IsNull()) {
            WriteTexel(texels, texel, terrain.slot.index | EditorPickTerrainMarker);
            WriteTexel(texels, texel + 1, terrain.slot.generation);
            continue;
        }

        WriteTexel(texels, texel, result.instances[entry].slot.index);
        WriteTexel(texels, texel + 1, result.instances[entry].slot.generation);
        if (slotCount != 0) {
            WriteTexel(texels, texel + 2, result.instanceSlots[entry].slot);
            WriteTexel(texels, texel + 3, result.instanceSlots[entry].generation);
        }

        const uint32 section =
            result.sections.IsEmpty() ? EditorPickNoSection : result.sections[entry];
        const uint8 lod = result.lods.IsEmpty() ? EditorPickNoLod : result.lods[entry];
        WriteTexel(texels, texel + 4,
                   (section == EditorPickNoSection ? 0u : section + 1u) |
                       ((lod == EditorPickNoLod ? 0u : lod + 1u) << EditorPickEntryLodShift));
    }

    return Result<void>::Success();
}

Result<void> DecodeEditorPickResult(Span<const uint8> bytes, EditorPickResult& out) noexcept {
    const usize rowBytes = static_cast<usize>(EditorPickResultWidth) * 4;
    if (bytes.Size() < rowBytes || bytes.Size() % rowBytes != 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (ReadTexel(bytes, EditorPickHeaderMagic) != EditorPickMagic ||
        ReadTexel(bytes, EditorPickHeaderVersion) != EditorPickFormatVersion) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint32 kindStatus = ReadTexel(bytes, EditorPickHeaderKindStatus);
    const uint32 kind = kindStatus & 0xFFu;
    const uint32 status = kindStatus >> 8;
    if (kind > EditorPickKindRectValue || status > EditorPickStatusRejectedValue) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint32 count = ReadTexel(bytes, EditorPickHeaderCount);
    const usize texels = bytes.Size() / 4;
    if (count > (texels - EditorPickHeaderTexels) / EditorPickEntryTexels) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const int32 sizeX = static_cast<int32>(ReadTexel(bytes, EditorPickHeaderSizeX));
    const int32 sizeY = static_cast<int32>(ReadTexel(bytes, EditorPickHeaderSizeY));
    // 점 지도는 폭 × 높이 칸이다.
    if (kind == EditorPickKindPointValue && status == EditorPickStatusOkValue &&
        static_cast<int64>(count) != static_cast<int64>(sizeX) * sizeY) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.request = static_cast<uint64>(ReadTexel(bytes, EditorPickHeaderRequestLow)) |
                  (static_cast<uint64>(ReadTexel(bytes, EditorPickHeaderRequestHigh)) << 32);
    out.view.slot.index = ReadTexel(bytes, EditorPickHeaderViewIndex);
    out.view.slot.generation = ReadTexel(bytes, EditorPickHeaderViewGeneration);
    out.kind = static_cast<EditorPickKind>(kind);
    out.status = static_cast<EditorPickStatus>(status);
    out.origin = IntVec2(static_cast<int32>(ReadTexel(bytes, EditorPickHeaderOriginX)),
                         static_cast<int32>(ReadTexel(bytes, EditorPickHeaderOriginY)));
    out.size = IntVec2(sizeX, sizeY);
    out.depthValid = ReadTexel(bytes, EditorPickHeaderDepthValid) != 0;
    out.sceneDepth = platform::BitCast<float>(ReadTexel(bytes, EditorPickHeaderSceneDepth));
    out.frame = static_cast<uint64>(ReadTexel(bytes, EditorPickHeaderFrameLow)) |
                (static_cast<uint64>(ReadTexel(bytes, EditorPickHeaderFrameHigh)) << 32);
    out.instances.Clear();
    out.instanceSlots.Clear();
    out.elements.Clear();
    out.sections.Clear();
    out.lods.Clear();
    out.terrains.Clear();
    const bool point = kind == EditorPickKindPointValue;
    if (auto reserved = out.instances.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = out.instanceSlots.TryReserve(count); !reserved) {
        return reserved;
    }

    if (point) {
        if (auto reserved = out.elements.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = out.terrains.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = out.sections.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = out.lods.TryReserve(count); !reserved) {
            return reserved;
        }
    }

    for (uint32 entry = 0; entry < count; ++entry) {
        const usize texel =
            EditorPickHeaderTexels + static_cast<usize>(entry) * EditorPickEntryTexels;
        const uint32 index = ReadTexel(bytes, texel);
        const uint32 generation = ReadTexel(bytes, texel + 1);
        const EditorPickInstanceSlot slot{ReadTexel(bytes, texel + 2), ReadTexel(bytes, texel + 3)};
        // 섹션 + 1과 LOD + 1이다(0 = 없음 — 점의 인스턴스 칸에만 있다, 49.10절 SP-RN2d).
        const uint32 drawn = ReadTexel(bytes, texel + 4);
        const uint32 section = drawn & EditorPickMaxSectionValue;
        const uint32 lod = drawn >> EditorPickEntryLodShift;
        const bool element = generation == EditorPickElementGenerationValue;
        const bool instance = !element && generation != 0 && (index & EditorPickTerrainMarker) == 0;
        if ((slot.IsNull() && slot.slot != 0) || (!slot.IsNull() && !instance) ||
            lod > EditorPickMaxLodValue || (drawn != 0 && (!point || !instance))) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (point) {
            (void)out.sections.TryPushBack(section == 0 ? EditorPickNoSection : section - 1u);
            (void)out.lods.TryPushBack(lod == 0 ? EditorPickNoLod : static_cast<uint8>(lod - 1u));
        }

        if (element) {
            // 요소 항목이다(id 1–상한).
            if (index == 0 || index > EditorPickMaxElementProxies) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (point) {
                (void)out.instances.TryPushBack(RenderInstanceId{});
                (void)out.instanceSlots.TryPushBack(EditorPickInstanceSlot{});
                (void)out.terrains.TryPushBack(RenderTerrainId{});
            }

            if (auto pushed = out.elements.TryPushBack(index); !pushed) {
                return pushed;
            }

            continue;
        }

        if ((index & EditorPickTerrainMarker) != 0) {
            // 지형 항목이다(generation 0은 null id라 올 수 없다).
            if (generation == 0) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (point) {
                (void)out.instances.TryPushBack(RenderInstanceId{});
                (void)out.instanceSlots.TryPushBack(EditorPickInstanceSlot{});
                (void)out.elements.TryPushBack(0u);
            }

            RenderTerrainId terrain;
            terrain.slot.index = index & ~EditorPickTerrainMarker;
            terrain.slot.generation = generation;
            if (auto pushed = out.terrains.TryPushBack(terrain); !pushed) {
                return pushed;
            }

            continue;
        }

        RenderInstanceId id;
        id.slot.index = index;
        id.slot.generation = generation;
        (void)out.instances.TryPushBack(id);
        (void)out.instanceSlots.TryPushBack(slot);
        if (point) {
            (void)out.elements.TryPushBack(0u);
            (void)out.terrains.TryPushBack(RenderTerrainId{});
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
