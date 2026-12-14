#pragma once

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <World/Subsystem.h>

namespace rocks {

// Subsystem catalog의 로그 범주다(올리기 거부·남은 등록 경고).
inline constexpr LogCategory LogSubsystemCatalog{"World.SubsystemCatalog"};

// SubsystemCatalog::Add가 돌려주는 등록 번호다(0은 없음). Remove에 그대로 넘긴다.
struct SubsystemCatalogToken {
    uint32 value = 0;

    bool IsValid() const noexcept {
        return value != 0;
    }
};

// 적재된 모듈이 내놓는 Subsystem 설명 목록이다(Docs/Design/EngineRuntime 40장 ERD135 — UE는 묶음
// 초기화 때 Base의 파생 클래스를 리플렉션으로 모두 찾는다. Rocks Subsystem은
// 설명(SubsystemType)이라 모듈이 자기 설명을 올린다). 소유 모듈(World·Gameplay)의 Startup이 만들어
// 호스트 서비스로 올리고, 다른 모듈은 자기 Startup에서 Add·Shutdown에서 Remove한다(보통
// SubsystemCatalogOffer로). GameInstanceClient가 GameInstanceConfig::moduleSubsystems로 시작할 때
// Collect로 복사한다.
//
// 사용 예(모듈 Startup — 설명 배열은 정적 수명):
//   static const WorldSubsystemType types[] = {PhysicsWorldSubsystem::Type()};
//   auto token = catalog.Add("Physics", Span<const WorldSubsystemType>(types));
//   ...
//   catalog.Remove(token.Value());   // Shutdown
//
// 계약:
// - types는 Remove까지 살아 있어야 한다(Span을 빌린다). owner는 진단용 모듈 이름이고 복사한다.
// - Add 오류(아무것도 올리지 않는다): key·create가 없는 항목 InvalidArgument, 같은 Span 안 키 중복
//   InvalidArgument, 다른 등록이 이미 올린 키 AlreadyExists(Error 로그에 두 owner), 할당 실패.
// - 모르는 token의 Remove는 Warning이다. 소멸 때 남은 등록은 owner마다 Warning이다.
// - 스레드: 모듈 로더 스레드(게임 스레드) 전용이다(내부 동기화 없음).
template <class Base>
class SubsystemCatalog {
public:
    using Type = SubsystemType<Base>;

    // allocator는 등록 목록·owner 문자열용이며 이 객체보다 오래 살아야 한다. kind는 진단용 정적
    // 문자열(예: "World")이다.
    SubsystemCatalog(Allocator& allocator, const char* kind) noexcept
        : allocator_(allocator), kind_(kind), entries_(allocator) {
    }

    ~SubsystemCatalog() {
        for (const Entry& entry : entries_) {
            Log::Warning(LogSubsystemCatalog,
                         "The {Kind} subsystem catalog is destroyed while module {Owner} still "
                         "offers {Count} subsystems",
                         kind_, entry.owner.View(), static_cast<uint64>(entry.types.Size()));
        }
    }

    SubsystemCatalog(const SubsystemCatalog&) = delete;
    SubsystemCatalog& operator=(const SubsystemCatalog&) = delete;

    const char* Kind() const noexcept {
        return kind_;
    }

    // owner가 types를 올린다. 오류는 위 계약.
    Result<SubsystemCatalogToken> Add(StringView owner, Span<const Type> types) noexcept {
        for (usize index = 0; index < types.Size(); ++index) {
            const Type& type = types[index];
            if (type.key == nullptr || type.create == nullptr) {
                Log::Error(
                    LogSubsystemCatalog,
                    "Module {Owner} offers a {Kind} subsystem ({Subsystem}) without a key or "
                    "create function",
                    owner, kind_, type.name);
                return Result<SubsystemCatalogToken>::Failure(ErrorCode::InvalidArgument);
            }

            for (usize earlier = 0; earlier < index; ++earlier) {
                if (types[earlier].key == type.key) {
                    Log::Error(LogSubsystemCatalog,
                               "Module {Owner} offers the {Kind} subsystem "
                               "{Subsystem} twice",
                               owner, kind_, type.name);
                    return Result<SubsystemCatalogToken>::Failure(ErrorCode::InvalidArgument);
                }
            }

            if (const Entry* existing = FindEntry(type.key); existing != nullptr) {
                Log::Error(LogSubsystemCatalog,
                           "Module {Owner} offers the {Kind} subsystem {Subsystem}, which module "
                           "{Existing} already offers",
                           owner, kind_, type.name, existing->owner.View());
                return Result<SubsystemCatalogToken>::Failure(ErrorCode::AlreadyExists);
            }
        }

        Entry entry(allocator_);
        if (auto copied = entry.owner.TryAssign(owner); !copied) {
            return Result<SubsystemCatalogToken>::Failure(copied.Error());
        }

        entry.types = types;
        entry.token = nextToken_;
        if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
            return Result<SubsystemCatalogToken>::Failure(pushed.Error());
        }

        SubsystemCatalogToken token;
        token.value = nextToken_++;
        return Result<SubsystemCatalogToken>::Success(token);
    }

    // Add가 준 token의 등록을 뺀다(남은 등록의 순서는 그대로다).
    void Remove(SubsystemCatalogToken token) noexcept {
        for (usize index = 0; index < entries_.Size(); ++index) {
            if (entries_[index].token == token.value) {
                (void)entries_.TryRemoveAt(index);
                return;
            }
        }

        Log::Warning(LogSubsystemCatalog, "The {Kind} subsystem catalog has no offer {Token}",
                     kind_, token.value);
    }

    // 올라온 설명을 Add 순서(모듈 시작 순서 = 의존 순서)로 out 끝에 붙인다. 실패는 할당 실패뿐이다.
    Result<void> Collect(Array<Type>& out) const noexcept {
        for (const Entry& entry : entries_) {
            if (auto appended = out.TryAppend(entry.types); !appended) {
                return appended;
            }
        }

        return Result<void>::Success();
    }

    // key를 올린 모듈 이름이다(없으면 빈 값 — 진단용).
    StringView OwnerOf(SubsystemKey key) const noexcept {
        const Entry* entry = FindEntry(key);
        return entry != nullptr ? entry->owner.View() : StringView();
    }

    usize OfferCount() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : owner(allocator) {
        }

        String owner;
        Span<const Type> types;
        uint32 token = 0;
    };

    const Entry* FindEntry(SubsystemKey key) const noexcept {
        for (const Entry& entry : entries_) {
            for (const Type& type : entry.types) {
                if (type.key == key) {
                    return &entry;
                }
            }
        }

        return nullptr;
    }

    Allocator& allocator_;
    const char* kind_;
    Array<Entry> entries_;
    uint32 nextToken_ = 1;
};

} // namespace rocks
