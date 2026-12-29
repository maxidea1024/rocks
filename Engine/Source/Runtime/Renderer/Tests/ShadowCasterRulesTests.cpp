#include <Base/InitializerList.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/ShadowCasterRules.h>
#include <TestSupport/Test.h>

// 그림자 view가 받는 물체 규칙 시험이다(Docs/Design/Renderer 30.6.6절 RS7e2c).
namespace shadow_caster_rules_tests_file {

using namespace rocks;
using render::CanCastShadow;
using render::ShadowCasterSet;
using render::UnbuiltCasterRule;

namespace {

constexpr uint32 Movable = render::RenderInstanceCastShadow;
constexpr uint32 UnbakedStatic = Movable | render::RenderInstanceCastsStaticShadow;
constexpr uint32 BakedStatic = UnbakedStatic | render::RenderInstanceBakedOccluder;

} // namespace

// 두 집합은 겹치지 않고 합치면 모두다. 굽지 않은 정적 물체는 움직이는 물체와 같은 쪽이다.
TEST(ShadowCasterRules_SetsPartitionCasters) {
    for (const uint32 flags : {Movable, UnbakedStatic, BakedStatic}) {
        CHECK(CanCastShadow(flags, ShadowCasterSet::All, UnbuiltCasterRule::Draw));
        CHECK(CanCastShadow(flags, ShadowCasterSet::Baked, UnbuiltCasterRule::Draw) !=
              CanCastShadow(flags, ShadowCasterSet::Unbaked, UnbuiltCasterRule::Draw));
    }

    CHECK(CanCastShadow(Movable, ShadowCasterSet::Unbaked, UnbuiltCasterRule::Draw));
    CHECK(CanCastShadow(UnbakedStatic, ShadowCasterSet::Unbaked, UnbuiltCasterRule::Draw));
    CHECK(CanCastShadow(BakedStatic, ShadowCasterSet::Baked, UnbuiltCasterRule::Draw));
}

// 굽기가 유효하면 구운 뒤에 더한 정적 물체만, 유효하지 않으면 정적 물체를 모두 뺀다.
TEST(ShadowCasterRules_UnbuiltCasters) {
    constexpr ShadowCasterSet All = ShadowCasterSet::All;
    CHECK(CanCastShadow(Movable, All, UnbuiltCasterRule::SkipUnbaked));
    CHECK(!CanCastShadow(UnbakedStatic, All, UnbuiltCasterRule::SkipUnbaked));
    CHECK(CanCastShadow(BakedStatic, All, UnbuiltCasterRule::SkipUnbaked));
    CHECK(CanCastShadow(Movable, All, UnbuiltCasterRule::SkipStatic));
    CHECK(!CanCastShadow(UnbakedStatic, All, UnbuiltCasterRule::SkipStatic));
    CHECK(!CanCastShadow(BakedStatic, All, UnbuiltCasterRule::SkipStatic));
}

} // namespace shadow_caster_rules_tests_file
