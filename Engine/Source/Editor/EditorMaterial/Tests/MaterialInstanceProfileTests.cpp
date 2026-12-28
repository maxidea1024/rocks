#include "MaterialInstanceTestBench.h"

#include <Base/Compiler.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/SpecularProfile.h>
#include <Material/ToonProfile.generated.h>
#include <Material/ToonProfile.h>

// 인스턴스 창의 Specular Profile과 Toon Profile 칸의 시험이다(Docs/Design/MaterialEditor 15.5절):
// 언제 보이는가, 켜고 끄기와 되돌리기, 조상이 덮은 값, 다른 종류의 에셋을 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

constexpr uint64 FirstProfileId = 4720;
constexpr uint64 SecondProfileId = 4721;
constexpr Guid ProfileNodeId{0x4d4b, 1};

struct SpecularCase {
    using Profile = SpecularProfile;
    static constexpr StringView Node = "Material.SurfaceSlab";
    static constexpr StringView NodeField = "specularProfile";
    static constexpr StringView Toggle = "overrideSpecularProfile";
    static constexpr StringView ValueAsset = "specularProfile.assetId";

    static bool IsShown(const MaterialInstanceObject& settings) noexcept {
        return settings.usesSpecularProfile;
    }

    static AssetId Shown(const MaterialInstanceObject& settings) noexcept {
        return settings.specularProfile.assetId;
    }

    static bool& IsOverridden(MaterialInstance& instance) noexcept {
        return instance.overrideSpecularProfile;
    }

    static ObjectRef<SpecularProfile>& Stored(MaterialInstance& instance) noexcept {
        return instance.specularProfileOverride;
    }
};

struct ToonCase {
    using Profile = ToonProfile;
    static constexpr StringView Node = "Material.SurfaceToon";
    static constexpr StringView NodeField = "toonProfile";
    static constexpr StringView Toggle = "overrideToonProfile";
    static constexpr StringView ValueAsset = "toonProfile.assetId";

    static bool IsShown(const MaterialInstanceObject& settings) noexcept {
        return settings.usesToonProfile;
    }

    static AssetId Shown(const MaterialInstanceObject& settings) noexcept {
        return settings.toonProfile.assetId;
    }

    static bool& IsOverridden(MaterialInstance& instance) noexcept {
        return instance.overrideToonProfile;
    }

    static ObjectRef<ToonProfile>& Stored(MaterialInstance& instance) noexcept {
        return instance.toonProfileOverride;
    }
};

template <class Case>
bool MakeProfiles(MaterialInstanceBench& bench) noexcept {
    using Profile = typename Case::Profile;
    return bench.MakeAsset<Profile>("P_First", FirstProfileId) &&
           bench.MakeAsset<Profile>("P_Second", SecondProfileId);
}

// 바탕 머티리얼에 첫 profile을 쓰는 표면 노드를 더한다.
template <class Case>
bool UseProfile(MaterialInstanceBench& bench) noexcept {
    return bench.WithMaterial(BaseMaterialId, [&](Material& material) noexcept {
        return bench.AddNode(material, Case::Node, ProfileNodeId,
                             [&](NodePropertyWriter& out) noexcept {
                                 return bench.WriteAsset(out, Case::NodeField, FirstProfileId);
                             });
    });
}

// 기록 없이 instance의 override를 넣는다. profile이 0이면 None으로 덮는다.
template <class Case>
bool StoreOverride(MaterialInstanceBench& bench, uint64 instance, uint64 profile) noexcept {
    return bench.With(instance, [&](MaterialInstance& value) noexcept {
        Case::IsOverridden(value) = true;
        const ObjectHandle target =
            profile == 0 ? ObjectHandle{} : RepresentativeOf(*bench.set, profile);
        return bench.set->Registry()
            .SetReference(bench.set->Access(), RepresentativeOf(*bench.set, instance),
                          Case::Stored(value), target)
            .IsOk();
    });
}

template <class Case>
bool Holds(MaterialInstanceBench& bench, bool isOverridden, uint64 profile) noexcept {
    return bench.With(ChildInstanceId, [&](MaterialInstance& value) noexcept {
        const ObjectHandle target =
            profile == 0 ? ObjectHandle{} : RepresentativeOf(*bench.set, profile);
        return Case::IsOverridden(value) == isOverridden && Case::Stored(value).Handle() == target;
    });
}

