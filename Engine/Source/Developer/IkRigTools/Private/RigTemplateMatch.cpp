#include "Templates/KnownRigTemplates.h"
#include "Templates/TemplateSkeleton.h"

#include <Core/Move.h>
#include <Core/Text/EditDistance.h>
#include <Core/Text/NamePool.h>
#include <IkRig/FullBodyIkBone.generated.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkRigChain.generated.h>
#include <IkRigTools/RigTemplateMatch.h>

// 알려진 뼈대를 메시에 맞추는 일이다(Docs/Design/IkRig 6.5절 — UE FAutoCharacterizer).

namespace rocks {

RigTemplateMatch::RigTemplateMatch(Allocator& allocator) noexcept
    : chains(allocator), ikBones(allocator), excludedBones(allocator), missingBones(allocator),
      movedBones(allocator), extendedChains(allocator) {
}

namespace {

// 이보다 점수가 높아야 템플릿을 쓴다.
constexpr double LeastScore = 0.1;

// 끝 본과 이름이 이만큼 비슷한 자식은 같은 사슬이다.
constexpr double LeastChildSimilarity = 0.9;

// 본이 템플릿보다 많은 뼈대가 흔한 사슬이다.
constexpr StringView ExtendableChains[] = {"Spine", "Neck", "Tail"};

// 템플릿의 본이 메시에서 어디에 있는지다.
struct TemplatePlace {
    // 메시의 본 번호다. 없으면 −1이다.
    int32 bone = -1;
    bool hasSameParent = false;
};

class TemplateMatcher {
public:
    TemplateMatcher(const IkHierarchy& hierarchy, const TemplateSkeleton& skeleton, NamePool& names,
                    Allocator& allocator, RigTemplateMatch& out) noexcept
        : hierarchy_(hierarchy), skeleton_(skeleton), names_(names), places_(allocator), out_(out) {
    }

    Result<void> Run() noexcept {
        const RigTemplate* best = nullptr;
        usize mostMatched = 0;
        for (const RigTemplateSource source : KnownRigTemplates()) {
            const usize matched = CountMatched(source());
            if (matched > mostMatched) {
                mostMatched = matched;
                best = &source();
            }
        }

        if (best == nullptr) {
            return Result<void>::Success();
        }

        if (auto placed = Place(*best); !placed) {
            return placed;
        }

        const double score = Score();
        if (score <= LeastScore) {
            return Result<void>::Success();
        }

        out_.templateName = best->name;
        out_.score = score;
        return Adapt(*best);
    }

private:
    TemplatePlace Find(const RigTemplate& table, const RigTemplateBone& bone) const noexcept {
        TemplatePlace place{.bone = skeleton_.Find(bone.name)};
        if (place.bone < 0) {
            return place;
        }

        const int32 parent = skeleton_.ParentIndex(static_cast<uint32>(place.bone));
        if (parent < 0 || bone.parent < 0) {
            place.hasSameParent = parent < 0 && bone.parent < 0;
            return place;
        }

        const StringView expected = table.bones[static_cast<usize>(bone.parent)].name;
        place.hasSameParent =
            EqualsIgnoringAsciiCase(skeleton_.BoneName(static_cast<uint32>(parent)), expected);
        return place;
    }

    usize CountMatched(const RigTemplate& table) const noexcept {
        usize matched = 0;
        for (const RigTemplateBone& bone : table.bones) {
            matched += Find(table, bone).hasSameParent ? 1 : 0;
        }

        return matched;
    }

