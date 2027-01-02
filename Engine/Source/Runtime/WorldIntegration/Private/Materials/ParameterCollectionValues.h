#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Material/ParameterCollectionFlatten.h>

namespace rocks {

// 이름으로 찾고 바꾸는 컬렉션 값 하나다(Docs/Design/MaterialSystem 9.8절). 펼친 컬렉션의 기본값에서
// 시작한다. 에셋과 알림은 모른다(ParameterCollectionSubsystem이 한다).
//
// 사용 예:
//   ParameterCollectionValues values(allocator);
//   if (auto built = values.Build(Move(flat)); !built) { ... }
//   if (auto found = values.Find(fog, false)) {
//       const bool changed = values.Write(found.Value(), LinearColor(0.4f, 0.0f, 0.0f, 0.0f));
//   }
class ParameterCollectionValues {
public:
    // 이름과 종류가 같은 파라미터들이다. Get은 entry의 값을 읽고, Set은 사슬 전부를 바꾼다.
    struct Parameter {
        Name name;
        bool vector = false;
        // Write로 정한 적이 있다(값이 기본값과 같아도 참이다).
        bool assigned = false;
        // 펼친 컬렉션에 가장 가까운 항목이다.
        uint32 entry = 0;
        // 같은 이름의 항목 사슬의 처음이다(nextSame_).
        uint32 firstSame = 0;
    };

    explicit ParameterCollectionValues(Allocator& allocator) noexcept;

    // flat의 기본값으로 채운다. 이름 없는 항목은 자리만 있고 찾을 수 없다. 오류: 할당 실패(그러면
    // 내용은 정해지지 않는다).
    Result<void> Build(FlattenedParameterCollection&& flat) noexcept;

    // 오류: 없는 이름 NotFound, 다른 종류로만 있으면 TypeMismatch.
    Result<uint32> Find(Name name, bool vector) const noexcept;

    Span<const Parameter> Parameters() const noexcept {
        return parameters_.View();
    }

    // scalar면 r이 값이고 나머지는 0이다.
    LinearColor Read(uint32 parameter) const noexcept;
    // 값을 정한다. Read의 결과가 비트로 달라졌으면 참이다.
    bool Write(uint32 parameter, const LinearColor& value) noexcept;
    // 기본값으로 되돌린다. Read의 결과가 달라졌으면 참이다.
    bool Reset(uint32 parameter) noexcept;
    // Reset하면 Read의 결과가 달라지는지다.
    bool DiffersFromDefault(uint32 parameter) const noexcept;

    Span<const Name> ScalarNames() const noexcept {
        return scalarNames_.View();
    }

    Span<const Name> VectorNames() const noexcept {
        return vectorNames_.View();
    }

    Span<const Vec4> Vectors() const noexcept {
        return vectors_.View();
    }

    // Vectors의 자리 배치다(material::MaterialCollectionSignature).
    ContentHash Layout() const noexcept {
        return layout_;
    }

    // float4의 비트가 바뀔 때마다 오른다.
    uint64 Version() const noexcept {
        return version_;
    }

    void SetVersion(uint64 version) noexcept {
        version_ = version;
    }

    // 이름 목록과 Read의 결과가 모두 같은지다.
    bool SameAs(const ParameterCollectionValues& other) const noexcept;
    // other와 이름 목록을 맞바꾼다. SameAs가 참일 때만 부른다. 밖에 준 이름 목록이 새 판으로
    // 바꾼 뒤에도 유효하게 한다.
    void SwapNames(ParameterCollectionValues& other) noexcept;

private:
    struct Key {
        Name name;
        bool vector = false;

        bool operator==(const Key&) const noexcept = default;
    };

    struct KeyHash {
        uint64 operator()(const Key& key) const noexcept {
            return HashCombine(Hash<Name>{}(key.name), key.vector ? 1u : 0u);
        }
    };

    LinearColor ReadFrom(Span<const Vec4> vectors, uint32 entry) const noexcept;
    // 사슬의 항목 하나를 바꾸고, 비트가 달라졌으면 참이다.
    bool Store(uint32 entry, const LinearColor& value) noexcept;

    FlattenedParameterCollection flat_;
    // flat_.vectors가 기본값이고 이것이 지금 값이다.
    Array<Vec4> vectors_;
    Array<Parameter> parameters_;
    // 항목마다 이름과 종류가 같은 다음 항목이다.
    Array<uint32> nextSame_;
    HashMap<Key, uint32, KeyHash> lookup_;
    Array<Name> scalarNames_;
    Array<Name> vectorNames_;
    ContentHash layout_;
    uint64 version_ = 0;
};

} // namespace rocks
