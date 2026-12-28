#pragma once

#include "UserListState.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 목록 파일의 이름과 상한이다. 글은 정적 수명이어야 한다.
struct UserListFileNames {
    // 파일 이름과, 형식이 틀린 원본을 남기는 이름이다.
    StringView file;
    StringView rejected;
    // 로그에 쓰는 목록 이름이다(예: "recent project list").
    StringView label;
    // 읽는 최대 크기다(넘으면 읽지 못한 파일이다).
    uint64 maxBytes = 0;
};

// 사용자 폴더의 작은 JSON 목록 파일 하나를 읽고 쓴다(Docs/Design/RocksStrata 30장 STD125 —
// 최근 프로젝트와 만든 위치가 함께 쓴다). 사용자의 목록을 잃지 않는 규칙을 맡는다: 형식이 틀린
// 원본은 거부 원본으로 남기고, 읽지 못한 파일은 덮어쓰지 않으며, 저장은 원자적이다. 내용의 형식은
// 쓰는 쪽이 본다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   auto state = file.Read(directory, bytes);
//   if (state && state.Value() == UserListState::Loaded && !IsValid(bytes)) {
//       file.Reject(Move(bytes));
//   }
//   ... auto saved = file.Write(json.View());
//
// 수명: allocator는 이 객체보다 오래 산다. 스레드: 한 스레드(UI 스레드)에서만 쓴다.
class UserListFile {
public:
    UserListFile(Allocator& allocator, const UserListFileNames& names) noexcept;

    UserListFile(const UserListFile&) = delete;
    UserListFile& operator=(const UserListFile&) = delete;

    // directory의 파일을 bytes에 읽는다(앞 내용은 버린다). 뒤 Write는 같은 폴더에 쓴다. 없으면
    // Missing, 읽지 못하면 Error 로그와 함께 Unreadable로 성공한다. 오류: 빈 directory
    // InvalidArgument, 할당 실패.
    Result<UserListState> Read(StringView directory, Array<uint8>& bytes) noexcept;

    // 읽은 내용의 형식이 틀렸다. 다음 Write가 bytes를 거부 원본 이름으로 먼저 남긴다.
    void Reject(Array<uint8>&& bytes) noexcept;

    // 쓸 수 있는지다. 오류: Read 전 NotReady, 읽지 못한 파일 Unsupported(처음 한 번 Error 로그).
    Result<void> CheckWritable() noexcept;

    // json을 원자적으로 쓴다. 오류: CheckWritable의 오류, 쓰기 오류(Error 로그), 할당 실패.
    Result<void> Write(StringView json) noexcept;

private:
    Allocator& allocator_;
    UserListFileNames names_;
    String directory_;
    Array<uint8> rejected_;
    bool read_ = false;
    bool hasRejected_ = false;
    bool unreadable_ = false;
    bool unreadableReported_ = false;
};

} // namespace rocks::editor