    Result<void> Place(const RigTemplate& table) noexcept {
        if (auto reserved = places_.TryReserve(table.bones.Size()); !reserved) {
            return reserved;
        }

        for (const RigTemplateBone& bone : table.bones) {
            if (auto added = places_.TryPushBack(Find(table, bone)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // UE는 메시에 없는 본도 부모가 같다고 센다. 그러면 하나도 맞지 않아도 0.5라 걸러지지 않는다.
    double Score() const noexcept {
        usize found = 0;
        usize sameParent = 0;
        for (const TemplatePlace& place : places_) {
            found += place.bone >= 0 ? 1 : 0;
            sameParent += place.hasSameParent ? 1 : 0;
        }

        return static_cast<double>(found + sameParent) /
               (2.0 * static_cast<double>(places_.Size()));
    }

    Result<void> Adapt(const RigTemplate& table) noexcept {
        out_.pelvisBone = MeshName(skeleton_.Find(table.pelvisBone));
        const int32 root = table.rootBone.IsEmpty() ? -1 : skeleton_.Find(table.rootBone);
        out_.rootBone = MeshName(root >= 0 ? root : 0);
        if (auto reported = ReportDifferences(table); !reported) {
            return reported;
        }

        for (const RigTemplateChain& chain : table.chains) {
            if (auto added = AddChain(table, chain); !added) {
                return added;
            }
        }

        return AddBoneSettings(table);
    }

    Result<void> ReportDifferences(const RigTemplate& table) noexcept {
        for (usize index = 0; index < places_.Size(); ++index) {
            const TemplatePlace& place = places_[index];
            Result<void> added = Result<void>::Success();
            if (place.bone < 0) {
                added = out_.missingBones.TryPushBack(table.bones[index].name);
            } else if (!place.hasSameParent) {
                added = out_.movedBones.TryPushBack(MeshName(place.bone));
            }

            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 템플릿의 사슬에서 메시에 있는 첫 본과 끝 본으로 사슬을 만든다.
    Result<void> AddChain(const RigTemplate& table, const RigTemplateChain& chain) noexcept {
        const int32 start = TemplateBone(table, chain.startBone);
        int32 first = -1;
        int32 last = -1;
        for (int32 bone = TemplateBone(table, chain.endBone); bone >= start && bone >= 0;
             bone = table.bones[static_cast<usize>(bone)].parent) {
            const int32 found = places_[static_cast<usize>(bone)].bone;
            if (found >= 0) {
                first = found;
                last = last < 0 ? found : last;
            }
        }

        if (first < 0 ||
            !skeleton_.IsAncestorOrSelf(static_cast<uint32>(first), static_cast<uint32>(last))) {
            return Result<void>::Success();
        }

        auto name = names_.TryIntern(chain.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        IkRigChain made;
        made.name = name.Value();
        made.startBone = MeshName(first);
        if (!chain.goal.IsEmpty()) {
            auto goal = names_.TryIntern(chain.goal);
            if (!goal) {
                return Result<void>::Failure(goal.Error());
            }

            made.goal = goal.Value();
        }

        if (IsExtendable(chain.name)) {
            if (auto extended = Extend(made.name, last); !extended) {
                return extended;
            }
        }

        made.endBone = MeshName(last);
        return out_.chains.TryPushBack(made);
    }

    static bool IsExtendable(StringView chain) noexcept {
        for (const StringView name : ExtendableChains) {
            if (name == chain) {
                return true;
            }
        }

        return false;
    }

    // 이름이 비슷한 자식이 있는 동안 끝 본 end를 내린다.
    Result<void> Extend(Name chain, int32& end) noexcept {
        uint32 added = 0;
        for (;;) {
            auto child = MostSimilarChild(static_cast<uint32>(end));
            if (!child) {
                return Result<void>::Failure(child.Error());
            }

            if (child.Value() < 0) {
                break;
            }

            end = child.Value();
            ++added;
        }

        return added == 0 ? Result<void>::Success()
                          : out_.extendedChains.TryPushBack({.chain = chain, .boneCount = added});
    }

    Result<int32> MostSimilarChild(uint32 bone) const noexcept {
        const StringView name = skeleton_.BoneName(bone);
        int32 best = -1;
        double highest = LeastChildSimilarity;
        for (uint32 child = bone + 1; child < skeleton_.BoneCount(); ++child) {
            if (skeleton_.ParentIndex(child) != static_cast<int32>(bone)) {
                continue;
            }

            const StringView other = skeleton_.BoneName(child);
            auto distance = LevenshteinDistance(name, other, EditDistanceCase::AsciiInsensitive);
            if (!distance) {
                return Result<int32>::Failure(distance.Error());
            }

            // 앞부분을 뺀 이름은 비지 않는다.
            const double length = static_cast<double>(name.ByteCount() + other.ByteCount());
            const double similarity = 1.0 - static_cast<double>(distance.Value()) / length;
            if (best < 0 ? similarity >= highest : similarity > highest) {
                highest = similarity;
                best = static_cast<int32>(child);
            }
        }

        return Result<int32>::Success(best);
    }

    Result<void> AddBoneSettings(const RigTemplate& table) noexcept {
        for (const RigTemplateBoneSetting& setting : table.settings) {
            const int32 bone = skeleton_.Find(setting.bone);
            if (bone < 0) {
                // 없는 본은 missingBones에 있다.
                continue;
            }

            if (setting.isExcluded) {
                if (auto added = out_.excludedBones.TryPushBack(MeshName(bone)); !added) {
                    return added;
                }
            }

            FullBodyIkBone made;
            made.bone = MeshName(bone);
            made.rotationStiffness = setting.rotationStiffness;
            made.positionStiffness = setting.positionStiffness;
            made.usesPreferredAngles = !(setting.preferredAngles == Vec3::Zero());
            made.preferredAngles = setting.preferredAngles;
            if (made.rotationStiffness == 0.0f && made.positionStiffness == 0.0f &&
                !made.usesPreferredAngles) {
                continue;
            }

            if (auto added = out_.ikBones.TryPushBack(made); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    static int32 TemplateBone(const RigTemplate& table, StringView name) noexcept {
        for (usize index = 0; index < table.bones.Size(); ++index) {
            if (EqualsIgnoringAsciiCase(table.bones[index].name, name)) {
                return static_cast<int32>(index);
            }
        }

        return -1;
    }

    Name MeshName(int32 bone) const noexcept {
        return bone < 0 ? Name{} : hierarchy_.BoneName(static_cast<uint32>(bone));
    }

    const IkHierarchy& hierarchy_;
    const TemplateSkeleton& skeleton_;
    NamePool& names_;
    // 고른 템플릿의 본마다의 자리다.
    Array<TemplatePlace> places_;
    RigTemplateMatch& out_;
};

} // namespace

Result<RigTemplateMatch> MatchRigTemplate(const IkHierarchy& hierarchy, NamePool& names,
                                          Allocator& allocator) noexcept {
    TemplateSkeleton skeleton(allocator);
    if (auto filled = skeleton.Fill(hierarchy, names); !filled) {
        return Result<RigTemplateMatch>::Failure(filled.Error());
    }

    RigTemplateMatch match(allocator);
    TemplateMatcher matcher(hierarchy, skeleton, names, allocator, match);
    if (auto run = matcher.Run(); !run) {
        return Result<RigTemplateMatch>::Failure(run.Error());
    }

    return Result<RigTemplateMatch>::Success(Move(match));
}

} // namespace rocks
