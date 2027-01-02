#include "../Private/Templates/KnownRigTemplates.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <IkRig/FullBodyIkBone.generated.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkRigChain.generated.h>
#include <IkRigTools/RigTemplateMatch.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 알려진 뼈대의 표와 메시에 맞추는 일의 시험이다(Docs/Design/IkRig 6.5절).

namespace rocks {
namespace {

// 이름과 부모만 있는 뼈대다. 만들지 못하면 isReady가 거짓이다.
class NamedSkeleton {
public:
    NamedSkeleton() noexcept
        : names(allocator), hierarchy(allocator), boneNames_(allocator), parents_(allocator),
          local_(allocator) {
        isReady = names.Initialize().IsOk();
    }

    void Add(StringView name, int32 parent) noexcept {
        auto interned = names.TryIntern(name);
        isReady =
            isReady && interned.IsOk() && boneNames_.TryPushBack(interned.Value()).IsOk() &&
            parents_.TryPushBack(parent).IsOk() &&
            local_.TryPushBack(Transform3f(Quat::Identity(), Vec3(0.0f, 0.0f, 1.0f), Vec3::One()))
                .IsOk();
    }

    // 표의 본을 이름 앞에 prefix를 붙여 더한다. skipped는 빼고, 그 자식은 부모에 잇는다.
    void AddTemplate(const RigTemplate& table, StringView prefix = {},
                     StringView skipped = {}) noexcept {
        Array<int32> places(allocator);
        for (const RigTemplateBone& bone : table.bones) {
            const int32 parent = bone.parent < 0 ? -1 : places[static_cast<usize>(bone.parent)];
            if (bone.name == skipped) {
                isReady = isReady && places.TryPushBack(parent).IsOk();
                continue;
            }

            String name(allocator);
            isReady = isReady && name.TryAppend(prefix).IsOk() &&
                      name.TryAppend(bone.name).IsOk() &&
                      places.TryPushBack(static_cast<int32>(boneNames_.Size())).IsOk();
            if (!isReady) {
                return;
            }

            Add(name.View(), parent);
        }
    }

    bool Finish() noexcept {
        IkHierarchyInput input;
        input.names = boneNames_.View();
        input.parents = parents_.View();
        input.referenceLocal = local_.View();
        input.rawBoneCount = static_cast<uint32>(boneNames_.Size());
        isReady = isReady && hierarchy.Build(input).IsOk();
        return isReady;
    }

    Name Find(StringView name) const noexcept {
        auto found = names.TryFind(name);
        return found ? found.Value() : Name{};
    }

    const IkRigChain* Chain(const RigTemplateMatch& match, StringView name) const noexcept {
        for (const IkRigChain& chain : match.chains) {
            if (chain.name == Find(name)) {
                return &chain;
            }
        }

        return nullptr;
    }

