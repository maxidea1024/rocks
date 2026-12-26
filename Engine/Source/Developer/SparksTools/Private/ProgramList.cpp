#include "ProgramList.h"
#include <Core/Algorithms.h>
#include <Core/Text/Json.h>
#include <SparksCompiler/PackageManifest.h>

namespace rocks::sparks::tools::detail {

namespace {

// 아직 방문하지 않은 노드·정하지 않은 번호다.
constexpr uint32 ProgramUnset = NumericLimits<uint32>::Max();

// (패키지 이름, import 경로) byte 비교다.
int32 CompareProgramKey(const Compilation& compilation, uint32 left, uint32 right) noexcept {
    const int32 package =
        StringView::CompareBytes(compilation.Manifest(compilation.ModulePackage(left)).Name(),
                                 compilation.Manifest(compilation.ModulePackage(right)).Name());
    return package != 0 ? package
                        : StringView::CompareBytes(compilation.ModuleImportPath(left),
                                                   compilation.ModuleImportPath(right));
}

// Tarjan 반복 걷기의 frame이다(재귀 대신 — 모듈 수만큼 깊어질 수 있다).
struct ProgramFrame {
    uint32 node = 0;
    uint32 edge = 0;
};

bool ProgramFill(Array<uint32>& values, usize count, uint32 value) noexcept {
    if (!values.TryResize(count)) {
        return false;
    }

    for (uint32& item : values) {
        item = value;
    }

    return true;
}

static_assert(BytecodeHashBytes == ContentHash::Bytes, "bytecode hashes are content hashes");

// hash를 text에 소문자 hex 64자로 쓴다.
StringView ProgramHashText(const ContentHash& hash,
                           char (&text)[ContentHash::HexBytes + 1]) noexcept {
    hash.ToHex(text);
    return StringView(text, ContentHash::HexBytes);
}

StringView ProgramHashText(const uint8 (&bytes)[BytecodeHashBytes],
                           char (&text)[ContentHash::HexBytes + 1]) noexcept {
    ContentHash hash;
    for (usize at = 0; at < BytecodeHashBytes; ++at) {
        hash.bytes[at] = bytes[at];
    }

    return ProgramHashText(hash, text);
}

// name(`--out` 기준)을 목록 폴더 기준 경로로 바꿔 `file` 칸으로 적는다. file은 재사용 버퍼다.
bool WriteProgramFile(JsonWriter& writer, String& file, StringView moduleFolder,
                      StringView name) noexcept {
    file.Clear();
    return (moduleFolder.IsEmpty() ||
            (file.TryAppend(moduleFolder).IsOk() && file.TryAppend("/").IsOk())) &&
           file.TryAppend(name).IsOk() && writer.Key("file") && writer.String(file.View());
}

uint32 ProgramLess(uint32 left, uint32 right) noexcept {
    return left < right ? left : right;
}

} // namespace

Result<void> OrderProgram(Allocator& allocator, const Compilation& compilation,
                          Span<const ProgramModule> modules, Array<uint32>& order,
                          Array<uint32>& cycles) noexcept {
    order.Clear();
    cycles.Clear();
    const uint32 count = static_cast<uint32>(modules.Size());
    auto oom = [] { return Result<void>::Failure(ErrorCode::OutOfMemory); };

    // 키 순서(rank)다.
    Array<uint32> byKey(allocator);
    Array<uint32> rank(allocator);
    if (!byKey.TryResize(count) || !rank.TryResize(count)) {
        return oom();
    }

    for (uint32 at = 0; at < count; ++at) {
        byKey[at] = at;
    }

    algo::Sort(byKey.View(), [&](uint32 left, uint32 right) noexcept {
        return CompareProgramKey(compilation, modules[left].module, modules[right].module) < 0;
    });
    for (uint32 at = 0; at < count; ++at) {
        rank[byKey[at]] = at;
    }

    // import 간선(i가 j를 import — j가 먼저)을 CSR로 둔다.
    Array<uint32> local(allocator);
    if (!ProgramFill(local, compilation.ModuleCount(), ProgramUnset)) {
        return oom();
    }

    for (uint32 at = 0; at < count; ++at) {
        local[modules[at].module] = at;
    }

    Array<uint32> edgeStart(allocator);
    Array<uint32> edgeTo(allocator);
    if (!edgeStart.TryResize(usize{count} + 1)) {
        return oom();
    }

    for (uint32 at = 0; at < count; ++at) {
        edgeStart[at] = static_cast<uint32>(edgeTo.Size());
        for (const ImportResolution& import : compilation.ModuleImports(modules[at].module)) {
            const uint32 target =
                import.module < local.Size() ? local[import.module] : ProgramUnset;
            if (target != ProgramUnset && target != at && !edgeTo.TryPushBack(target)) {
                return oom();
            }
        }
    }

    edgeStart[count] = static_cast<uint32>(edgeTo.Size());

    // 강하게 연결된 묶음(Tarjan, 반복)이다.
    Array<uint32> index(allocator);
    Array<uint32> low(allocator);
    Array<uint32> component(allocator);
    Array<uint8> onStack(allocator);
    Array<uint32> stack(allocator);
    Array<ProgramFrame> frames(allocator);
    if (!ProgramFill(index, count, ProgramUnset) || !low.TryResize(count) ||
        !ProgramFill(component, count, ProgramUnset) || !onStack.TryResize(count) ||
        !stack.TryReserve(count) || !frames.TryReserve(count)) {
        return oom();
    }

    for (uint8& flag : onStack) {
        flag = 0;
    }

    uint32 counter = 0;
    uint32 components = 0;
    auto visit = [&](uint32 node) noexcept {
        index[node] = counter;
        low[node] = counter;
        ++counter;
        (void)stack.TryPushBack(node); // 용량을 미리 잡았다
        onStack[node] = 1;
        (void)frames.TryPushBack(ProgramFrame{node, edgeStart[node]});
    };
    for (uint32 start = 0; start < count; ++start) {
        if (index[start] != ProgramUnset) {
            continue;
        }

        visit(start);
        while (!frames.IsEmpty()) {
            ProgramFrame& frame = frames[frames.Size() - 1];
            const uint32 node = frame.node;
            if (frame.edge < edgeStart[node + 1]) {
                const uint32 next = edgeTo[frame.edge++];
                if (index[next] == ProgramUnset) {
                    visit(next);
                } else if (onStack[next] != 0) {
                    low[node] = ProgramLess(low[node], index[next]);
                }

                continue;
            }

            (void)frames.TryPopBack();
            if (!frames.IsEmpty()) {
                const uint32 parent = frames[frames.Size() - 1].node;
                low[parent] = ProgramLess(low[parent], low[node]);
            }

            if (low[node] != index[node]) {
                continue;
            }

            uint32 member = ProgramUnset;
            do {
                member = stack[stack.Size() - 1];
                (void)stack.TryPopBack();
                onStack[member] = 0;
                component[member] = components;
            } while (member != node);

            ++components;
        }
    }

    // 묶음마다 구성원(키 순)·가장 앞선 키·남은 의존 수·의존하는 묶음이다.
    Array<uint32> memberStart(allocator);
    Array<uint32> members(allocator);
    Array<uint32> firstRank(allocator);
    Array<uint32> pending(allocator);
    Array<uint32> dependentStart(allocator);
    Array<uint32> dependents(allocator);
    Array<uint32> cursor(allocator);
    Array<uint8> placed(allocator);
    if (!ProgramFill(memberStart, usize{components} + 1, 0) || !members.TryResize(count) ||
        !ProgramFill(firstRank, components, ProgramUnset) || !ProgramFill(pending, components, 0) ||
        !ProgramFill(dependentStart, usize{components} + 1, 0) ||
        !dependents.TryResize(edgeTo.Size()) || !cursor.TryResize(usize{components} + 1) ||
        !placed.TryResize(components) || !order.TryReserve(count) || !cycles.TryReserve(count)) {
        return oom();
    }

    for (uint32 at = 0; at < count; ++at) {
        ++memberStart[component[at] + 1];
        firstRank[component[at]] = ProgramLess(firstRank[component[at]], rank[at]);
    }

    for (uint32 at = 0; at < components; ++at) {
        memberStart[at + 1] += memberStart[at];
        placed[at] = 0;
    }

    for (uint32 at = 0; at <= components; ++at) {
        cursor[at] = memberStart[at];
    }

    for (const uint32 module : byKey) {
        members[cursor[component[module]]++] = module;
    }

    // 묶음 사이 간선: from 묶음은 to 묶음이 놓인 뒤에 놓는다.
    for (uint32 from = 0; from < count; ++from) {
        for (uint32 edge = edgeStart[from]; edge < edgeStart[from + 1]; ++edge) {
            const uint32 to = edgeTo[edge];
            if (component[from] != component[to]) {
                ++pending[component[from]];
                ++dependentStart[component[to] + 1];
            }
        }
    }

    for (uint32 at = 0; at < components; ++at) {
        dependentStart[at + 1] += dependentStart[at];
    }

    for (uint32 at = 0; at <= components; ++at) {
        cursor[at] = dependentStart[at];
    }

    for (uint32 from = 0; from < count; ++from) {
        for (uint32 edge = edgeStart[from]; edge < edgeStart[from + 1]; ++edge) {
            const uint32 to = edgeTo[edge];
            if (component[from] != component[to]) {
                dependents[cursor[component[to]]++] = component[from];
            }
        }
    }

    // 놓을 수 있는 묶음 중 가장 앞선 키의 묶음을 차례로 놓는다(묶음 사이는 순환이 없다).
    uint32 cycle = 0;
    for (uint32 step = 0; step < components; ++step) {
        uint32 next = ProgramUnset;
        for (uint32 at = 0; at < components; ++at) {
            if (placed[at] == 0 && pending[at] == 0 &&
                (next == ProgramUnset || firstRank[at] < firstRank[next])) {
                next = at;
            }
        }

        placed[next] = 1;
        const bool cyclic = memberStart[next + 1] - memberStart[next] > 1;
        for (uint32 at = memberStart[next]; at < memberStart[next + 1]; ++at) {
            (void)order.TryPushBack(members[at]); // 용량을 미리 잡았다
            (void)cycles.TryPushBack(cyclic ? cycle : NoProgramCycle);
        }

        cycle += cyclic ? 1 : 0;
        for (uint32 at = dependentStart[next]; at < dependentStart[next + 1]; ++at) {
            --pending[dependents[at]];
        }
    }

    return Result<void>::Success();
}

Result<void> AppendProgramList(StringBuilderBase& out, const Compilation& compilation,
                               Span<const ProgramModule> modules, Span<const uint32> order,
                               Span<const uint32> cycles, StringView moduleFolder,
                               const ProgramDeclarations& declarations) noexcept {
    char hex[ContentHash::HexBytes + 1];
    String file(out.GetAllocator());
    JsonWriter writer(out);
    const StringView strip = CodeStripName(compilation.Strip());
    bool ok = writer.BeginObject() && writer.Key("format") && writer.Int64(ProgramListFormat);
    if (ok && !strip.IsEmpty()) {
        ok = writer.Key("strip") && writer.String(strip);
    }

    if (ok && !declarations.file.IsEmpty()) {
        ok = writer.Key("declarations") && writer.BeginObject() &&
             WriteProgramFile(writer, file, moduleFolder, declarations.file.View()) &&
             writer.Key("fileHash") && writer.String(ProgramHashText(declarations.fileHash, hex)) &&
             writer.EndObject();
    }

    ok = ok && writer.Key("modules") && writer.BeginArray();
    for (usize at = 0; ok && at < order.Size(); ++at) {
        const ProgramModule& entry = modules[order[at]];
        const uint32 module = entry.module;
        ok = writer.BeginObject() && writer.Key("package") &&
             writer.String(compilation.Manifest(compilation.ModulePackage(module)).Name()) &&
             writer.Key("path") && writer.String(compilation.ModuleImportPath(module));
        ok = ok && WriteProgramFile(writer, file, moduleFolder, entry.file.View());
        ok = ok && writer.Key("fileHash") && writer.String(ProgramHashText(entry.fileHash, hex)) &&
             writer.Key("contentHash") &&
             writer.String(ProgramHashText(entry.bytecode->contentHash, hex)) &&
             writer.Key("interfaceHash") &&
             writer.String(ProgramHashText(entry.bytecode->interfaceHash, hex));
        if (ok && cycles[at] != NoProgramCycle) {
            ok = writer.Key("cycle") && writer.Int64(cycles[at]);
        }

        ok = ok && writer.EndObject();
    }

    ok = ok && writer.EndArray() && writer.EndObject();
    return writer.Finish();
}

} // namespace rocks::sparks::tools::detail
