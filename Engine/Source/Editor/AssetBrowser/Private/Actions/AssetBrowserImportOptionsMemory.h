#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks {

class AssetImporter;
struct AssetImportOptionPreview;

} // namespace rocks

namespace rocks::editor {

// 임포트 창에서 "나머지에도 적용"을 켜고 고른 답이다(Docs/Design/Font 14.6절 2). 임포터마다 칸의
// 경로와 값의 사본을 두므로 창의 내용이 없어져도 남는다. 한 번에 가져오는 파일들 동안만 쓴다.
//
// 사용 예:
//   memory.Remember(importer, options);              // 창이 답했다
//   if (memory.Apply(importer, next)) { /* 묻지 않는다 */ }
class AssetBrowserImportOptionsMemory {
public:
    explicit AssetBrowserImportOptionsMemory(Allocator& allocator) noexcept;

    void Clear() noexcept;
    bool Contains(const AssetImporter& importer) const noexcept;
    void Forget(const AssetImporter& importer) noexcept;
    // options에서 고른 값을 importer의 답으로 적는다. 앞에서 적은 칸은 바꾸고, options에 없는 칸은
    // 둔다. 오류: 할당 실패(importer의 답을 모두 잊는다 — 다음 파일은 다시 묻는다).
    Result<void> Remember(const AssetImporter& importer,
                          const AssetImportOptionPreview& options) noexcept;
    // 적은 답을 options의 고른 후보에 넣는다. 모든 칸의 답이 있고 그 값이 후보에 있으면 참이다.
    // 거짓이면 답이 있는 칸만 바뀐다(물어야 한다).
    bool Apply(const AssetImporter& importer, AssetImportOptionPreview& options) const noexcept;

private:
    struct Answer {
        explicit Answer(Allocator& allocator) noexcept : path(allocator), value(allocator) {
        }

        Answer(Answer&&) noexcept = default;
        Answer& operator=(Answer&&) noexcept = default;

        Guid importer;
        String path;
        String value;
    };

    const Answer* Find(const Guid& importer, StringView path) const noexcept;
    Result<void> Set(const Guid& importer, StringView path, StringView value) noexcept;

    Array<Answer> answers_;
};

} // namespace rocks::editor
