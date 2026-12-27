#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/RetargetBuildCache.h>
#include <PoseRetarget/RetargetBuildOptions.h>
#include <PoseRetarget/RetargetTemplate.h>

namespace rocks {

class ObjectRegistry;

// 리타깃 에셋 하나의 실행 사본을 켠 프로필의 조합마다 만들어 둔다(Docs/Design/PoseRetarget 5.2절).
// 처음 찾는 조합만 만든다. 만드는 값을 한 프레임에 치르지 않으려면 쓸 조합을 미리 찾아 둔다.
//
// 에셋의 소유 스레드에서만 쓴다. 준 사본은 어느 스레드에서도 읽고, 이 객체보다 오래 살아도 된다.
//
//   RetargetVariants variants(assets, asset, allocator);            // 에셋마다
//   auto usual = variants.Find(access);                             // isActiveByDefault인 것
//   const Name crouched[] = {names.crouch};
//   auto made = variants.Find(access, crouched);                    // 프로필이 바뀔 때만
//   if (!made) { return made.Error(); }
//   auto binding = bindings.Find(made.Value(), {source, target});   // RetargetBindingSet
class ROCKS_POSERETARGET_API RetargetVariants {
public:
    // 갖고 있는 조합의 상한이다. 넘으면 가장 오래 찾지 않은 것을 놓고, 처음 놓을 때 경고한다.
    static constexpr usize MaxKept = 16;

    // assets와 allocator는 이 객체보다 오래 살아야 한다. 에셋을 붙들지 않으므로 쓰는 쪽이 붙든다.
    RetargetVariants(ObjectRegistry& assets, ObjectHandle retarget, Allocator& allocator) noexcept;
    RetargetVariants(const RetargetVariants&) = delete;
    RetargetVariants& operator=(const RetargetVariants&) = delete;

    // isActiveByDefault인 프로필을 켠 사본이다. 오류: BuildRetargetTemplate의 것.
    Result<SharedPtr<const RetargetTemplate>> Find(const ObjectAccessContext& access) noexcept;

    // profiles만 켠 사본이다. 뒤의 것이 앞의 것을 덮는다. 비우면 아무것도 켜지 않는다. 없는 이름은
    // 이름마다 한 번 경고하고 건너뛴다. 켜지는 프로필과 차례가 같으면 같은 사본을 준다. 오류:
    // BuildRetargetTemplate의 것.
    Result<SharedPtr<const RetargetTemplate>> Find(const ObjectAccessContext& access,
                                                   Span<const Name> profiles) noexcept;

    // 만든 것을 모두 놓는다. 에셋이나 rig를 고쳤으면 부른다. 스스로 알아채지 않는다.
    void Reset() noexcept;

    // 갖고 있는 조합의 수다.
    usize KeptCount() const noexcept {
        return variants_.Size();
    }

private:
    struct Variant {
        // 켠 프로필의 번호다. 켜는 차례다.
        Array<uint32> active;
        SharedPtr<const RetargetTemplate> made;
    };

    Result<SharedPtr<const RetargetTemplate>>
    FindWith(const ObjectAccessContext& access, const RetargetBuildOptions& options) noexcept;
    Result<void> Keep(Array<uint32> active, const SharedPtr<const RetargetTemplate>& made) noexcept;

    ObjectRegistry& assets_;
    ObjectHandle retarget_;
    Allocator& allocator_;
    RetargetBuildCache cache_;
    // 마지막으로 찾은 것이 맨 뒤다.
    Array<Variant> variants_;
    // 에셋의 잘못을 이미 알렸는지다.
    bool isChecked_ = false;
    // 조합이 너무 많다고 이미 알렸는지다.
    bool warnedLimit_ = false;
};

} // namespace rocks
