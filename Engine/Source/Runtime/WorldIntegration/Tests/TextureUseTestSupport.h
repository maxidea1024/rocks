#pragma once

#include "RenderSceneTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <WorldIntegration/Textures/TextureUseRecorder.h>

// 텍스처 사용 기록 시험의 가짜 기록자와 장면이다(Docs/Design/TextureStreaming 5.7.4절).
namespace rocks::test::texture_use_test_support {

using namespace rocks::test::render_scene_test_support;

// 부른 것을 그대로 적는다. 죽은 id를 받으면 시험이 실패한다.
class RecordedTextureUses final : public TextureUseRecorder {
public:
    struct User {
        explicit User(Allocator& allocator) noexcept : uses(allocator) {
        }

        bool live = false;
        uint32 generation = 0;
        uint32 world = 0;
        TextureUserPlace place;
        Array<TextureUse> uses;
        // 다음 TakeSharperTextures가 참이다.
        bool sharper = false;
    };

    explicit RecordedTextureUses(Allocator& allocator) noexcept
        : allocator_(allocator), users_(allocator), unmeasured_(allocator) {
    }

    Result<TextureUserId> AddUser(uint32 world, const TextureUserPlace& place,
                                  Span<const TextureUse> uses) noexcept override {
        ++adds;
        if (failure != ErrorCode::None) {
            return Result<TextureUserId>::Failure(failure);
        }

        CHECK(IsValid(place));
        User user(allocator_);
        user.live = true;
        user.generation = 1;
        user.world = world;
        user.place = place;
        CHECK(Store(user, uses));
        CHECK(users_.TryPushBack(Move(user)));
        return Result<TextureUserId>::Success(
            TextureUserId{SlotHandle{static_cast<uint32>(users_.Size() - 1), 1}});
    }

    Result<void> SetUses(TextureUserId id, Span<const TextureUse> uses) noexcept override {
        ++sets;
        if (failure != ErrorCode::None) {
            return Result<void>::Failure(failure);
        }

        User* user = Find(id);
        CHECK(user != nullptr && Store(*user, uses));
        return Result<void>::Success();
    }

    Result<void> MoveUser(TextureUserId id, const TextureUserPlace& place) noexcept override {
        ++moves;
        if (failure != ErrorCode::None) {
            return Result<void>::Failure(failure);
        }

        User* user = Find(id);
        CHECK(user != nullptr && IsValid(place));
        user->place = place;
        return Result<void>::Success();
    }

    void RemoveUser(TextureUserId id) noexcept override {
        ++removes;
        User* user = Find(id);
        CHECK(user != nullptr);
        user->live = false;
    }

    // settled가 거짓이면 replaced도 쓰는 텍스처만 기다리지 않는다.
    bool IsUserSettled(TextureUserId id, TextureUserId replaced) noexcept override {
        ++asks;
        const User* user = Find(id);
        const User* drawn = Find(replaced);
        CHECK((id.IsNull() || user != nullptr) && (replaced.IsNull() || drawn != nullptr));
        if (settled || user == nullptr) {
            return true;
        }

        for (const TextureUse& use : user->uses) {
            bool shown = false;
            for (usize index = 0; drawn != nullptr && index < drawn->uses.Size(); ++index) {
                shown = shown || drawn->uses[index].texture == use.texture;
            }

            if (!shown) {
                return false;
            }
        }

        return true;
    }

    bool TakeSharperTextures(TextureUserId id) noexcept override {
        User* user = Find(id);
        const bool sharper = user != nullptr && user->sharper;
        if (sharper) {
            user->sharper = false;
        }

        return sharper;
    }

    uint64 SharperRevision() const noexcept override {
        return sharperRevision_;
    }

    // 살아 있는 index번째 사용자의 텍스처가 선명해졌다.
    void MarkSharper(usize index) noexcept {
        for (User& user : users_) {
            if (user.live && index-- == 0) {
                user.sharper = true;
                ++sharperRevision_;
                return;
            }
        }

        CHECK(false);
    }

    Result<void> AddUnmeasuredUser(AssetId texture) noexcept override {
        if (failure != ErrorCode::None) {
            return Result<void>::Failure(failure);
        }

        CHECK(!texture.IsNull());
        return unmeasured_.TryPushBack(texture);
    }

    void RemoveUnmeasuredUser(AssetId texture) noexcept override {
        for (usize index = 0; index < unmeasured_.Size(); ++index) {
            if (unmeasured_[index] == texture) {
                CHECK(unmeasured_.TryRemoveAtSwap(index));
                return;
            }
        }

        // 더한 적 없는 것을 뺐다.
        CHECK(false);
    }

    // texture의 크기를 재지 않는 사용자 수다.
    usize UnmeasuredCount(AssetId texture) const noexcept {
        usize count = 0;
        for (const AssetId& user : unmeasured_) {
            count += user == texture ? 1u : 0u;
        }

        return count;
    }

