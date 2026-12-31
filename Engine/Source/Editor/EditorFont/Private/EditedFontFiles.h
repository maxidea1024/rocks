#pragma once

#include "EditedFontFile.h"

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 열린 FontFace 패키지의 글꼴 파일을 읽어 나눠 준다(Docs/Design/Font 17.9절 2). 쓰는 이가 있는 동안
// 같은 파일을 다시 읽지 않으므로, hinting만 바꾼 편집은 원본을 읽지 않고 글자 경로도 같은 자료로
// 본다. 읽지 못한 파일은 내용이 바뀔 때까지 같은 오류를 준다(편집마다 다시 읽고 로그를 남기지
// 않게).
//
// 사용 예:
//   auto file = files.Open(packages, assetId, face.sourceData);
//   if (file) { desc.data = file.Value()->data; }
//
// 스레드: 게임 lane.
class EditedFontFiles final {
public:
    explicit EditedFontFiles(Allocator& allocator) noexcept;

    EditedFontFiles(const EditedFontFiles&) = delete;
    EditedFontFiles& operator=(const EditedFontFiles&) = delete;

    // asset 패키지의 원본 source다. 오류: 원본이 없거나(빈 source) 패키지가 열려 있지 않음
    // NotFound, 글꼴이 아니거나 손상됨 Unsupported·CorruptData, 읽기와 할당의 오류.
    Result<SharedPtr<const EditedFontFile>> Open(const EditorPackageSet& packages, AssetId asset,
                                                 const BulkDataRef& source) noexcept;

private:
    // 에셋 하나의 마지막 파일이다.
    struct Entry {
        AssetId asset{};
        BulkDataRef source{};
        WeakPtr<const EditedFontFile> file;
        // 다시 읽어도 같은 오류다(None이면 file을 본다).
        ErrorCode error = ErrorCode::None;
    };

    Result<SharedPtr<const EditedFontFile>> Read(const EditorPackageSet& packages, AssetId asset,
                                                 const BulkDataRef& source) noexcept;

    Allocator& allocator_;
    Array<Entry> entries_;
};

} // namespace rocks::editor
