#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

#include "Workspace.h"

// 디버그 어댑터가 아는 원문 파일이다(Docs/Design/SparksDebugger.ko.md 6.2절). 편집기의 파일 경로와
// 게임의 모듈 경로를 잇고, 파일이 실행 중인 모듈의 원문인지 hash로 본다.
namespace rocks::sparks::tools::detail {

struct DapSourceFile {
    explicit DapSourceFile(Allocator& allocator) noexcept
        : key(allocator), path(allocator), module(allocator) {
    }

    String key;    // 경로 비교 key(LspPathKey)
    String path;   // 편집기에 주는 경로
    String module; // 모듈 경로(`Combat.Score`)
    ContentHash hash;
    uint32 index = 0; // Snapshot()->Files()의 번호
};

class DapSources final {
public:
    explicit DapSources(Allocator& allocator) noexcept
        : allocator_(&allocator), roots_(allocator), schemas_(allocator), files_(allocator) {
    }

    // 폴더를 모두 잊는다(다시 붙을 때). 읽은 원문은 다음 Refresh까지 남는다.
    void ClearFolders() noexcept {
        roots_.Clear();
        schemas_.Clear();
    }

    // 작업 공간 폴더를 더한다.
    Result<void> AddRoot(StringView path) noexcept;

    // 엔진 binding schema 폴더를 더한다. 상대 경로는 첫 작업 공간 폴더 아래다(AddRoot 먼저). 식을
    // 컴파일할 때 쓴다.
    Result<void> AddSchema(StringView folder) noexcept;

    // 폴더 아래 패키지의 원문을 다시 읽는다. 읽지 못하면 problem에 한 문장을 쓰고 false이며 앞
    // 목록이 남는다. 실패: 할당 실패.
    Result<bool> Refresh(platform::FileSystem& files, StringBuilderBase& problem) noexcept;

    // 편집기 경로의 파일이다(작업 공간의 Sparks 모듈이 아니면 nullptr). 실패: 할당 실패.
    Result<const DapSourceFile*> FindPath(StringView path) const noexcept;

    // 모듈 경로의 파일이다. 다른 패키지에 같은 경로가 있으면 hash(16진 글자)가 맞는 것을 고르고,
    // 맞는 것이 없으면 처음 것이다. 없으면 nullptr다.
    const DapSourceFile* FindModule(StringView module, StringView hash) const noexcept;

    // 마지막 Refresh 뒤에 파일이 바뀌었는지다(읽을 수 없으면 바뀐 것이다). 실패: 할당 실패.
    Result<bool> IsEdited(platform::FileSystem& files, const DapSourceFile& file) const noexcept;

    // 마지막 Refresh가 읽은 작업 공간이다(아직 없으면 nullptr). 다음 Refresh까지 유효하다.
    Workspace* Snapshot() noexcept {
        return workspace_.Get();
    }

private:
    Allocator* allocator_;
    Array<String> roots_;
    Array<String> schemas_;
    UniquePtr<Workspace> workspace_;
    Array<DapSourceFile> files_;
};

// file의 원문이 hash(16진 글자)의 모듈과 같은지다.
bool DapIsSameSource(const DapSourceFile& file, StringView hash) noexcept;

} // namespace rocks::sparks::tools::detail
