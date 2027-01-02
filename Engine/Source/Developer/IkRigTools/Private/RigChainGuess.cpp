#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Text/EditDistance.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkHierarchy.h>
#include <IkRigTools/RigChainGuess.h>

// 고른 본에서 사슬을 찾고, 이름을 짐작하고, 반대쪽 사슬을 찾는 일이다(Docs/Design/IkRig 6.4절 — UE
// FRetargetChainAnalyzer, FIKRigSkeleton::GetMirroredBoneIndices).

namespace rocks {
namespace {

// 이름을 짐작하는 낱말이다. 점수가 같으면 앞의 것이다.
struct ChainWords {
    StringView chain;
    StringView words[8];
};

constexpr ChainWords KnownChainWords[] = {
    {"Head", {"head"}},
    {"Neck", {"neck"}},
    {"Leg", {"leg", "hip", "thigh", "calf", "knee", "foot", "ankle", "toe"}},
    {"Arm", {"arm", "clavicle", "shoulder", "elbow", "wrist", "hand"}},
    {"Spine", {"spine"}},
    {"Jaw", {"jaw"}},
    {"Tail", {"tail", "tentacle"}},
    {"Thumb", {"thumb"}},
    {"Index", {"index"}},
    {"Middle", {"middle"}},
    {"Ring", {"ring"}},
    {"Pinky", {"pinky"}},
    {"Root", {"root"}},
};

constexpr StringView UnknownChainName = "NewRetargetChain";

// 사슬의 본이 평균하여 이 안에 있으면 가운데다(cm).
constexpr double CenterDistance = 1.0;

// 뒤집은 자리에서 본을 찾는 둘레다. 뼈대를 감싸는 공의 반지름에 곱한다.
constexpr double FirstMirrorRadius = 0.01;
constexpr double MirrorRadiusStep = 0.02;
constexpr double LastMirrorRadius = 0.1;

enum class Side : uint8 {
    Center,
    Left,
    Right
};

bool IsChain(const IkHierarchy& hierarchy, const RigChainBones& chain) noexcept {
    return chain.start < hierarchy.BoneCount() && chain.end < hierarchy.BoneCount() &&
           hierarchy.IsAncestorOrSelf(chain.start, chain.end);
}

// 끝 본에서 시작 본까지 visit(번호)을 부른다. visit은 Result<void>를 준다.
template <class Visit>
Result<void> VisitChain(const IkHierarchy& hierarchy, const RigChainBones& chain,
                        Visit&& visit) noexcept {
    for (uint32 bone = chain.end;; bone = static_cast<uint32>(hierarchy.ParentIndex(bone))) {
        if (auto visited = visit(bone); !visited || bone == chain.start) {
            return visited;
        }
    }
}

// 사슬의 본 이름을 세어 이름과 쪽을 정한다.
class ChainNameGuess {
public:
    void Add(StringView bone, double x) noexcept {
        for (usize index = 0; index < ChainCount; ++index) {
            for (const StringView word : KnownChainWords[index].words) {
                scores_[index] += !word.IsEmpty() && bone.Contains(word) ? 1 : 0;
            }
        }

        ++bones_;
        left_ += bone.Contains("left") ? 1 : 0;
        right_ += bone.Contains("right") ? 1 : 0;
        x_ += x;
    }

    StringView Chain() const noexcept {
        StringView best = UnknownChainName;
        uint32 highest = 0;
        for (usize index = 0; index < ChainCount; ++index) {
            if (scores_[index] > highest) {
                highest = scores_[index];
                best = KnownChainWords[index].chain;
            }
        }

        return best;
    }

    Side GetSide() const noexcept {
        if (right_ > bones_ / 2) {
            return Side::Right;
        }

        if (left_ > bones_ / 2) {
            return Side::Left;
        }

        const double average = x_ / static_cast<double>(bones_);
        if (math::Abs(average) < CenterDistance) {
            return Side::Center;
        }

        return average > 0.0 ? Side::Left : Side::Right;
    }

private:
    static constexpr usize ChainCount = sizeof(KnownChainWords) / sizeof(KnownChainWords[0]);

