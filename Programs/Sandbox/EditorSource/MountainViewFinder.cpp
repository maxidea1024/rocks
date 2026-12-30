#include "MountainViewFinder.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

namespace sandbox::mountain {

using namespace rocks;

namespace {

inline constexpr LogCategory LogMountainView{"Sandbox.MountainView"};

constexpr double FullWeight = 255.0;
// 광선이 나아가는 최대 단계 수다.
constexpr int32 MarchSteps = 320;
// 땅에서 떨어진 높이의 이 비율만큼 나아간다. 기울기 2까지 땅을 건너뛰지 않는다.
constexpr double MarchClearance = 0.4;
constexpr double MarchMinimumStep = 0.25;
// 멀수록 거칠게 본다.
constexpr double MarchDistanceStep = 0.004;

constexpr double FullTurn = 360.0;

// 해의 고도와, 전경의 시선에서 햇빛이 나아가는 쪽까지의 각도다. 옆에서 비스듬히 들어 능선마다
// 밝은 면과 그늘이 갈린다.
constexpr double SunPitch = -27.0;
constexpr double SunTurn = 65.0;
// 그늘을 볼 때 정점에서 띄우는 높이(m)다.
constexpr double ShadowLift = 2.0;

// 전경: 가장 높은 곳에서 물러난 거리(m), 땅에서 올린 높이(m), 둘러보는 방향 수다.
constexpr double OverviewDistances[] = {1100.0, 1500.0, 1900.0, 2300.0};
constexpr double OverviewLifts[] = {60.0, 150.0, 280.0};
constexpr int32 OverviewDirections = 36;
constexpr double OverviewMargin = 60.0;
// 바라보는 곳을 봉우리에서 거리의 이 비율만큼 낮춘다. 봉우리가 화면의 위쪽에 온다.
constexpr double OverviewAimDrop = 0.12;

// 중간: 고른 비탈에서 물러난 거리와 땅에서 올린 높이(m)다.
constexpr double MiddleDistances[] = {140.0, 220.0};
constexpr double MiddleLifts[] = {10.0, 40.0};
constexpr int32 MiddleDirections = 12;
constexpr double MiddleMargin = 60.0;

// 가까이: 눈높이(m)와 숙인 각도다.
constexpr double GroundEyeHeight = 1.7;
constexpr double GroundPitch = -9.0;
constexpr int32 GroundDirections = 16;

// 둘레를 재는 칸의 수(가운데에서 한쪽)다.
constexpr int32 SpotReach = 4;

// 오목함을 재는 거리(칸)와 마주 보는 두 쪽의 축이다. 거리는 SpotReach를 넘지 않는다.
constexpr int32 HollowReaches[] = {1, 2, 4};
constexpr IntVec2 HollowAxes[] = {IntVec2(1, 0), IntVec2(0, 1), IntVec2(1, 1), IntVec2(1, -1)};

// 점수에서 빼는 정도다. 지형 밖이 보이면 가장 나쁘다.
constexpr double OutsidePenalty = 8.0;
constexpr double BlockedPenalty = 3.0;
// 햇빛이 넉넉할 때 더하는 점수다(layer 하나가 1이다).
constexpr double LitReward = 2.0;

// from에서 to를 보는 각도를 view에 넣는다.
void AimAt(MountainView& view, const Vec3d& to) noexcept {
    const Vec3d offset = to - view.eye;
    const double flat = math::Sqrt(offset.x * offset.x + offset.y * offset.y);
    view.yaw = math::RadiansToDegrees(math::Atan2(offset.y, offset.x));
    view.pitch = math::RadiansToDegrees(math::Atan2(offset.z, flat));
}

} // namespace

MountainViewFinder::MountainViewFinder(Allocator& allocator,
                                       const MountainTerrain& terrain) noexcept
    : allocator_(allocator), terrain_(terrain) {
    extent_ = static_cast<double>(terrain.grid.size - 1) * static_cast<double>(terrain.grid.cell);
    for (usize index = 0; index < terrain.heights.Size(); ++index) {
        if (index == 0 || static_cast<double>(terrain.heights[index]) > highest_) {
            highest_ = static_cast<double>(terrain.heights[index]);
            peak_ = static_cast<int32>(index);
        }
    }
}

Result<void> MountainViewFinder::Find(MountainShots& shots) noexcept {
    // 비탈은 32 m마다, 지면은 16 m마다 본다(칸 4 m 기준).
    MixedSpotRule slopeRule;
    slopeRule.stride = 8;
    slopeRule.reachStride = 3;
    slopeRule.margin = 60;
    slopeRule.separation = 30;
    slopeRule.count = 32;
    MixedSpotRule groundRule;
    groundRule.stride = 4;
    groundRule.reachStride = 1;
    groundRule.margin = 60;
    groundRule.separation = 15;
    groundRule.count = 64;
    groundRule.secondWeight = 80;
    // layer는 비탈에서 섞이므로 약 42도까지 받고, 양쪽이 솟아 시야를 막는 골짜기 바닥은 뺀다.
    groundRule.slopeLimit = 0.9f;
    groundRule.hollowLimit = 0.1f;

    Array<IntVec2> slopes(allocator_);
    Array<IntVec2> grounds(allocator_);
    if (auto found = FindMixedSpots(slopeRule, slopes); !found) {
        return found;
    }

    if (auto found = FindMixedSpots(groundRule, grounds); !found) {
        return found;
    }

    bool found[MountainViewCount] = {};
    const MountainView overview =
        FindOverview(found[static_cast<usize>(MountainViewKind::Overview)]);
    shots.views[static_cast<usize>(MountainViewKind::Overview)] = overview;
    shots.sunPitch = SunPitch;
    shots.sunYaw = overview.yaw + SunTurn;
    toSun_ = Rotator<double>(shots.sunPitch, shots.sunYaw, 0.0).ToQuaternion().GetAxisX() * -1.0;
    shots.views[static_cast<usize>(MountainViewKind::Middle)] =
        FindMiddle(slopes.View(), found[static_cast<usize>(MountainViewKind::Middle)]);
    shots.views[static_cast<usize>(MountainViewKind::Ground)] =
        FindGround(grounds.View(), found[static_cast<usize>(MountainViewKind::Ground)]);
    bool complete = true;
    for (usize view = 0; view < MountainViewCount; ++view) {
        if (!found[view]) {
            Log::Error(LogMountainView,
                       "The mountain has no place for the {View} view; {Slopes} slope and "
                       "{Grounds} ground spots were tried",
                       NameOf(static_cast<MountainViewKind>(view)), slopes.Size(), grounds.Size());
            complete = false;
        }
    }

    return complete ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

MountainView MountainViewFinder::FindOverview(bool& found) const noexcept {
    MountainViewGoal goal;
    goal.fieldOfView = 65.0;
    goal.layerShare = 0.09;
    goal.skyShare = 0.28;
    goal.nearLimit = 250.0;

    const double cell = static_cast<double>(terrain_.grid.cell);
    const Vec3d peak((peak_ % terrain_.grid.size) * cell, (peak_ / terrain_.grid.size) * cell,
                     highest_);
    MountainView best;
    double bestScore = 0.0;
    found = false;
    for (const double distance : OverviewDistances) {
        for (int32 turn = 0; turn < OverviewDirections; ++turn) {
            const double angle =
                math::DegreesToRadians(FullTurn * static_cast<double>(turn) / OverviewDirections);
            const double x = peak.x + distance * math::Cos(angle);
            const double y = peak.y + distance * math::Sin(angle);
            if (!Contains(x, y, OverviewMargin)) {
                continue;
            }

            for (const double lift : OverviewLifts) {
                MountainView view;
                view.eye = Vec3d(x, y, HeightAt(x, y) + lift);
                view.fieldOfView = goal.fieldOfView;
                AimAt(view, peak - Vec3d(0.0, 0.0, distance * OverviewAimDrop));
                const double score = Score(view, goal);
                if (!found || score > bestScore) {
                    best = view;
                    bestScore = score;
                    found = true;
                }
            }
        }
    }

    return best;
}

MountainView MountainViewFinder::FindMiddle(Span<const IntVec2> targets,
                                            bool& found) const noexcept {
    MountainViewGoal goal;
    goal.fieldOfView = 55.0;
    goal.layerReach = 500.0;
    goal.layerShare = 0.2;
    goal.skyShare = 0.1;
    goal.litShare = 0.6;
    goal.nearLimit = 25.0;

    const double cell = static_cast<double>(terrain_.grid.cell);
    MountainView best;
    double bestScore = 0.0;
    found = false;
    for (const IntVec2 target : targets) {
        const double targetX = target.x * cell;
        const double targetY = target.y * cell;
        const Vec3d aim(targetX, targetY, HeightAt(targetX, targetY));
        for (const double distance : MiddleDistances) {
            for (int32 turn = 0; turn < MiddleDirections; ++turn) {
                const double angle =
                    math::DegreesToRadians(FullTurn * static_cast<double>(turn) / MiddleDirections);
                const double x = targetX + distance * math::Cos(angle);
                const double y = targetY + distance * math::Sin(angle);
                if (!Contains(x, y, MiddleMargin)) {
                    continue;
                }

                for (const double lift : MiddleLifts) {
                    MountainView view;
                    view.eye = Vec3d(x, y, HeightAt(x, y) + lift);
                    view.fieldOfView = goal.fieldOfView;
                    AimAt(view, aim);
                    const double score = Score(view, goal);
                    if (!found || score > bestScore) {
                        best = view;
                        bestScore = score;
                        found = true;
                    }
                }
            }
        }
    }

    return best;
}

MountainView MountainViewFinder::FindGround(Span<const IntVec2> spots, bool& found) const noexcept {
    MountainViewGoal goal;
    goal.fieldOfView = 70.0;
    goal.layerReach = 60.0;
    goal.layerShare = 0.2;
    goal.skyShare = 0.2;
    goal.litShare = 0.6;
    goal.nearLimit = 3.0;
    goal.columns = 24;
    goal.rows = 14;

    const double cell = static_cast<double>(terrain_.grid.cell);
    MountainView best;
    double bestScore = 0.0;
    found = false;
    for (const IntVec2 spot : spots) {
        const double x = spot.x * cell;
        const double y = spot.y * cell;
        for (int32 turn = 0; turn < GroundDirections; ++turn) {
            MountainView view;
            view.eye = Vec3d(x, y, HeightAt(x, y) + GroundEyeHeight);
            view.pitch = GroundPitch;
            view.yaw = FullTurn * static_cast<double>(turn) / GroundDirections;
            view.fieldOfView = goal.fieldOfView;
            const double score = Score(view, goal);
            if (!found || score > bestScore) {
                best = view;
                bestScore = score;
                found = true;
            }
        }
    }

    return best;
}

Result<void> MountainViewFinder::FindMixedSpots(const MixedSpotRule& rule,
                                                Array<IntVec2>& out) const noexcept {
    struct Candidate {
        IntVec2 at;
        double mix = 0.0;
    };

    const MountainGrid& grid = terrain_.grid;
    const int32 margin = math::Max(rule.margin, SpotReach * rule.reachStride + 1);
    Array<Candidate> candidates(allocator_);
    for (int32 y = margin; y < grid.size - margin; y += rule.stride) {
        for (int32 x = margin; x < grid.size - margin; x += rule.stride) {
            const auto center = static_cast<usize>(grid.IndexOf(x, y));
            // 네 이웃까지의 기울기를 따로 본다. 마주 보는 두 이웃의 차이로 재면 골짜기 바닥이
            // 평지로 보인다.
            const float height = terrain_.heights[center];
            const float dx = math::Max(math::Abs(terrain_.heights[center + 1] - height),
                                       math::Abs(height - terrain_.heights[center - 1])) /
                             grid.cell;
            const float dy =
                math::Max(math::Abs(terrain_.heights[static_cast<usize>(grid.IndexOf(x, y + 1))] -
                                    height),
                          math::Abs(height -
                                    terrain_.heights[static_cast<usize>(grid.IndexOf(x, y - 1))])) /
                grid.cell;
            if (math::Sqrt(dx * dx + dy * dy) > rule.slopeLimit ||
                HollowAt(x, y) > rule.hollowLimit) {
                continue;
            }

            uint8 largest = 0;
            uint8 second = 0;
            for (const Array<uint8>& weights : terrain_.weights) {
                const uint8 weight = weights[center];
                if (weight > largest) {
                    second = largest;
                    largest = weight;
                } else if (weight > second) {
                    second = weight;
                }
            }

            if (second < rule.secondWeight) {
                continue;
            }

            double sums[MountainLayerCount] = {};
            double total = 0.0;
            for (int32 row = -SpotReach; row <= SpotReach; ++row) {
                for (int32 column = -SpotReach; column <= SpotReach; ++column) {
                    const auto index = static_cast<usize>(
                        grid.IndexOf(x + column * rule.reachStride, y + row * rule.reachStride));
                    for (usize layer = 0; layer < MountainLayerCount; ++layer) {
                        sums[layer] += terrain_.weights[layer][index];
                    }

                    total += FullWeight;
                }
            }

            Candidate candidate;
            candidate.at = IntVec2(x, y);
            for (const double sum : sums) {
                candidate.mix +=
                    math::Min(sum / total, 1.0 / static_cast<double>(MountainLayerCount));
            }

            if (auto pushed = candidates.TryPushBack(candidate); !pushed) {
                return pushed;
            }
        }
    }

    // 가장 좋은 자리를 고르고 그 둘레를 뺀다. 한곳에 몰리지 않는다.
    while (out.Size() < rule.count) {
        const Candidate* best = nullptr;
        for (const Candidate& candidate : candidates) {
            if (candidate.mix > 0.0 && (best == nullptr || candidate.mix > best->mix)) {
                best = &candidate;
            }
        }

        if (best == nullptr) {
            break;
        }

        const IntVec2 chosen = best->at;
        if (auto pushed = out.TryPushBack(chosen); !pushed) {
            return pushed;
        }

        for (Candidate& candidate : candidates) {
            if (math::Abs(candidate.at.x - chosen.x) < rule.separation &&
                math::Abs(candidate.at.y - chosen.y) < rule.separation) {
                candidate.mix = 0.0;
            }
        }
    }

    return Result<void>::Success();
}

double MountainViewFinder::Score(const MountainView& view,
                                 const MountainViewGoal& goal) const noexcept {
    const Quatd rotation = Rotator<double>(view.pitch, view.yaw, 0.0).ToQuaternion();
    const Vec3d forward = rotation.GetAxisX();
    const Vec3d right = rotation.GetAxisY();
    const Vec3d up = rotation.GetAxisZ();
    const double halfWidth = math::Tan(math::DegreesToRadians(view.fieldOfView) * 0.5);
    const double halfHeight = halfWidth * goal.rows / goal.columns;

    double layers[MountainLayerCount] = {};
    double sky = 0.0;
    double outside = 0.0;
    double blocked = 0.0;
    double lit = 0.0;
    double ground = 0.0;
    for (int32 row = 0; row < goal.rows; ++row) {
        for (int32 column = 0; column < goal.columns; ++column) {
            const double screenX = (column + 0.5) / goal.columns * 2.0 - 1.0;
            const double screenY = 1.0 - (row + 0.5) / goal.rows * 2.0;
            const Vec3d ray = forward + right * (screenX * halfWidth) + up * (screenY * halfHeight);
            const Vec3d direction = ray * (1.0 / math::Sqrt(Dot(ray, ray)));
            const double distance = March(view.eye, direction);
            if (distance < 0.0) {
                (direction.z > 0.0 ? sky : outside) += 1.0;
                continue;
            }

            ground += 1.0;
            if (distance < goal.nearLimit) {
                blocked += 1.0;
            }

            const Vec3d at = view.eye + direction * distance;
            const usize vertex = NearestVertex(at.x, at.y);
            if (goal.litShare > 0.0 && IsLit(vertex)) {
                lit += 1.0;
            }

            if (distance > goal.layerReach) {
                continue;
            }

            for (usize layer = 0; layer < MountainLayerCount; ++layer) {
                layers[layer] += terrain_.weights[layer][vertex] / FullWeight;
            }
        }
    }

    const double rays = static_cast<double>(goal.columns) * goal.rows;
    double score = 0.0;
    for (const double layer : layers) {
        score += math::Min(layer / rays / goal.layerShare, 1.0);
    }

    if (goal.litShare > 0.0 && ground > 0.0) {
        score += LitReward * math::Min(lit / ground / goal.litShare, 1.0);
    }

    return score - goal.skyPenalty * math::Abs(sky / rays - goal.skyShare) -
           OutsidePenalty * outside / rays - BlockedPenalty * blocked / rays;
}

double MountainViewFinder::March(const Vec3d& eye, const Vec3d& direction) const noexcept {
    double distance = 0.0;
    for (int32 step = 0; step < MarchSteps; ++step) {
        const Vec3d at = eye + direction * distance;
        if (!Contains(at.x, at.y, 0.0) || (at.z > highest_ && direction.z >= 0.0)) {
            return -1.0;
        }

        const double clearance = at.z - HeightAt(at.x, at.y);
        if (clearance <= 0.0) {
            return distance;
        }

        distance += math::Max(clearance * MarchClearance,
                              math::Max(MarchMinimumStep, distance * MarchDistanceStep));
    }

    return -1.0;
}

bool MountainViewFinder::IsLit(usize vertex) const noexcept {
    const MountainGrid& grid = terrain_.grid;
    const auto index = static_cast<int32>(vertex);
    const int32 x = index % grid.size;
    const int32 y = index / grid.size;
    if (x == 0 || y == 0 || x == grid.size - 1 || y == grid.size - 1) {
        return false;
    }

    const double span = 2.0 * static_cast<double>(grid.cell);
    const auto rowSize = static_cast<usize>(grid.size);
    const double slopeX =
        static_cast<double>(terrain_.heights[vertex + 1] - terrain_.heights[vertex - 1]) / span;
    const double slopeY = static_cast<double>(terrain_.heights[vertex + rowSize] -
                                              terrain_.heights[vertex - rowSize]) /
                          span;
    if (toSun_.z - slopeX * toSun_.x - slopeY * toSun_.y <= 0.0) {
        return false;
    }

    const double cell = static_cast<double>(grid.cell);
    const Vec3d at(x * cell, y * cell, static_cast<double>(terrain_.heights[vertex]) + ShadowLift);
    return March(at, toSun_) < 0.0;
}

float MountainViewFinder::HollowAt(int32 x, int32 y) const noexcept {
    const MountainGrid& grid = terrain_.grid;
    const float height = terrain_.heights[static_cast<usize>(grid.IndexOf(x, y))];
    float hollow = 0.0f;
    for (const int32 reach : HollowReaches) {
        for (const IntVec2 axis : HollowAxes) {
            const int32 dx = axis.x * reach;
            const int32 dy = axis.y * reach;
            const float ahead = terrain_.heights[static_cast<usize>(grid.IndexOf(x + dx, y + dy))];
            const float behind = terrain_.heights[static_cast<usize>(grid.IndexOf(x - dx, y - dy))];
            const float distance = grid.cell * math::Sqrt(static_cast<float>(dx * dx + dy * dy));
            hollow = math::Max(hollow, ((ahead + behind) * 0.5f - height) / distance);
        }
    }

    return hollow;
}

double MountainViewFinder::HeightAt(double x, double y) const noexcept {
    const MountainGrid& grid = terrain_.grid;
    const double cell = static_cast<double>(grid.cell);
    const int32 left = math::Clamp(static_cast<int32>(x / cell), 0, grid.size - 2);
    const int32 top = math::Clamp(static_cast<int32>(y / cell), 0, grid.size - 2);
    const double fx = math::Clamp(x / cell - left, 0.0, 1.0);
    const double fy = math::Clamp(y / cell - top, 0.0, 1.0);
    const auto corner = static_cast<usize>(grid.IndexOf(left, top));
    const auto below = static_cast<usize>(grid.IndexOf(left, top + 1));
    const double upper = math::Lerp(static_cast<double>(terrain_.heights[corner]),
                                    static_cast<double>(terrain_.heights[corner + 1]), fx);
    const double lower = math::Lerp(static_cast<double>(terrain_.heights[below]),
                                    static_cast<double>(terrain_.heights[below + 1]), fx);
    return math::Lerp(upper, lower, fy);
}

usize MountainViewFinder::NearestVertex(double x, double y) const noexcept {
    const MountainGrid& grid = terrain_.grid;
    const double cell = static_cast<double>(grid.cell);
    const int32 column = math::Clamp(static_cast<int32>(x / cell + 0.5), 0, grid.size - 1);
    const int32 row = math::Clamp(static_cast<int32>(y / cell + 0.5), 0, grid.size - 1);
    return static_cast<usize>(grid.IndexOf(column, row));
}

bool MountainViewFinder::Contains(double x, double y, double margin) const noexcept {
    return x >= margin && y >= margin && x <= extent_ - margin && y <= extent_ - margin;
}

} // namespace sandbox::mountain
