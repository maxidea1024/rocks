#pragma once

#include <AssetDatabase/AssetCopyUse.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Platform/File.h>

namespace rocks {

// 저장하지 않은 편집본 하나다: asset의 쿠킹이 저장된 파일 대신 path를 읽는다. original이 있으면
// asset은 셸 색인에 없는 미리보기 사본이다(EPS19 — original의 내용을 asset의 이름으로 쿠킹한다).
struct EditedCopy {
    explicit EditedCopy(Allocator& allocator) noexcept : path(allocator), previewPath(allocator) {
    }

    AssetId asset{};
    AssetId original{};
    // 미리보기 사본을 어떻게 보이는가다.
    AssetCopyUse use{};
    // EditorPackageSet::WriteCopy·WriteAliasCopy가 쓴 asset id 사본의 절대 경로다.
    String path;
    // 미리보기 사본의 논리 경로다(편집본이면 빈다).
    String previewPath;
    // path에서 읽은 항목이다. 준비할 폐포를 고를 때 저장된 파일의 타입과 의존 대신 쓴다. 읽지
    // 못했으면 비고, 그때는 저장된 파일(원본)의 것으로 고른다 — 그 사본의 준비는 어차피 실패한다.
    Optional<AssetIndexEntry> entry;
};

// 미리보기 사본의 논리 경로 previewPath에 맞는 Content 상대 파일 이름을 out에 둔다. 오류: 할당
// 실패.
Result<void> MakePreviewCopyFileName(StringView previewPath, String& out) noexcept;

// 미리보기 사본 asset의 논리 경로를 out에 둔다("/Game/EditorPreview_<id 32자리>"). 그 파일은 없다.
// 쿠킹 쪽 색인과 패키지 집합이 사본을 부르는 이름이다. 오류: 할당 실패.
Result<void> MakePreviewCopyPath(AssetId asset, String& out) noexcept;

// 편집본이 있는 패키지 파일의 읽기만 사본으로 돌리는 파일 시스템이다(Docs/Design/AssetSystem
// 22.10절 EPS16). 원천은 색인 스냅숏·내용 해시·패키지 열기를 모두 이것으로 하므로 셋이 늘 같은 판을
// 본다. 쓰기와 그 밖의 경로는 inner 그대로다.
//
// 사용 예(일을 넘기기 직전 — 준비 스레드가 쉰다):
//   EditedCopyFileSystem::Table table(allocator);
//   if (auto made = EditedCopyFileSystem::MakeTable(allocator, copies.View(), index, table);
//       !made) { return made; }
//   files.SetTable(Move(table));   // 그 뒤 스냅숏의 편집본 항목을 다시 읽는다
//
// 수명: inner는 이 객체보다 오래 산다. 스레드: SetTable은 다른 스레드가 읽지 않을 때만 부른다. 그
// 밖의 함수는 표를 읽기만 하므로 inner가 허용하면 동시에 부를 수 있다.
class EditedCopyFileSystem final : public platform::FileSystem {
public:
    // 돌리기 한 줄이다.
    struct Row {
        explicit Row(Allocator& allocator) noexcept
            : fileName(allocator), from(allocator), to(allocator) {
        }

        AssetId asset{};
        AssetMount mount = AssetMount::Game;
        // 마운트 Content 아래 이름이다(스냅숏 항목 다시 읽기).
        String fileName;
        // 저장된 파일과 사본의 절대 경로다.
        String from;
        String to;
    };

    using Table = Array<Row>;

    EditedCopyFileSystem(Allocator& allocator, platform::FileSystem& inner) noexcept
        : inner_(inner), table_(allocator) {
    }

    EditedCopyFileSystem(const EditedCopyFileSystem&) = delete;
    EditedCopyFileSystem& operator=(const EditedCopyFileSystem&) = delete;

    // copies에서 index의 파일 자리로 표를 만든다. 미리보기 사본은 그 논리 경로의 자리다. 색인에
    // 없거나 같은 id 파일이 둘인 에셋은 뺀다(그 에셋은 쿠킹하지 못한다). 오류: 할당 실패, 색인
    // 조회의 그 밖 오류.
    static Result<void> MakeTable(Allocator& allocator, Span<const EditedCopy> copies,
                                  const AssetIndex& index, Table& out) noexcept;

    void SetTable(Table&& table) noexcept;

    Span<const Row> Rows() const noexcept {
        return table_.View();
    }

    // 표가 path로 돌리는 줄이 있는지다.
    bool ReadsCopy(StringView path) const noexcept;

    // --- platform::FileSystem ---
    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override;
    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override;
    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override;
    platform::FileStatus Stat(const char* path, usize pathBytes,
                              platform::FileInfo& info) noexcept override;
    platform::FileStatus DirectoryExists(const char* path, usize pathBytes,
                                         bool& exists) noexcept override;
    platform::FileStatus MakeDirectory(const char* path, usize pathBytes) noexcept override;
    platform::FileStatus DeleteDirectory(const char* path, usize pathBytes) noexcept override;
    platform::FileStatus EnumerateDirectory(const char* path, usize pathBytes,
                                            platform::DirectoryVisitor visitor,
                                            void* context) noexcept override;
    platform::FileStatus Move(const char* from, usize fromBytes, const char* to, usize toBytes,
                              bool replaceExisting) noexcept override;
    platform::FileStatus Copy(const char* from, usize fromBytes, const char* to, usize toBytes,
                              bool replaceExisting) noexcept override;
    platform::FileStatus Replace(const char* from, usize fromBytes, const char* to,
                                 usize toBytes) noexcept override;
    platform::FileStatus SetModifiedTime(const char* path, usize pathBytes,
                                         int64 modifiedTicks) noexcept override;
    platform::FileStatus SyncDirectory(const char* path, usize pathBytes) noexcept override;

private:
    // 읽을 경로다(편집본이 있으면 사본).
    StringView Target(const char* path, usize pathBytes) const noexcept;

    platform::FileSystem& inner_;
    Table table_;
};

} // namespace rocks