    uint32 scores_[ChainCount] = {};
    uint32 bones_ = 0;
    uint32 left_ = 0;
    uint32 right_ = 0;
    double x_ = 0.0;
};

Result<ChainNameGuess> ReadChain(const IkHierarchy& hierarchy, const RigChainBones& chain,
                                 NamePool& names) noexcept {
    if (!IsChain(hierarchy, chain)) {
        return Result<ChainNameGuess>::Failure(ErrorCode::InvalidArgument);
    }

    ChainNameGuess guess;
    auto read = VisitChain(hierarchy, chain, [&](uint32 bone) noexcept {
        auto name = names.Acquire(hierarchy.BoneName(bone));
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        guess.Add(name.Value().View(), hierarchy.ReferenceComponent(bone).translation.x);
        return Result<void>::Success();
    });
    return read ? Result<ChainNameGuess>::Success(guess)
                : Result<ChainNameGuess>::Failure(read.Error());
}

// 반대쪽 본 하나를 찾는 일이다.
class MirrorSearch {
public:
    MirrorSearch(const IkHierarchy& hierarchy, NamePool& names) noexcept
        : hierarchy_(hierarchy), names_(names) {
        if (hierarchy.BoneCount() == 0) {
            return;
        }

        // 감싸는 공은 상자의 가운데에서 잰다. 둘레의 크기를 정하는 데만 쓰므로 딱 맞지 않아도 된다.
        Vec3d lowest = Position(0);
        Vec3d highest = lowest;
        for (uint32 bone = 1; bone < hierarchy.BoneCount(); ++bone) {
            lowest = ComponentMin(lowest, Position(bone));
            highest = ComponentMax(highest, Position(bone));
        }

        const Vec3d center = (lowest + highest) * 0.5;
        for (uint32 bone = 0; bone < hierarchy.BoneCount(); ++bone) {
            radius_ = math::Max(radius_, (Position(bone) - center).Length());
        }
    }

    // 없으면 −1이다.
    Result<int32> Find(uint32 bone) const noexcept {
        auto name = names_.Acquire(hierarchy_.BoneName(bone));
        if (!name) {
            return Result<int32>::Failure(name.Error());
        }

        Vec3d mirrored = Position(bone);
        mirrored.x = -mirrored.x;
        for (double ratio = FirstMirrorRadius; ratio <= LastMirrorRadius;
             ratio += MirrorRadiusStep) {
            auto found = FindWithin(mirrored, radius_ * ratio, name.Value().View());
            if (!found || found.Value() >= 0) {
                return found;
            }
        }

        return Result<int32>::Success(-1);
    }

private:
    Vec3d Position(uint32 bone) const noexcept {
        return hierarchy_.ReferenceComponent(bone).translation;
    }

    // 돕는 본이 같은 자리에 여럿 있으므로 가장 가까운 본이 아니라 이름이 가장 비슷한 본이다.
    Result<int32> FindWithin(const Vec3d& place, double radius, StringView name) const noexcept {
        int32 best = -1;
        double highest = -1.0;
        for (uint32 bone = 0; bone < hierarchy_.BoneCount(); ++bone) {
            if (!((Position(bone) - place).Length() < radius)) {
                continue;
            }

            auto other = names_.Acquire(hierarchy_.BoneName(bone));
            if (!other) {
                return Result<int32>::Failure(other.Error());
            }

            const StringView text = other.Value().View();
            auto distance = LevenshteinDistance(name, text, EditDistanceCase::AsciiInsensitive);
            if (!distance) {
                return Result<int32>::Failure(distance.Error());
            }

            const double length = static_cast<double>(name.ByteCount() + text.ByteCount());
            const double similarity =
                1.0 - static_cast<double>(distance.Value()) / math::Max(length, 1.0);
            if (similarity > highest) {
                highest = similarity;
                best = static_cast<int32>(bone);
            }
        }

        return Result<int32>::Success(best);
    }

