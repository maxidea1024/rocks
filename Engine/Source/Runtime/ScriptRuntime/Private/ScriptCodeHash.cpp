#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include "ScriptModuleOrder.h"

// 클래스 코드의 해시다(ScriptRuntime::ClassCodeHash — Docs/Design/Terrain 18.7절이 쓴다).
namespace rocks {

namespace {

// 이름을 이루지 않는 글자다. 모듈 경로는 이 글자 뒤에서 시작한다(`Array<Props/Door:State>`).
bool IsCodeNameBreak(char value) noexcept {
    return value == '<' || value == '>' || value == '(' || value == ')' || value == '[' ||
           value == ']' || value == ',' || value == '?' || value == ' ';
}

// 길이를 함께 넣어 경계가 다른 두 목록을 가른다.
void AddCodeText(ContentHasher& hasher, StringView text) noexcept {
    const uint64 count = text.ByteCount();
    uint8 length[sizeof(count)];
    platform::MemoryCopy(length, &count, sizeof(count));
    hasher.Update(length);
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

// 다른 모듈의 선언은 `<경로>:<이름>`으로 적힌다. text에 적힌 모듈마다 visit(모듈 번호)를 부른다.
template <class Visit>
void VisitCodeModules(StringView text, const HashMap<StringView, usize>& paths,
                      Visit&& visit) noexcept {
    usize start = 0;
    for (usize at = 0; at < text.ByteCount(); ++at) {
        const char value = text.Data()[at];
        if (value == ':' && at > start) {
            if (const usize* const module = paths.Find(text.SliceBytes(start, at - start))) {
                visit(*module);
            }
        }

        if (value == ':' || IsCodeNameBreak(value)) {
            start = at + 1;
        }
    }
}

} // namespace

Result<ContentHash> ScriptRuntime::ClassCodeHash(TypeId type) const noexcept {
    using HashResult = Result<ContentHash>;
    const StringView own = ClassModule(type);
    if (own.IsEmpty()) {
        return HashResult::Success(ContentHash{});
    }

    HashMap<StringView, usize> paths(*allocator_);
    // 찾은 모듈의 번호다. 앞에서부터 그 모듈이 import하는 것을 더한다.
    Array<usize> found(*allocator_);
    Array<uint8> isFound(*allocator_);
    if (auto sized = isFound.TryResize(ModuleCount()); !sized) {
        return HashResult::Failure(sized.Error());
    }

    for (usize index = 0; index < ModuleCount(); ++index) {
        const StringView path = detail::ScriptModuleOrderPath(ModuleAt(index));
        isFound[index] = path == own ? 1 : 0;
        if (auto added = paths.InsertOrAssign(path, index); !added) {
            return HashResult::Failure(added.Error());
        }

        if (path == own) {
            if (auto added = found.TryPushBack(index); !added) {
                return HashResult::Failure(added.Error());
            }
        }
    }

    Result<void> grown = Result<void>::Success();
    for (usize next = 0; next < found.Size(); ++next) {
        const sparks::BytecodeModule& module = ModuleAt(found[next]);
        for (usize text = 0; text < module.stringOffsets.Size(); ++text) {
            VisitCodeModules(module.String(static_cast<uint32>(text)), paths,
                             [&](usize other) noexcept {
                                 if (isFound[other] == 0 && grown) {
                                     isFound[other] = 1;
                                     grown = found.TryPushBack(other);
                                 }
                             });
        }

        if (!grown) {
            return HashResult::Failure(grown.Error());
        }
    }

    // 모듈을 더한 순서는 결과에 들지 않는다.
    algo::Sort(found.View(), [this](usize left, usize right) noexcept {
        return StringView::CompareBytes(detail::ScriptModuleOrderPath(ModuleAt(left)),
                                        detail::ScriptModuleOrderPath(ModuleAt(right))) < 0;
    });
    ContentHasher hasher;
    for (const usize index : found) {
        const sparks::BytecodeModule& module = ModuleAt(index);
        AddCodeText(hasher, detail::ScriptModuleOrderPath(module));
        for (const sparks::BytecodeFunction& function : module.functions) {
            AddCodeText(hasher, module.String(function.name));
            hasher.Update(function.bodyHash);
        }
    }

    return HashResult::Success(hasher.Finish());
}

} // namespace rocks
