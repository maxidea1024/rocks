#pragma once

#include <Animation/Skeleton.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Mesh/Common/MeshSocket.h>

namespace rocks::editor {

// 여러 소켓을 함께 고치는 필드다(Docs/Design/MeshEditor 16.5절 6, 17.8절 2). 스킨 메시의 소켓에는
// Tag가 없다(값은 언제나 기본값이다).
enum class SocketField : uint8 {
    Location,
    Rotation,
    Scale,
    Tag,
};

inline constexpr uint32 SocketFieldCount = 4;
// 벡터와 회전의 성분 수다. 회전의 성분 번호는 ui::RotatorInputBox와 같다(Roll, Pitch, Yaw).
inline constexpr uint32 SocketComponentCount = 3;

// 필드의 도구 이름("relativeLocation")이다.
StringView SocketFieldName(SocketField field) noexcept;
// 도구 이름의 필드다(없으면 빈 값).
Optional<SocketField> FindSocketField(StringView toolName) noexcept;

// 벡터나 회전의 성분 하나다(Tag는 0).
double SocketComponent(const MeshSocket& socket, SocketField field, uint32 component) noexcept;
// 성분 하나를 바꾼다. 바뀌었으면 참이다(Tag는 거짓).
bool SetSocketComponent(MeshSocket& socket, SocketField field, uint32 component,
                        double value) noexcept;

// 기본값인지와 기본값으로 되돌리기다.
bool IsSocketFieldDefault(const MeshSocket& socket, SocketField field) noexcept;
void ResetSocketField(MeshSocket& socket, SocketField field) noexcept;

// 본에 붙은 소켓의 같은 함수들이다.
double SocketComponent(const BoneSocket& socket, SocketField field, uint32 component) noexcept;
bool SetSocketComponent(BoneSocket& socket, SocketField field, uint32 component,
                        double value) noexcept;
bool IsSocketFieldDefault(const BoneSocket& socket, SocketField field) noexcept;
void ResetSocketField(BoneSocket& socket, SocketField field) noexcept;

// 소켓을 to로 복사한다. 오류: 할당 실패.
Result<void> CopySocket(const MeshSocket& from, MeshSocket& to) noexcept;

// 고른 소켓들이 함께 가진 값이다. 서로 다르면 비어 있다.
struct SharedSocketValues {
    explicit SharedSocketValues(Allocator& allocator) noexcept : tag(allocator) {
    }

    Optional<double> components[SocketFieldCount][SocketComponentCount];
    String tag;
    bool sharesTag = false;
    // 하나라도 기본값이 아닌 필드다.
    bool changed[SocketFieldCount] = {};
};

} // namespace rocks::editor
