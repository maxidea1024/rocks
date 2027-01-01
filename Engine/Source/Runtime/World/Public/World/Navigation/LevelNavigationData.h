#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Optional.h>

namespace rocks {

// 편입하는 레벨의 navigation 데이터 byte다(LevelAdoptOptions::navigationData —
// Docs/Design/Navigation 8.6.1절). 비면 데이터가 없는 레벨이다. World는 형식을 모르고
// NavigationSystem::OnLevelAdopting에 넘기기만 한다.
//
// 수명: Own으로 만든 값은 byte를 스스로 쥔다. Borrow로 만든 값은 남의 byte를 가리키기만 한다. 그
// byte는 Level이 World에서 내려갈 때까지 살아 있어야 한다(보통 LevelAdoptOptions::keepAlive가
// 쥔다). 옮기면 원본은 빈다. byte 자체는 자리를 옮기지 않는다.
//
// 사용 예:
//   options.navigationData = LevelNavigationData::Own(Move(decoded));
//   options.navigationData = LevelNavigationData::Borrow(packageBytes);   // keepAlive가 쥔 byte
class LevelNavigationData {
public:
    LevelNavigationData() noexcept = default;

    LevelNavigationData(LevelNavigationData&& other) noexcept
        : owned_(Move(other.owned_)), bytes_(other.bytes_) {
#if ROCKS_WITH_EDITOR_DATA
        outdated_ = other.outdated_;
#endif
        other.Release();
    }

    LevelNavigationData& operator=(LevelNavigationData&& other) noexcept {
        if (this != &other) {
            owned_ = Move(other.owned_);
            bytes_ = other.bytes_;
#if ROCKS_WITH_EDITOR_DATA
            outdated_ = other.outdated_;
#endif
            other.Release();
        }

        return *this;
    }

    LevelNavigationData(const LevelNavigationData&) = delete;
    LevelNavigationData& operator=(const LevelNavigationData&) = delete;
    ~LevelNavigationData() = default;

    static LevelNavigationData Own(Array<uint8>&& bytes) noexcept {
        LevelNavigationData data;
        data.owned_.Emplace(Move(bytes));
        data.bytes_ = data.owned_.Value().View();
        return data;
    }

    static LevelNavigationData Borrow(Span<const uint8> bytes) noexcept {
        LevelNavigationData data;
        data.bytes_ = bytes;
        return data;
    }

    Span<const uint8> Bytes() const noexcept {
        return bytes_;
    }

    // byte를 스스로 쥐는지다(Own). 거짓이면 남의 byte를 가리키거나 비었다.
    bool IsOwned() const noexcept {
        return owned_.HasValue();
    }

    bool IsEmpty() const noexcept {
        return bytes_.IsEmpty();
    }

    // byte를 놓고 빈 값이 된다.
    void Release() noexcept {
        owned_.Reset();
        bytes_ = {};
#if ROCKS_WITH_EDITOR_DATA
        outdated_ = false;
#endif
    }

#if ROCKS_WITH_EDITOR_DATA
    // 저장할 때 이미 레벨보다 낡아 있던 데이터인지다(Docs/Design/Navigation 15.6절). 레벨을 여는
    // 편집기가 정하고, 편집 World의 navigation system이 읽는다.
    void SetOutdated(bool outdated) noexcept {
        outdated_ = outdated;
    }

    bool IsOutdated() const noexcept {
        return outdated_;
    }
#endif

private:
    Optional<Array<uint8>> owned_;
    Span<const uint8> bytes_{};
#if ROCKS_WITH_EDITOR_DATA
    bool outdated_ = false;
#endif
};

} // namespace rocks