    SystemAllocator allocator;
    NamePool names;
    IkHierarchy hierarchy;
    bool isReady = false;

private:
    Array<Name> boneNames_;
    Array<int32> parents_;
    Array<Transform3f> local_;
};

const RigTemplate* FindTemplate(StringView name) noexcept {
    for (const RigTemplateSource source : KnownRigTemplates()) {
        if (source().name == name) {
            return &source();
        }
    }

    return nullptr;
}

int32 FindBone(const RigTemplate& table, StringView name) noexcept {
    for (usize index = 0; index < table.bones.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(table.bones[index].name, name)) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

} // namespace

TEST(RigTemplate_TablesNameOnlyTheirOwnBones) {
    CHECK(KnownRigTemplates().Size() == 22);
    for (const RigTemplateSource source : KnownRigTemplates()) {
        const RigTemplate& table = source();
        REQUIRE(!table.bones.IsEmpty());
        CHECK(table.bones[0].parent == -1);
        for (usize index = 1; index < table.bones.Size(); ++index) {
            CHECK(table.bones[index].parent >= 0);
            CHECK(table.bones[index].parent < static_cast<int32>(index));
            CHECK(FindBone(table, table.bones[index].name) == static_cast<int32>(index));
        }

        CHECK(FindBone(table, table.pelvisBone) >= 0);
        CHECK(table.rootBone.IsEmpty() || FindBone(table, table.rootBone) >= 0);
        for (usize index = 0; index < table.chains.Size(); ++index) {
            const RigTemplateChain& chain = table.chains[index];
            const int32 start = FindBone(table, chain.startBone);
            int32 walk = FindBone(table, chain.endBone);
            REQUIRE(start >= 0 && walk >= 0);
            while (walk > start) {
                walk = table.bones[static_cast<usize>(walk)].parent;
            }

            CHECK(walk == start);
            for (usize other = 0; other < index; ++other) {
                CHECK(!EqualsIgnoringAsciiCase(table.chains[other].name, chain.name));
                CHECK(chain.goal.IsEmpty() ||
                      !EqualsIgnoringAsciiCase(table.chains[other].goal, chain.goal));
            }
        }

        for (const RigTemplateBoneSetting& setting : table.settings) {
            CHECK(FindBone(table, setting.bone) >= 0);
            CHECK(setting.rotationStiffness >= 0.0f && setting.rotationStiffness <= 1.0f);
            CHECK(setting.positionStiffness >= 0.0f && setting.positionStiffness <= 1.0f);
        }
    }
}

TEST(RigTemplate_EverySkeletonMatchesItsOwnTemplate) {
    for (const RigTemplateSource source : KnownRigTemplates()) {
        const RigTemplate& table = source();
        NamedSkeleton skeleton;
        skeleton.AddTemplate(table);
        REQUIRE(skeleton.Finish());

        auto match = MatchRigTemplate(skeleton.hierarchy, skeleton.names, skeleton.allocator);
        REQUIRE(match);
        CHECK(match.Value().templateName == table.name);
        CHECK(match.Value().score == 1.0);
        CHECK(match.Value().pelvisBone == skeleton.Find(table.pelvisBone));
        CHECK(match.Value().missingBones.IsEmpty());
        CHECK(match.Value().movedBones.IsEmpty());
        REQUIRE(match.Value().chains.Size() == table.chains.Size());
        for (usize index = 0; index < table.chains.Size(); ++index) {
            const IkRigChain& chain = match.Value().chains[index];
            CHECK(chain.name == skeleton.Find(table.chains[index].name));
            CHECK(chain.startBone == skeleton.Find(table.chains[index].startBone));
            CHECK(chain.goal == skeleton.Find(table.chains[index].goal));
        }
    }
}

TEST(RigTemplate_KeepsThePrefixOfTheMeshInTheNames) {
    const RigTemplate* table = FindTemplate("Mixamo");
    REQUIRE(table != nullptr);
    NamedSkeleton skeleton;
    skeleton.AddTemplate(*table, "mixamorig:");
    REQUIRE(skeleton.Finish());

    auto match = MatchRigTemplate(skeleton.hierarchy, skeleton.names, skeleton.allocator);
    REQUIRE(match);
    CHECK(match.Value().templateName == "Mixamo");
    CHECK(match.Value().score == 1.0);
    CHECK(match.Value().pelvisBone == skeleton.Find("mixamorig:Hips"));
    // 이 표에는 루트가 없으므로 첫 본이다.
    CHECK(match.Value().rootBone == skeleton.Find("mixamorig:Hips"));
    const IkRigChain* arm = skeleton.Chain(match.Value(), "LeftArm");
    REQUIRE(arm != nullptr);
    CHECK(arm->startBone == skeleton.Find("mixamorig:LeftArm"));
    CHECK(arm->endBone == skeleton.Find("mixamorig:LeftHand"));
    CHECK(arm->goal == skeleton.Find("LeftHandIK"));
}

TEST(RigTemplate_ShortensAChainWhoseBoneIsMissing) {
    const RigTemplate* table = FindTemplate("UE4 Mannequin");
    REQUIRE(table != nullptr);
    NamedSkeleton skeleton;
    skeleton.AddTemplate(*table, {}, "spine_01");
    REQUIRE(skeleton.Finish());

    auto match = MatchRigTemplate(skeleton.hierarchy, skeleton.names, skeleton.allocator);
    REQUIRE(match);
    CHECK(match.Value().templateName == "UE4 Mannequin");
    CHECK(match.Value().score < 1.0);
    REQUIRE(match.Value().missingBones.Size() == 1);
    CHECK(match.Value().missingBones[0] == "spine_01");
    // spine_02가 골반에 붙는다.
    REQUIRE(match.Value().movedBones.Size() == 1);
    CHECK(match.Value().movedBones[0] == skeleton.Find("spine_02"));
    const IkRigChain* spine = skeleton.Chain(match.Value(), "Spine");
    REQUIRE(spine != nullptr);
    CHECK(spine->startBone == skeleton.Find("spine_02"));
    CHECK(spine->endBone == skeleton.Find("spine_03"));
}

TEST(RigTemplate_ExtendsTheSpineToBonesWithSimilarNames) {
    const RigTemplate* table = FindTemplate("UE4 Mannequin");
    REQUIRE(table != nullptr);
    NamedSkeleton skeleton;
    skeleton.AddTemplate(*table);
    const int32 count = static_cast<int32>(table->bones.Size());
    skeleton.Add("spine_04", FindBone(*table, "spine_03"));
    skeleton.Add("spine_05", count);
    REQUIRE(skeleton.Finish());

    auto match = MatchRigTemplate(skeleton.hierarchy, skeleton.names, skeleton.allocator);
    REQUIRE(match);
    const IkRigChain* spine = skeleton.Chain(match.Value(), "Spine");
    REQUIRE(spine != nullptr);
    CHECK(spine->startBone == skeleton.Find("spine_01"));
    CHECK(spine->endBone == skeleton.Find("spine_05"));
    REQUIRE(match.Value().extendedChains.Size() == 1);
    CHECK(match.Value().extendedChains[0].chain == skeleton.Find("Spine"));
    CHECK(match.Value().extendedChains[0].boneCount == 2);
}

TEST(RigTemplate_DoesNotGuessAnUnknownSkeleton) {
    NamedSkeleton strange;
    strange.Add("base", -1);
    strange.Add("lid", 0);
    strange.Add("hinge", 1);
    REQUIRE(strange.Finish());
    auto match = MatchRigTemplate(strange.hierarchy, strange.names, strange.allocator);
    REQUIRE(match);
    CHECK(!match.Value().IsFound());
    CHECK(match.Value().chains.IsEmpty());

    // 본 하나가 맞는 것으로는 모자란다.
    NamedSkeleton prop;
    prop.Add("root", -1);
    prop.Add("lid", 0);
    REQUIRE(prop.Finish());
    auto weak = MatchRigTemplate(prop.hierarchy, prop.names, prop.allocator);
    REQUIRE(weak);
    CHECK(!weak.Value().IsFound());

    NamedSkeleton empty;
    REQUIRE(empty.Finish());
    auto none = MatchRigTemplate(empty.hierarchy, empty.names, empty.allocator);
    REQUIRE(none);
    CHECK(!none.Value().IsFound());
}

TEST(RigTemplate_GivesTheSolverTheSettingsOfTheTemplate) {
    const RigTemplate* table = FindTemplate("Move One");
    REQUIRE(table != nullptr);
    NamedSkeleton skeleton;
    skeleton.AddTemplate(*table);
    REQUIRE(skeleton.Finish());

    auto match = MatchRigTemplate(skeleton.hierarchy, skeleton.names, skeleton.allocator);
    REQUIRE(match);
    usize expectedBones = 0;
    usize expectedExcluded = 0;
    for (const RigTemplateBoneSetting& setting : table->settings) {
        expectedExcluded += setting.isExcluded ? 1 : 0;
        expectedBones += setting.rotationStiffness > 0.0f || setting.positionStiffness > 0.0f ||
                                 !(setting.preferredAngles == Vec3::Zero())
                             ? 1
                             : 0;
    }

    CHECK(match.Value().ikBones.Size() == expectedBones);
    CHECK(match.Value().excludedBones.Size() == expectedExcluded);
    const FullBodyIkBone* hips = nullptr;
    for (const FullBodyIkBone& bone : match.Value().ikBones) {
        hips = bone.bone == skeleton.Find("Hips") ? &bone : hips;
    }

    REQUIRE(hips != nullptr);
    CHECK(hips->rotationStiffness == 0.95f);
    CHECK(!hips->usesPreferredAngles);
}

TEST(RigTemplate_ReportsOutOfMemoryAtEveryAllocation) {
    const RigTemplate* table = FindTemplate("UE5 Mannequin");
    REQUIRE(table != nullptr);
    NamedSkeleton skeleton;
    skeleton.AddTemplate(*table);
    REQUIRE(skeleton.Finish());

    test::NFailAllocator failing(skeleton.allocator);
    bool succeeded = false;
    for (usize attempt = 1; attempt < 256 && !succeeded; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto match = MatchRigTemplate(skeleton.hierarchy, skeleton.names, failing);
        failing.DisableFailure();
        succeeded = match.IsOk();
        if (succeeded) {
            CHECK(match.Value().templateName == "UE5 Mannequin");
            CHECK(attempt > 1);
        } else {
            CHECK(match.Error() == ErrorCode::OutOfMemory);
        }
    }

    CHECK(succeeded);
}

} // namespace rocks
