#include "CheatConsoleText.h"

#include <Base/NumericLimits.h>
#include <Core/Text/NumberText.h>
#include <Object/ObjectRegistry.h>

// 객체 콘솔의 객체 지정 풀기·만들기다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.5절
// CV8-D4).
namespace rocks::cheat_console {

namespace {

// 객체가 없다는 뜻의 Registry 오류다(그 밖은 그대로 돌려준다).
bool MeansMissing(ErrorCode error) noexcept {
    return error == ErrorCode::NotFound || error == ErrorCode::InvalidArgument ||
           error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

Result<ObjectHandle> Missing(ErrorCode error) noexcept {
    return Result<ObjectHandle>::Failure(MeansMissing(error) ? ErrorCode::NotFound : error);
}

usize FindColon(StringView text, usize from) noexcept {
    usize at = from;
    while (at < text.ByteCount() && text.Data()[at] != ':') {
        ++at;
    }

    return at;
}

// 10진 uint32 텍스트를 읽는다(범위 밖·형식 오류면 false).
bool ReadUint32(StringView text, uint32& out) noexcept {
    auto parsed = TryParseInt64(text);
    if (!parsed || parsed.Value() < 0 ||
        parsed.Value() > static_cast<int64>(NumericLimits<uint32>::Max())) {
        return false;
    }

    out = static_cast<uint32>(parsed.Value());
    return true;
}

} // namespace

Result<ObjectHandle> FindConsoleObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       StringView text) noexcept {
    const usize size = text.ByteCount();
    if (size != 0 && text.Data()[0] == '#') {
        const usize colon = FindColon(text, 1);
        uint32 slot = 0;
        uint32 generation = 0;
        if (colon == size || !ReadUint32(text.SliceBytes(1, colon - 1), slot) ||
            !ReadUint32(text.SliceBytes(colon + 1, size - colon - 1), generation) ||
            generation == 0) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        const ObjectHandle handle{registry.HandleDomain(), slot, generation};
        // 살아 있는지는 Outer 조회로 본다(되살아난 자리·회수된 세대는 StaleHandle).
        if (auto outer = registry.GetOuter(access, handle); !outer) {
            return Missing(outer.Error());
        }

        return Result<ObjectHandle>::Success(handle);
    }

    const usize colon = FindColon(text, 0);
    const StringView name = text.SliceBytes(0, colon);
    if (name.IsEmpty()) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    auto top = registry.FindChild(access, ObjectHandle{}, name);
    if (!top) {
        return Missing(top.Error());
    }

    if (colon == size) {
        return top;
    }

    auto found =
        registry.FindObject(access, top.Value(), text.SliceBytes(colon + 1, size - colon - 1));
    if (!found) {
        return Missing(found.Error());
    }

    return found;
}

Result<void> AppendConsoleDesignation(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle object, Allocator& allocator,
                                      String& out) noexcept {
    String candidate(allocator);
    auto outermost = registry.GetOutermost(access, object);
    if (outermost) {
        if (auto named = registry.GetName(access, outermost.Value(), candidate); !named) {
            if (named.Error() == ErrorCode::OutOfMemory) {
                return named;
            }

            candidate.Clear();
        }

        if (!candidate.IsEmpty() && outermost.Value() != object) {
            Result<void> pathed = candidate.TryAppend(":");
            if (pathed) {
                pathed = registry.GetObjectPath(access, object, candidate);
            }

            if (!pathed) {
                if (pathed.Error() == ErrorCode::OutOfMemory) {
                    return pathed;
                }

                candidate.Clear();
            }
        }
    }

    // 다시 풀어 같은 객체일 때만 쓴다(이름에 `:`가 있거나 이름 없는 중간 객체면 왕복하지 않는다).
    if (!candidate.IsEmpty()) {
        auto found = FindConsoleObject(registry, access, candidate.View());
        if (!found || found.Value() != object) {
            candidate.Clear();
        }
    }

    return out.TryAppend(candidate.IsEmpty() ? StringView("-") : candidate.View());
}

} // namespace rocks::cheat_console
