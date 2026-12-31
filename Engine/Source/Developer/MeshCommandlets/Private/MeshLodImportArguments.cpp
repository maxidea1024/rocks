#include "MeshLodImportArguments.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Mesh/StaticMesh/StaticMesh.h>

namespace rocks::commandlet_host {

namespace {

constexpr usize PositionalCount = 3;

struct TextOption {
    StringView name;
    StringView MeshLodImportArguments::* value;
};

constexpr TextOption TextOptions[] = {{"--project", &MeshLodImportArguments::project},
                                      {"--wait", &MeshLodImportArguments::wait}};

// `--이름=값` 하나를 읽는다. 모르는 이름, 빈 값, 두 번째 값이면 거짓이다.
bool ReadOption(StringView argument, MeshLodImportArguments& out) noexcept {
    StringView name;
    StringView value;
    if (!argument.Split("=", name, value, StringComparison::CaseSensitive) || value.IsEmpty()) {
        return false;
    }

    for (const TextOption& option : TextOptions) {
        if (option.name == name) {
            StringView& target = out.*option.value;
            const bool isFirst = target.IsEmpty();
            target = value;
            return isFirst;
        }
    }

    return false;
}

// 한 자리 LOD 번호다. LOD 0은 기본 메시라 받지 않는다.
bool ReadLod(StringView text, uint32& out) noexcept {
    static_assert(StaticMeshMaxLods <= 10, "LOD numbers have one digit");
    if (text.ByteCount() != 1 || text.Data()[0] < '1' || text.Data()[0] > '9') {
        return false;
    }

    out = static_cast<uint32>(text.Data()[0] - '0');
    return out < StaticMeshMaxLods;
}

} // namespace

bool ParseMeshLodImportArguments(Span<const StringView> args,
                                 MeshLodImportArguments& out) noexcept {
    if (args.Size() == 1 && args[0] == "--help") {
        out.isHelp = true;
        return true;
    }

    StringView positional[PositionalCount];
    usize count = 0;
    for (const StringView argument : args) {
        if (argument.StartsWith("--", StringComparison::CaseSensitive)) {
            if (!ReadOption(argument, out)) {
                return false;
            }

            continue;
        }

        if (argument.IsEmpty() || count == PositionalCount) {
            return false;
        }

        positional[count++] = argument;
    }

    uint32 waitMilliseconds = 0;
    if (count != PositionalCount || !ReadLod(positional[1], out.lod) ||
        !ParseWaitMilliseconds(out.wait, waitMilliseconds)) {
        return false;
    }

    out.mesh = positional[0];
    out.source = positional[2];
    return true;
}

} // namespace rocks::commandlet_host
