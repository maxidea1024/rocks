#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraph/SoundGraphTypes.h>

// 입력·변수·핀 값이 함께 쓰는 값 필드를 옮기는 내부 도구다(Docs/Design/AudioSystem 3.60a.6절·
// 3.60a.8절). Patch 핀의 기본값 사본과 핀 올리기가 쓴다.
namespace rocks::soundgraph {

// type이 쓰는 값 필드 하나를 from에서 to로 옮긴다. Audio·Trigger는 값이 없다. 두 struct는 같은
// allocator로 만든 것이어야 한다(배열과 글은 옮긴다).
template <class From, class To>
void MoveSoundValue(SoundPinType type, From& from, To& to) noexcept {
    switch (type) {
    case SoundPinType::Audio:
    case SoundPinType::Trigger:
        break;
    case SoundPinType::Float:
        to.floatValue = from.floatValue;
        break;
    case SoundPinType::Int:
        to.intValue = from.intValue;
        break;
    case SoundPinType::Bool:
        to.boolValue = from.boolValue;
        break;
    case SoundPinType::Time:
        to.timeValue = from.timeValue;
        break;
    case SoundPinType::Clip:
        to.clipAsset = from.clipAsset;
        break;
    case SoundPinType::WaveTableBank:
        to.waveTableBankAsset = from.waveTableBankAsset;
        break;
    case SoundPinType::String:
        to.stringValue = Move(from.stringValue);
        break;
    default:
        // WaveTable의 표본도 배열이다.
        to.arrayValue = Move(from.arrayValue);
        break;
    }
}

// record를 value에 읽는다. value는 registry.ObjectAllocator()로 만든 것이다. 오류: 타입 조회,
// Record 손상, 할당 실패.
template <class Struct>
Result<void> LoadSoundRecord(ObjectRegistry& registry, const ObjectAccessContext& access,
                             Allocator& allocator, Span<const uint8> record,
                             Struct& value) noexcept {
    auto lease = registry.Types().AcquireValueType(GeneratedType<Struct>::Id(), TypeKind::Struct);
    return lease ? LoadStructRecord(allocator, registry, access, record, lease.Value(), &value)
                 : Result<void>::Failure(lease.Error());
}

template <class Struct>
Result<Array<uint8>> SaveSoundRecord(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     Allocator& allocator, const Struct& value) noexcept {
    auto lease = registry.Types().AcquireValueType(GeneratedType<Struct>::Id(), TypeKind::Struct);
    return lease ? SaveStructRecord(allocator, registry, access, lease.Value(), &value)
                 : Result<Array<uint8>>::Failure(lease.Error());
}

// 이름과 값이 있는 노드 속성(입력·변수)을 만든다. value의 type 칸을 옮겨 간다. value는
// registry.ObjectAllocator()로 만든 것이다. 오류: 할당 실패, 타입 조회, Record 저장.
template <class Properties>
Result<Array<uint8>> SaveNamedSoundValue(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, Allocator& allocator,
                                         SoundPinType type, StringView name,
                                         SoundPinValue& value) noexcept {
    Properties properties(registry.ObjectAllocator());
    if (auto named = properties.name.TryAssign(name); !named) {
        return Result<Array<uint8>>::Failure(named.Error());
    }

    MoveSoundValue(type, value, properties);
    return SaveSoundRecord(registry, access, allocator, properties);
}

// 두 Record의 byte가 같은지다. 같은 struct를 저장한 Record는 값이 같으면 byte도 같다(NaN 포함).
inline bool SameSoundRecord(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::soundgraph