    const IkHierarchy& hierarchy_;
    NamePool& names_;
    double radius_ = 0.0;
};

// text의 from을 모두 to로 바꿔 out에 적는다. 하나도 없으면 거짓이고 out은 그대로다.
Result<bool> ReplaceWord(StringView text, StringView from, StringView to,
                         StringBuilderBase& out) noexcept {
    usize found = text.Find(from, StringComparison::CaseSensitive);
    if (found == StringView::NotFound) {
        return Result<bool>::Success(false);
    }

    usize begin = 0;
    while (found != StringView::NotFound) {
        if (auto kept = out.TryAppend(text.SliceBytes(begin, found - begin)); !kept) {
            return Result<bool>::Failure(kept.Error());
        }

        if (auto replaced = out.TryAppend(to); !replaced) {
            return Result<bool>::Failure(replaced.Error());
        }

        begin = found + from.ByteCount();
        found = text.Find(from, StringComparison::CaseSensitive, StringSearchDirection::FromStart,
                          begin);
    }

    auto rest = out.TryAppend(text.SliceBytes(begin, text.ByteCount() - begin));
    return rest ? Result<bool>::Success(true) : Result<bool>::Failure(rest.Error());
}

struct WordPair {
    StringView left;
    StringView right;
};

// 낱말은 앞의 것부터 본다.
constexpr WordPair SideWords[] = {{"Left", "Right"}, {"left", "right"}, {"LEFT", "RIGHT"}};
constexpr WordPair SideEnds[] = {{"_l", "_r"}, {"_L", "_R"}, {".l", ".r"}, {".L", ".R"}};
constexpr WordPair SideStarts[] = {{"l_", "r_"}, {"L_", "R_"}};

Result<bool> SwapWords(StringView text, StringBuilderBase& out) noexcept {
    for (const WordPair& pair : SideWords) {
        auto swapped = ReplaceWord(text, pair.left, pair.right, out);
        if (swapped && !swapped.Value()) {
            swapped = ReplaceWord(text, pair.right, pair.left, out);
        }

        if (!swapped || swapped.Value()) {
            return swapped;
        }
    }

    return Result<bool>::Success(false);
}

// 앞이나 끝의 표지를 바꾼다.
Result<bool> SwapMarks(StringView text, StringBuilderBase& out) noexcept {
    const auto write = [&](StringView first, StringView second) noexcept {
        auto written = out.TryAppend(first);
        written = written ? out.TryAppend(second) : Move(written);
        return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
    };
    constexpr usize MarkBytes = 2;
    if (text.ByteCount() <= MarkBytes) {
        return Result<bool>::Success(false);
    }

    const usize bodyBytes = text.ByteCount() - MarkBytes;
    const StringView end = text.SliceBytes(bodyBytes, MarkBytes);
    for (const WordPair& pair : SideEnds) {
        if (end == pair.left || end == pair.right) {
            return write(text.SliceBytes(0, bodyBytes), end == pair.left ? pair.right : pair.left);
        }
    }

    const StringView start = text.SliceBytes(0, MarkBytes);
    for (const WordPair& pair : SideStarts) {
        if (start == pair.left || start == pair.right) {
            return write(start == pair.left ? pair.right : pair.left,
                         text.SliceBytes(MarkBytes, bodyBytes));
        }
    }

    return Result<bool>::Success(false);
}

} // namespace

Result<void> FindRigChains(const IkHierarchy& hierarchy, Span<const uint32> bones,
                           Array<RigChainBones>& out) noexcept {
    Array<bool> isSelected(out.GetAllocator());
    Array<bool> hasSelectedChild(out.GetAllocator());
    if (auto sized = isSelected.TryResize(hierarchy.BoneCount()); !sized) {
        return sized;
    }

    if (auto sized = hasSelectedChild.TryResize(hierarchy.BoneCount()); !sized) {
        return sized;
    }

    for (const uint32 bone : bones) {
        if (bone >= hierarchy.BoneCount()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        isSelected[bone] = true;
    }

    for (uint32 bone = 0; bone < hierarchy.BoneCount(); ++bone) {
        const int32 parent = hierarchy.ParentIndex(bone);
        if (isSelected[bone] && parent >= 0) {
            hasSelectedChild[static_cast<usize>(parent)] = true;
        }
    }

    for (uint32 bone = 0; bone < hierarchy.BoneCount(); ++bone) {
        if (!isSelected[bone] || hasSelectedChild[bone]) {
            continue;
        }

        RigChainBones chain{bone, bone};
        for (int32 parent = hierarchy.ParentIndex(bone);
             parent >= 0 && isSelected[static_cast<usize>(parent)];
             parent = hierarchy.ParentIndex(static_cast<uint32>(parent))) {
            chain.start = static_cast<uint32>(parent);
        }

        if (auto added = out.TryPushBack(chain); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<Name> GuessRigChainName(const IkHierarchy& hierarchy, const RigChainBones& chain,
                               NamePool& names) noexcept {
    auto read = ReadChain(hierarchy, chain, names);
    if (!read) {
        return Result<Name>::Failure(read.Error());
    }

    const Side side = read.Value().GetSide();
    char storage[32];
    FixedStringBuilder text{Span<char>(storage)};
    (void)text.TryAppend(side == Side::Left ? "Left" : side == Side::Right ? "Right" : "");
    (void)text.TryAppend(read.Value().Chain());
    return names.TryIntern(text.View());
}

Result<bool> MirrorRigChain(const IkHierarchy& hierarchy, const RigChainBones& chain,
                            NamePool& names, Allocator& allocator, RigChainBones& out) noexcept {
    auto read = ReadChain(hierarchy, chain, names);
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    if (read.Value().GetSide() == Side::Center) {
        return Result<bool>::Success(false);
    }

    const MirrorSearch search(hierarchy, names);
    Array<uint32> found(allocator);
    bool isMirrored = true;
    auto visited = VisitChain(hierarchy, chain, [&](uint32 bone) noexcept {
        if (!isMirrored) {
            return Result<void>::Success();
        }

        auto mirrored = search.Find(bone);
        if (!mirrored) {
            return Result<void>::Failure(mirrored.Error());
        }

        isMirrored = mirrored.Value() >= 0 && mirrored.Value() != static_cast<int32>(bone);
        for (const uint32 other : found) {
            isMirrored = isMirrored && mirrored.Value() != static_cast<int32>(other);
        }

        return isMirrored ? found.TryPushBack(static_cast<uint32>(mirrored.Value()))
                          : Result<void>::Success();
    });
    if (!visited) {
        return Result<bool>::Failure(visited.Error());
    }

    if (!isMirrored || !hierarchy.IsAncestorOrSelf(found[found.Size() - 1], found[0])) {
        return Result<bool>::Success(false);
    }

    // 끝 본부터 찾았다.
    out = {.start = found[found.Size() - 1], .end = found[0]};
    return Result<bool>::Success(true);
}

Result<Name> MirrorRigName(Name name, NamePool& names, Allocator& allocator) noexcept {
    auto text = names.Acquire(name);
    if (!text) {
        return Result<Name>::Failure(text.Error());
    }

    StringBuilder<128> swapped(allocator);
    auto isSwapped = SwapWords(text.Value().View(), swapped);
    if (isSwapped && !isSwapped.Value()) {
        isSwapped = SwapMarks(text.Value().View(), swapped);
    }

    if (!isSwapped) {
        return Result<Name>::Failure(isSwapped.Error());
    }

    return isSwapped.Value() ? names.TryIntern(swapped.View()) : Result<Name>::Success(Name{});
}

} // namespace rocks
