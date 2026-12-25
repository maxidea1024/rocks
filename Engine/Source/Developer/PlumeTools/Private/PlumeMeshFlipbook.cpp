#include <Base/Compiler.h>

#include <PlumeTools/PlumeMeshFlipbook.h>

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>

#include "PlumeToolsAllocator.h"
#include "PlumeToolsLog.h"

// flipbook 목록 다시 만들기다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.3절).
namespace rocks {

namespace {

// 다시 만들 필드다(10.17.3절).
constexpr StringView FlipbookRebuildFields[] = {"enableMeshFlipbook",   "firstFlipbookFrame",
                                                "flipbookSuffixFormat", "flipbookSuffixNumDigits",
                                                "numFlipbookFrames",    "mesh"};

#if ROCKS_WITH_EDITOR_DATA

// 접미 꼴의 프레임 번호 자리다(UE와 같이 대소문자를 구분한다 — FString::Format의 이름 인자).
constexpr StringView FlipbookToken = "{frame_number}";
constexpr int64 FlipbookDecimalBase = 10;
constexpr int64 FlipbookMaxFrame = static_cast<int64>(NumericLimits<int32>::Max());
// int64 십진 글의 최대 자리 수(19)보다 넉넉한 버퍼다.
constexpr usize FlipbookNumberCapacity = 24;

bool FlipbookIsDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

// 이름에서 찾은 기본 이름과 첫 번호다(7단계).
struct FlipbookBase {
    StringView baseName;
    int64 first = 0;
};

// format을 {frame_number}로 나눈 글 조각들이다(토큰 k개면 조각 k + 1개). 토큰이 없으면 조각 하나다.
Result<void> FlipbookPieces(StringView format, Array<StringView>& pieces) noexcept {
    usize start = 0;
    while (true) {
        const usize found = format.Find(FlipbookToken, StringComparison::CaseSensitive,
                                        StringSearchDirection::FromStart, start);
        const bool last = found == StringView::NotFound || start >= format.ByteCount();
        const usize end = last ? format.ByteCount() : found;
        if (auto pushed = pieces.TryPushBack(format.SliceBytes(start, end - start)); !pushed) {
            return pushed;
        }

        if (last) {
            return Result<void>::Success();
        }

        start = found + FlipbookToken.ByteCount();
    }
}

// name이 p0 d p1 d … d pk로 끝나는가를 뒤에서부터 본다(7단계 — 숫자 열은 가장 길게, 모든 d가 같은
// int32 값). 맞으면 기본 이름은 그 앞부분, 아니면 이름 전체와 첫 번호 0이다.
FlipbookBase FlipbookSplitName(StringView name, Span<const StringView> pieces) noexcept {
    const FlipbookBase whole{name, 0};
    usize end = name.ByteCount();
    int64 value = -1;
    for (usize step = pieces.Size(); step > 0; --step) {
        const StringView piece = pieces[step - 1];
        if (end < piece.ByteCount() ||
            !(name.SliceBytes(end - piece.ByteCount(), piece.ByteCount()) == piece)) {
            return whole;
        }

        end -= piece.ByteCount();
        if (step == 1) {
            break;
        }

        usize start = end;
        while (start > 0 && FlipbookIsDigit(name.Data()[start - 1])) {
            --start;
        }

        if (start == end) {
            return whole;
        }

        int64 digits = 0;
        for (usize index = start; index < end; ++index) {
            digits = digits * FlipbookDecimalBase + (name.Data()[index] - '0');
            if (digits > FlipbookMaxFrame) {
                return whole;
            }
        }

        if (value >= 0 && digits != value) {
            return whole;
        }

        value = digits;
        end = start;
    }

    return FlipbookBase{name.SliceBytes(0, end), value};
}

// frame 번호를 digits 자리까지 앞을 0으로 채운 십진 글이다.
Result<void> FlipbookNumber(int64 frame, uint32 digits, String& out) noexcept {
    char reversed[FlipbookNumberCapacity] = {};
    usize count = 0;
    int64 rest = frame;
    do {
        reversed[count++] = static_cast<char>('0' + rest % FlipbookDecimalBase);
        rest /= FlipbookDecimalBase;
    } while (rest > 0);

    for (uint64 pad = count; pad < digits; ++pad) {
        if (auto appended = out.TryAppend("0"); !appended) {
            return appended;
        }
    }

    for (usize index = count; index > 0; --index) {
        if (auto appended = out.TryAppend(StringView(&reversed[index - 1], 1)); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// 프레임 경로다: 폴더/기본 이름 + 접미 꼴(모든 토큰 자리에 번호 글). hasFolder가 거짓이면(첫 경로에
// `/`가 없음) 이름만이다. 폴더가 빈 글이어도 `/`가 있었으면(`/Name`) `/`를 붙인다.
Result<void> FlipbookFramePath(bool hasFolder, StringView folder, StringView baseName,
                               Span<const StringView> pieces, StringView number,
                               String& out) noexcept {
    if (hasFolder) {
        if (!out.TryAppend(folder) || !out.TryAppend("/")) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (!out.TryAppend(baseName)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < pieces.Size(); ++index) {
        if (index > 0 && !out.TryAppend(number)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (!out.TryAppend(pieces[index])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 원소 하나를 더하고 mesh(빈 handle이면 비움)를 넣는다.
Result<void> FlipbookAdd(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle renderer, PlumeMeshRendererProperties& properties,
                         ObjectHandle mesh) noexcept {
    auto added = registry.AddElement(access, renderer, properties.meshes);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (mesh.IsNull()) {
        return Result<void>::Success();
    }

    return registry.SetElementReference(access, renderer, properties.meshes, added.Value(),
                                        properties.meshes[added.Value()].mesh, mesh);
}

#endif

} // namespace

Result<PlumeMeshFlipbookResult> PlumeRebuildMeshList(ObjectRegistry& registry,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle renderer,
                                                     PlumeMeshFlipbookLookup& lookup) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    auto borrowed = registry.ResolveForWrite<PlumeMeshRendererProperties>(access, renderer);
    if (!borrowed) {
        return Result<PlumeMeshFlipbookResult>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<PlumeMeshFlipbookResult>::Failure(value.Error());
    }

    PlumeMeshRendererProperties& properties = *value.Value();
    PlumeMeshFlipbookResult result;
    // 1) 꺼짐이다.
    if (!properties.enableMeshFlipbook) {
        return Result<PlumeMeshFlipbookResult>::Success(result);
    }

    // 2) 첫 이름과 경로 나누기·첫 번호를 먼저 구해 마지막 번호 범위를 비우기 전에 본다.
    const ObjectHandle first = properties.firstFlipbookFrame.Handle();
    const StringView format = properties.flipbookSuffixFormat.View();
    const int64 frames = static_cast<int64>(properties.numFlipbookFrames);
    Array<StringView> pieces(detail::PlumeToolsAllocator());
    String path(detail::PlumeToolsAllocator());
    StringView folder;
    bool hasFolder = false;
    FlipbookBase base;
    const bool generate = !first.IsNull() && frames > 1;
    if (generate) {
        if (auto split = FlipbookPieces(format, pieces); !split) {
            return Result<PlumeMeshFlipbookResult>::Failure(split.Error());
        }
    }

    const bool hasToken = pieces.Size() > 1;
    if (generate && hasToken) {
        auto firstPath = lookup.PathOf(first);
        if (!firstPath) {
            return Result<PlumeMeshFlipbookResult>::Failure(firstPath.Error());
        }

        path = Move(firstPath.Value());
        const StringView full = path.View();
        const usize slash =
            full.Find("/", StringComparison::CaseSensitive, StringSearchDirection::FromEnd);
        const StringView name = slash == StringView::NotFound
                                    ? full
                                    : full.SliceBytes(slash + 1, full.ByteCount() - slash - 1);
        hasFolder = slash != StringView::NotFound;
        folder = hasFolder ? full.SliceBytes(0, slash) : StringView();
        base = FlipbookSplitName(name, Span<const StringView>(pieces.Data(), pieces.Size()));
        if (base.first + frames - 1 > FlipbookMaxFrame) {
            Log::Error(LogPlumeTools,
                       "Mesh flipbook frame count {Count} from frame {First} exceeds the frame "
                       "number range",
                       frames, base.first);
            return Result<PlumeMeshFlipbookResult>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 3) 비운다. 첫 메시가 없으면 빈 목록이다.
    if (auto cleared = registry.ClearElements(access, renderer, properties.meshes); !cleared) {
        return Result<PlumeMeshFlipbookResult>::Failure(cleared.Error());
    }

    result.status = PlumeMeshFlipbookStatus::Rebuilt;
    if (first.IsNull()) {
        return Result<PlumeMeshFlipbookResult>::Success(result);
    }

    // 4) 첫 원소다.
    if (auto added = FlipbookAdd(registry, access, renderer, properties, first); !added) {
        return Result<PlumeMeshFlipbookResult>::Failure(added.Error());
    }

    if (frames <= 1) {
        return Result<PlumeMeshFlipbookResult>::Success(result);
    }

    // 5) 토큰이 없으면 첫 원소만이다.
    if (!hasToken) {
        Log::Warning(LogPlumeTools, "Mesh flipbook suffix format is missing {{frame_number}}");
        result.status = PlumeMeshFlipbookStatus::MissingFrameNumber;
        return Result<PlumeMeshFlipbookResult>::Success(result);
    }

    // 8) 나머지 프레임이다.
    const Span<const StringView> parts(pieces.Data(), pieces.Size());
    for (int64 frame = base.first + 1; frame <= base.first + frames - 1; ++frame) {
        String number(detail::PlumeToolsAllocator());
        String framePath(detail::PlumeToolsAllocator());
        if (auto made = FlipbookNumber(frame, properties.flipbookSuffixNumDigits, number); !made) {
            return Result<PlumeMeshFlipbookResult>::Failure(made.Error());
        }

        if (auto made = FlipbookFramePath(hasFolder, folder, base.baseName, parts, number.View(),
                                          framePath);
            !made) {
            return Result<PlumeMeshFlipbookResult>::Failure(made.Error());
        }

        auto found = lookup.Find(framePath.View());
        if (!found) {
            return Result<PlumeMeshFlipbookResult>::Failure(found.Error());
        }

        if (found.Value().IsNull()) {
            Log::Warning(LogPlumeTools,
                         "Failed to find static mesh {Path} while creating the mesh flipbook; "
                         "this frame is missing",
                         framePath.View());
            ++result.missingFrames;
        }

        if (auto added = FlipbookAdd(registry, access, renderer, properties, found.Value());
            !added) {
            return Result<PlumeMeshFlipbookResult>::Failure(added.Error());
        }
    }

    return Result<PlumeMeshFlipbookResult>::Success(result);
#else
    (void)registry;
    (void)access;
    (void)renderer;
    (void)lookup;
    return Result<PlumeMeshFlipbookResult>::Failure(ErrorCode::Unsupported);
#endif
}

bool PlumeMeshListRebuildField(StringView field) noexcept {
    for (const StringView name : FlipbookRebuildFields) {
        if (name == field) {
            return true;
        }
    }

    return false;
}

IntVec2 PlumeClampMeshLodRange(IntVec2 range) noexcept {
    constexpr int32 MaxLods = static_cast<int32>(StaticMeshMaxLods);
    int32 low = range.x < 0 ? 0 : (range.x > MaxLods - 1 ? MaxLods - 1 : range.x);
    int32 high = range.y < 1 ? 1 : (range.y > MaxLods ? MaxLods : range.y);
    low = low > high - 1 ? high - 1 : low;
    high = high < low + 1 ? low + 1 : high;
    return IntVec2(low, high);
}

} // namespace rocks
