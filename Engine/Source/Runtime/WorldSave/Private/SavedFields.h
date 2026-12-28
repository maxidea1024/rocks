#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ConstructionContext;
class ObjectRegistry;
class TypeLease;

} // namespace rocks

// 객체 하나의 저장 필드(FieldFlags::SaveGame)를 읽고 쓰는 일이다(Docs/Design/SaveGame.ko.md 7.1절
// SV-D25·D27). 최상위 필드의 표시만 본다. 표시가 있는 struct는 통째로 저장한다(SaveData와 같다).
namespace rocks::world_save {

// 로그에 적을 객체의 자리다.
struct SavedObjectName {
    Guid entity;
    // Actor에서부터의 이름 경로다. Actor 자신이면 비어 있다.
    StringView path;
};

// 저장 필드 하나의 값 해시다. 레벨이 준 값과 달라졌는지 본다.
struct SavedFieldHash {
    Guid field;
    uint64 hash = 0;
    // 되돌린 값이다. 레벨이 준 값을 모르므로 비교하지 않고 늘 다시 담는다.
    bool restored = false;
};

// 저장 표시가 있는 필드인지다. 저장하지 않는 종류(Transient, EditorOnly)면 거짓이다.
bool IsSavedField(const FieldSchema& field) noexcept;

// type에 저장 필드가 있는지다.
bool HasSavedFields(const TypeLease& type) noexcept;

// object의 저장 필드를 모두 담은 Record다(스키마 순서). leaveOut의 필드는 뺀다. 다른 객체를
// 가리키는 강한 참조가 있으면 Error 로그 뒤 InvalidArgument다. 약한 참조는 null로 담는다.
ROCKS_WORLDSAVE_API Result<Array<uint8>>
EncodeSavedFields(Allocator& allocator, ObjectRegistry& registry, const ObjectAccessContext& access,
                  ObjectHandle object, const SavedObjectName& name,
                  Span<const Guid> leaveOut = {}) noexcept;

// record의 필드마다 해시를 구해 out 뒤에 붙인다(Record 순서).
ROCKS_WORLDSAVE_API Result<void> HashSavedFields(Allocator& allocator, Span<const uint8> record,
                                                 Array<SavedFieldHash>& out) noexcept;

// record에서 baseline과 달라졌거나 되돌린 필드만 남긴 Record다. 남은 필드가 없으면 빈 배열이다.
// baseline에 없는 필드(게임 중에 스크립트를 다시 읽어 생긴 것)는 남긴다.
ROCKS_WORLDSAVE_API Result<Array<uint8>>
KeepChangedFields(Allocator& allocator, Span<const uint8> record,
                  Span<const SavedFieldHash> baseline) noexcept;

// 공개 전 객체에 record의 값을 쓴다. 지금 클래스에 없거나 저장 표시가 빠진 필드는 건너뛴다. 이
// 객체의 값을 쓸 수 없으면 Error 로그 뒤 거짓이고 객체는 그대로다. 실패는 transaction을 이어 갈 수
// 없을 때뿐이다(할당 등). applied는 비우고 실제로 쓴 최상위 필드의 ID를 담는다. 옛 버전이면 옮긴
// 뒤의 ID다.
ROCKS_WORLDSAVE_API Result<bool> ApplySavedFields(Allocator& allocator,
                                                  ConstructionContext& transaction,
                                                  ObjectHandle staged, Span<const uint8> record,
                                                  const SavedObjectName& name,
                                                  Array<Guid>& applied) noexcept;

} // namespace rocks::world_save
