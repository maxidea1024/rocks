// render target 콘솔 명령의 인자(Docs/Design/Terrain 17.6절).
#include "TerrainTargetArguments.h"

#include "../Commandlets/TerrainCommandOption.h"
#include "../Commandlets/TerrainCommandOptions.h"
#include "TerrainTargetRequest.h"

#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

namespace {

using Usage = Result<Optional<TerrainCommandUsage>>;

inline constexpr StringView OptionPrefix = "--";

constexpr bool IsSeparator(char character) noexcept {
    return character == ' ' || character == '\t' || character == '\r' || character == '\n';
}

} // namespace

Usage SplitTerrainTargetLine(StringView line, Array<String>& arguments) noexcept {
    const char* const text = line.Data();
    const usize size = line.ByteCount();
    usize at = 0;
    while (true) {
        while (at < size && IsSeparator(text[at])) {
            ++at;
        }

        if (at == size) {
            return Usage::Success({});
        }

        String argument(TerrainAllocator());
        bool isQuoted = false;
        while (at < size && (isQuoted || !IsSeparator(text[at]))) {
            // 따옴표나 공백까지를 한 번에 더한다. 자르는 곳이 ASCII라 UTF-8 글자를 나누지 않는다.
            const usize start = at;
            while (at < size && text[at] != '"' && (isQuoted || !IsSeparator(text[at]))) {
                ++at;
            }

            if (auto added = argument.TryAppend(line.SliceBytes(start, at - start)); !added) {
                return Usage::Failure(added.Error());
            }

            if (at < size && text[at] == '"') {
                isQuoted = !isQuoted;
                ++at;
            }
        }

        if (isQuoted) {
            return Usage::Success(
                TerrainCommandUsage{.reason = "a quotation mark is not closed", .argument = line});
        }

        if (auto added = arguments.TryPushBack(Move(argument)); !added) {
            return Usage::Failure(added.Error());
        }
    }
}

Usage ReadTerrainTargetRequest(TerrainTargetOperation operation, const Array<String>& arguments,
                               TerrainTargetRequest& request) noexcept {
    StringView target;
    Array<StringView> given(TerrainAllocator());
    for (const String& argument : arguments) {
        const StringView view = argument.View();
        if (target.IsEmpty() && !view.StartsWith(OptionPrefix)) {
            target = view;
        } else if (auto added = given.TryPushBack(view); !added) {
            return Usage::Failure(added.Error());
        }
    }

    StringView terrain;
    StringView layer;
    StringView paint;
    bool isRedOnly = false;
    const bool usesWeights = IsTerrainTargetWeights(operation);
    TerrainCommandOption options[] = {
        {.name = "--terrain", .value = &terrain},
        {.name = "--layer", .value = &layer},
        usesWeights ? TerrainCommandOption{.name = "--paint", .value = &paint, .isRequired = true}
                    : TerrainCommandOption{.name = "--red-only", .flag = &isRedOnly}};
    auto wrong = ReadTerrainCommandOptions(given.View(), options);
    if (!wrong || wrong.Value()) {
        return wrong;
    }

    if (target.IsEmpty()) {
        return Usage::Success(
            TerrainCommandUsage{.reason = "missing argument", .argument = "<render target>"});
    }

    request.operation = operation;
    request.channels = isRedOnly ? TerrainHeightChannels::Red : TerrainHeightChannels::RedGreen;
    auto copied = request.target.TryAssign(target);
    if (copied) {
        copied = request.terrain.TryAssign(terrain);
    }

    if (copied) {
        copied = request.layer.TryAssign(layer);
    }

    if (copied) {
        copied = request.paint.TryAssign(paint);
    }

    return copied ? Usage::Success({}) : Usage::Failure(copied.Error());
}

} // namespace rocks
