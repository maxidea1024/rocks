#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <World/EntityRef.h>
#include <World/World.h>

// 컴포넌트 굽기 키다(Docs/Design/Ignis 14.6.2절).
namespace rocks {

Result<LightBakeKey> MakeLightBakeKey(World& world, Allocator& scratch,
                                      ObjectHandle component) noexcept {
    auto ref = world.MakeEntityRef(scratch, component);
    if (!ref) {
        return Result<LightBakeKey>::Failure(ref.Error());
    }

    return Result<LightBakeKey>::Success(
        MakeLightBakeKey(ref.Value().entity, ref.Value().subPath.View()));
}

} // namespace rocks
