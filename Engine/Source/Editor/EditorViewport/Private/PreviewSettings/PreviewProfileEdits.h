#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/PropertyPathSchema.h>
#include <Meta/TypeSchema.h>

namespace rocks {

struct FieldValue;

} // namespace rocks

namespace rocks::editor {

class SettingsSectionEditing;
struct AssetPreviewSettings;
struct CommandHeader;
struct CommandResult;
struct PreviewRigState;

// 미리보기 프로필을 고치는 동작이다(Docs/Design/MeshEditor 13.7절 2 — UE
// SAdvancedPreviewDetailsTab의 단추·콤보, RocksStrata 48.4절 4 — viewport의 조명 조작). 동작마다
// 설정 편집 기록의 실행 취소 하나이고, 도중에 실패하면 앞서 쓴 것을 되돌린다. editing은 이 객체보다
// 오래 산다. UI 스레드 전용이다.
//
// 사용 예:
//   PreviewProfileEdits edits(allocator, *editing);
//   if (auto added = edits.Add(); !added) { /* Warning */ }
class PreviewProfileEdits {
public:
    PreviewProfileEdits(Allocator& allocator, SettingsSectionEditing& editing) noexcept
        : allocator_(allocator), editing_(editing) {
    }

    // 기본값 프로필을 목록 끝에 넣고 고른다. 이름은 "Profile_{번호}"다(번호는 지금 프로필 수에서
    // 시작해 겹치지 않을 때까지 올린다 — UE). 오류: 쓸 층이 없음 PermissionDenied, 값을 읽지 못함
    // NotReady, 편집 명령의 오류.
    Result<void> Add() noexcept;
    // source 프로필의 값을 끝에 넣은 새 프로필로 복사하고 고른다. 이름은 Add와 같다. 오류: 없는
    // 번호 InvalidArgument, 그 밖은 Add와 같다.
    Result<void> Clone(usize source) noexcept;
    // 프로필을 지우고 앞 프로필(없으면 첫 프로필)을 고른다. 오류: 없는 번호 InvalidArgument, 그
    // 밖은 Add와 같다.
    Result<void> Remove(usize index) noexcept;
    // 프로필을 고른다. 이미 골랐으면 기록하지 않는다. 오류는 Remove와 같다.
    Result<void> Select(usize index) noexcept;
    // 고른 프로필의 조명 상태를 바꾼다. 다른 값만 쓰고, 같거나 목록이 비었으면 기록하지 않는다.
    // 오류는 Add와 같다.
    Result<void> SetRig(const PreviewRigState& rig) noexcept;

private:
    // 대리 객체의 `value.{멤버}[index].…` 경로를 짓는 버퍼다.
    struct Path {
        PathStep steps[MaxPropertyPathSteps]{};
        usize count = 0;

        PropertyPath View() const noexcept {
            return PropertyPath{Span<const PathStep>(steps, count)};
        }
    };

    // 지금 값이다(읽지 못하면 null).
    const AssetPreviewSettings* Value() noexcept;
    // 쓸 수 있고 읽히면 그 값이다.
    Result<const AssetPreviewSettings*> Writable() noexcept;
    Result<String> UniqueName(const AssetPreviewSettings& settings) const noexcept;
    // 목록 끝에 프로필을 넣고(source가 있으면 그 값을 복사) 이름을 준 뒤 고른다.
    Result<void> Append(StringView title, const usize* source) noexcept;
    Result<void> AppendInside(uint64 transaction, usize added, StringView name,
                              const usize* source) noexcept;
    Result<void> RemoveInside(uint64 transaction, usize index) noexcept;
    // 필드를 옮기는 차례다: bool을 모두 켜고, 나머지 값을 쓰고, bool의 제 값을 쓴다.
    enum class CopyStep : uint8 {
        TurnOn,
        Values,
        Switches
    };
    // from 아래 schema 필드를 to 아래로 하나씩 옮긴다(struct 멤버는 안으로 들어간다). skip은
    // 건너뛸 필드 이름이다.
    Result<void> CopyFields(uint64 transaction, const TypeSchema& schema, const Path& from,
                            const Path& to, StringView skip) noexcept;
    Result<void> CopyFieldsOf(CopyStep step, uint64 transaction, const TypeSchema& schema,
                              const Path& from, const Path& to, StringView skip) noexcept;
    Result<void> SetSelected(uint64 transaction, usize index) noexcept;
    Result<void> SetName(uint64 transaction, usize index, StringView name) noexcept;
    // index 프로필의 field에 값을 쓴다.
    Result<void> SetNumber(uint64 transaction, usize index, StringView field, float value) noexcept;
    Result<void> SetFlag(uint64 transaction, usize index, StringView field, bool value) noexcept;
    Result<void> SetField(uint64 transaction, usize index, StringView field,
                          const FieldValue& value) noexcept;

    // Transaction 하나 안에서 edit(transaction)을 부른다. 실패하면 모두 되돌린다.
    template <class Edit>
    Result<void> Transact(StringView title, Edit&& edit) noexcept;
    CommandHeader Header(uint64 transaction) noexcept;
    static Result<void> Finish(const CommandResult& result) noexcept;

    // `value.profiles`다. index를 주면 그 원소다.
    static Path ProfilesPath() noexcept;
    static Path ProfilePath(usize index) noexcept;

    Allocator& allocator_;
    SettingsSectionEditing& editing_;
    uint64 requests_ = 0;
};

} // namespace rocks::editor