template <class Case>
bool Shows(MaterialInstanceBench& bench, bool isShown, AssetId profile) noexcept {
    return bench.ShowSettings([&](MaterialInstanceObject& settings) noexcept {
        return Case::IsShown(settings) == isShown && Case::Shown(settings) == profile;
    });
}

// 그래프가 쓰는 profile을 켜고, 고르고, 끄고, 되돌린다.
template <class Case>
void CheckEditing() noexcept {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(MakeProfiles<Case>(bench));
    REQUIRE(UseProfile<Case>(bench));
    REQUIRE(bench.Start());
    CHECK(Shows<Case>(bench, true, AssetId{}));
    // 끈 칸은 고칠 수 없다.
    CHECK(!bench.SetSetting(Case::ValueAsset, bench.Asset(SecondProfileId)));

    REQUIRE(bench.SetSetting(Case::Toggle, bench.Bool(true)));
    CHECK(Holds<Case>(bench, true, 0));
    REQUIRE(bench.SetSetting(Case::ValueAsset, bench.Asset(SecondProfileId)));
    CHECK(Holds<Case>(bench, true, SecondProfileId));
    CHECK(Shows<Case>(bench, true, FixedId(SecondProfileId)));
    CHECK(bench.UndoCount() == 2);

    // 끄면 인스턴스에서 사라지고, 다시 켜면 앞 값이다.
    REQUIRE(bench.SetSetting(Case::Toggle, bench.Bool(false)));
    CHECK(Holds<Case>(bench, false, 0));
    CHECK(Shows<Case>(bench, true, AssetId{}));
    REQUIRE(bench.SetSetting(Case::Toggle, bench.Bool(true)));
    CHECK(Holds<Case>(bench, true, SecondProfileId));
    REQUIRE(bench.Undo());
    CHECK(Holds<Case>(bench, false, 0));
    REQUIRE(bench.Redo());
    CHECK(Holds<Case>(bench, true, SecondProfileId));

    // 다른 종류의 에셋은 쓰지 않는다.
    (void)bench.SetSetting(Case::ValueAsset, bench.Asset(NewTextureId));
    CHECK(Holds<Case>(bench, true, SecondProfileId));
}

// 그래프가 쓰지 않으면 숨는다. 조상이나 자기가 덮었으면 끌 수 있게 보인다. None으로 덮은 것은 치지
// 않는다.
template <class Case>
void CheckShown() noexcept {
    {
        MaterialInstanceBench bench;
        REQUIRE(bench.ok);
        REQUIRE(bench.Start());
        CHECK(Shows<Case>(bench, false, AssetId{}));
    }
    {
        MaterialInstanceBench bench;
        REQUIRE(bench.ok);
        REQUIRE(MakeProfiles<Case>(bench));
        REQUIRE(StoreOverride<Case>(bench, ParentInstanceId, FirstProfileId));
        REQUIRE(bench.Start());
        CHECK(Shows<Case>(bench, true, FixedId(FirstProfileId)));
        CHECK(Holds<Case>(bench, false, 0));
    }
    {
        MaterialInstanceBench bench;
        REQUIRE(bench.ok);
        REQUIRE(MakeProfiles<Case>(bench));
        REQUIRE(StoreOverride<Case>(bench, ChildInstanceId, FirstProfileId));
        REQUIRE(bench.Start());
        CHECK(Shows<Case>(bench, true, FixedId(FirstProfileId)));
        REQUIRE(bench.SetSetting(Case::Toggle, bench.Bool(false)));
        CHECK(Holds<Case>(bench, false, 0));
        CHECK(Shows<Case>(bench, false, AssetId{}));
    }
    {
        MaterialInstanceBench bench;
        REQUIRE(bench.ok);
        REQUIRE(StoreOverride<Case>(bench, ChildInstanceId, 0));
        REQUIRE(bench.Start());
        CHECK(Shows<Case>(bench, false, AssetId{}));
    }
}

} // namespace

TEST(MaterialInstanceProfiles_EditsSpecular) {
    CheckEditing<SpecularCase>();
}

TEST(MaterialInstanceProfiles_EditsToon) {
    CheckEditing<ToonCase>();
}

TEST(MaterialInstanceProfiles_ShowsSpecularWhenUsed) {
    CheckShown<SpecularCase>();
}

TEST(MaterialInstanceProfiles_ShowsToonWhenUsed) {
    CheckShown<ToonCase>();
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