    // 살아 있는 index번째 사용자다(없으면 null).
    const User* Live(usize index = 0) const noexcept {
        for (const User& user : users_) {
            if (user.live && index-- == 0) {
                return &user;
            }
        }

        return nullptr;
    }

    usize LiveCount() const noexcept {
        usize count = 0;
        for (const User& user : users_) {
            count += user.live ? 1u : 0u;
        }

        return count;
    }

    // 살아 있는 index번째 사용자가 texture를 쓰는 기록이다(없으면 null).
    const TextureUse* UseOf(AssetId texture, usize index = 0) const noexcept {
        const User* user = Live(index);
        if (user == nullptr) {
            return nullptr;
        }

        for (const TextureUse& use : user->uses) {
            if (use.texture == texture) {
                return &use;
            }
        }

        return nullptr;
    }

    // 계수가 factor인, 잰 기록이 하나 있는가다.
    bool Measures(AssetId texture, float factor, usize index = 0) const noexcept {
        const TextureUse* use = UseOf(texture, index);
        return use != nullptr && use->kind == TextureUseKind::Measured &&
               use->texelFactor > factor * 0.9999f && use->texelFactor < factor * 1.0001f;
    }

    // 가상 텍스처의 페이지에 그리는 사용자(쓰임이 모두 FixedSize)의 살아 있는 번호다. 없으면
    // LiveCount()다.
    usize PageUser() const noexcept {
        const usize count = LiveCount();
        for (usize index = 0; index < count; ++index) {
            const User& user = *Live(index);
            usize fixed = 0;
            for (const TextureUse& use : user.uses) {
                fixed += use.kind == TextureUseKind::FixedSize ? 1u : 0u;
            }

            CHECK(fixed == 0 || fixed == user.uses.Size());
            if (fixed != 0) {
                return index;
            }
        }

        return count;
    }

    // 페이지의 사용자가 texture를 texels 크기로 쓰는가다.
    bool Fixes(AssetId texture, double texels) const noexcept {
        const TextureUse* use = UseOf(texture, PageUser());
        return use != nullptr && use->kind == TextureUseKind::FixedSize &&
               math::Abs(static_cast<double>(use->texelFactor) - texels) <= texels * 1.0e-4;
    }

    void ClearCounts() noexcept {
        adds = sets = moves = removes = asks = 0;
    }

    // None이 아니면 더하기와 바꾸기, 재지 않는 사용자 더하기가 이 오류로 실패한다.
    ErrorCode failure = ErrorCode::None;
    // 거짓이면 새로 쓰는 텍스처가 아직 올라오지 않은 것이다(IsUserSettled).
    bool settled = true;
    uint32 adds = 0;
    uint32 sets = 0;
    uint32 moves = 0;
    uint32 removes = 0;
    uint32 asks = 0;

private:
    static bool IsValid(const TextureUserPlace& place) noexcept {
        return place.bounds.IsValid() && place.margin >= 0.0f && math::IsFinite(place.margin);
    }

    static bool Store(User& user, Span<const TextureUse> uses) noexcept {
        user.uses.Clear();
        return user.uses.TryAppend(uses).IsOk();
    }

    User* Find(TextureUserId id) noexcept {
        // null id의 번호는 첫 사용자의 것과 같다.
        const usize index = id.slot.index;
        return !id.IsNull() && index < users_.Size() && users_[index].live ? &users_[index]
                                                                           : nullptr;
    }

    Allocator& allocator_;
    Array<User> users_;
    Array<AssetId> unmeasured_;
    uint64 sharperRevision_ = 0;
};

// 가짜 기록자를 쓰는 장면이다.
struct TextureUseRig : SceneRig {
    TextureUseRig() noexcept : recorded(allocator) {
        resources.textureUses = &recorded;
    }

    // 장면이 사라지면서 기록을 뺀다. 기록자보다 먼저 없앤다.
    ~TextureUseRig() {
        secondWorld.Reset();
        world.Reset();
        connection.Reset();
        CHECK(recorded.LiveCount() == 0);
    }

    bool Step(bool accepted = true) noexcept {
        RenderSceneFrame frame;
        if (!Frame(frame)) {
            return false;
        }

        connection->Commit(accepted);
        return Settle();
    }

    // 컴포넌트의 지금 bounds가 index번째 사용자의 것과 같은가다.
    template <class T>
    bool BoundsMatch(ObjectHandle component, usize index = 0) noexcept {
        const RecordedTextureUses::User* user = recorded.Live(index);
        return user != nullptr && IsTrue(world->With<T>(component, [user](T& value) noexcept {
                   const ComponentBounds bounds = value.Bounds();
                   return user->place.bounds.min == bounds.origin - bounds.boxExtent &&
                          user->place.bounds.max == bounds.origin + bounds.boxExtent;
               }));
    }

    RecordedTextureUses recorded;
};

inline MeshUvDensity DensityOf(float density) noexcept {
    MeshUvDensity made;
    made.initialized = density > 0.0f;
    made.localUvDensities[0] = density;
    return made;
}

} // namespace rocks::test::texture_use_test_support
