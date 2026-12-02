#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 입력에서 결정적 Guid를 만드는 결합 함수다(Docs/Design/WorldEditing.ko.md WE-D14,
// Docs/Design/Prefab 3.4절). 같은 도메인·같은 입력이면 늘 같은 값이고, 도메인이나 입력 하나라도
// 다르면 다른 값이다. 프리팹 노드의 파생 Entity ID, 레벨 인스턴스의 Entity
// ID(DeriveGuid(levelInstanceGuid, entityGuid)), 쿠커가 만드는 Actor의 ID가 쓴다. 무작위 Guid는
// Core TryNewGuid다.
//
// 형식: 엔진 콘텐츠 해시(ContentHasher — BLAKE3-256)에 [u32 도메인 길이][도메인 byte]를 넣고,
// 입력마다 [u32 길이][byte]를 이어 넣는다(길이는 little-endian). 길이 접두가 있어 입력 경계를 옮긴
// 조합이 같은 byte열을 만들지 않는다. 결과 32 byte의 앞 8 byte를 high, 다음 8 byte를 low로
// 읽는다(big-endian). Guid는 [high big-endian 8 byte][low big-endian 8 byte]로 넣는다(GuidBytes).
// 결과가 0(빈 Guid)일 확률은 2^-128이라 따로 처리하지 않는다.
//
// 도메인은 용도마다 다른 고정 문자열이다("Rocks.World.LevelInstanceEntity.v1"처럼 버전을 붙인다 —
// 형식을 바꾸면 버전을 올린다).
//
// 사용 예:
//   const Guid id = DeriveGuid("Rocks.World.LevelInstanceEntity.v1", instance, entity);
//   const GuidByteArray source = GuidBytes(sourceEntity);
//   const Span<const uint8> parts[] = {source.View(), Span<const uint8>(key)};
//   const Guid cooked = DeriveGuid("Rocks.World.CookedEntity.v1", parts);
namespace rocks {

// Guid를 해시 입력용 16 byte로 쓴다([high big-endian][low big-endian]).
struct GuidByteArray {
    uint8 bytes[16] = {};

    Span<const uint8> View() const noexcept {
        return Span<const uint8>(bytes, sizeof(bytes));
    }
};

ROCKS_CONTENTHASHING_API GuidByteArray GuidBytes(const Guid& value) noexcept;

// domain과 parts(순서대로)로 Guid를 만든다. domain이 비어 있어도 된다(빈 문자열도 하나의
// 도메인이다).
ROCKS_CONTENTHASHING_API Guid DeriveGuid(StringView domain,
                                         Span<const Span<const uint8>> parts) noexcept;

// Guid 둘을 결합한다(GuidBytes(first), GuidBytes(second) 순서의 parts와 같다).
ROCKS_CONTENTHASHING_API Guid DeriveGuid(StringView domain, const Guid& first,
                                         const Guid& second) noexcept;

} // namespace rocks
