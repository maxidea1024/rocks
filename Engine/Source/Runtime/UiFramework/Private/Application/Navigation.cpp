#include <UiFramework/Application/Application.h>

namespace rocks::ui {

namespace {

struct DirectionalDistance {
    bool overlaps;
    double forward;
    double sideways;

    bool CloserThan(const DirectionalDistance& other) const noexcept {
        if (overlaps != other.overlaps) {
            return overlaps;
        }

        if (overlaps && forward != other.forward) {
            return forward < other.forward;
        }

        const double total = forward * forward + sideways * sideways;
        const double previous = other.forward * other.forward + other.sideways * other.sideways;
        return total < previous;
    }
};

// a가 ActiveChildren 앞 순회(Tab 순서) 순서로 b보다 앞인지다. 조상은 자손보다 앞이고, 같은
// 요소거나 다른 트리면 false다.
bool PrecedesInTabOrder(const Element& a, const Element& b) noexcept {
    usize depthA = 0;
    for (const Element* node = a.Parent(); node; node = node->Parent()) {
        ++depthA;
    }

    usize depthB = 0;
    for (const Element* node = b.Parent(); node; node = node->Parent()) {
        ++depthB;
    }

    const Element* x = &a;
    const Element* y = &b;
    for (; depthA > depthB; --depthA) {
        x = x->Parent();
    }

    for (; depthB > depthA; --depthB) {
        y = y->Parent();
    }

    if (x == y) {
        // 한쪽이 다른 쪽의 조상이다 — 끌어올리지 않은 쪽이 조상이다.
        return x == &a && &a != &b;
    }

    while (x->Parent() != y->Parent()) {
        x = x->Parent();
        y = y->Parent();
    }

    const Element* parent = x->Parent();
    if (!parent) {
        return false;
    }

    for (const auto& child : parent->ActiveChildren()) {
        if (child.Get() == x) {
            return true;
        }

        if (child.Get() == y) {
            return false;
        }
    }

    return false;
}

// 앞 변과 뒤 변을 견줄 때의 허용오차다(hit grid 탐색과 같다 — 20.9절).
constexpr float ClippedSearchTolerance = 0.1f;

// 스크롤 영역 안의 후보 하나를 초점 요소와 견준 값이다.
struct ClippedCandidate {
    // 수직 축으로 겹치는지다.
    bool overlaps;
    // 초점 요소의 뒤 변에서 후보의 앞 변까지의 거리(진행 축)다.
    float along;
    // 두 중심 사이 거리의 제곱이다.
    float centerDistance;

    bool CloserThan(const ClippedCandidate& other) const noexcept {
        if (overlaps != other.overlaps) {
            return overlaps;
        }

        if (math::Abs(along - other.along) > ClippedSearchTolerance) {
            return along < other.along;
        }

        return centerDistance < other.centerDistance;
    }
};

// scroller 안의 다른 자르는 요소에 완전히 가려졌는지다. scroller 자신이 가린 것은 스크롤하면
// 보이므로 세지 않는다.
bool HiddenByInnerClip(const Element& candidate, const Box2<float>& bounds,
                       const Element& scroller) noexcept {
    for (const Element* node = candidate.Parent(); node && node != &scroller;
         node = node->Parent()) {
        if (!node->ClipsToBounds()) {
            continue;
        }

        // Box2::Overlaps는 변이 닿기만 해도 참이라 쓰지 않는다(바로 위로 밀려난 칸도 가려진
        // 것이다).
        const auto clip = node->ClipGeometry().WindowBounds();
        if (!clip) {
            return true;
        }

        const Box2<float> area = clip.Value();
        if (bounds.max.x - ClippedSearchTolerance <= area.min.x ||
            bounds.max.y - ClippedSearchTolerance <= area.min.y ||
            bounds.min.x + ClippedSearchTolerance >= area.max.x ||
            bounds.min.y + ClippedSearchTolerance >= area.max.y) {
            return true;
        }
    }

    return false;
}

// scroller 안에서 focus의 direction 쪽에 있는 가장 가까운 초점 대상이다. 스크롤로 가려진 것도
// 찾는다(Docs/Design/UiToolkit 53.20절 — UE SScrollBox::OnNavigation). 없으면 비어 있다.
SharedPtr<Element> FindInScroller(const Element& focus, const Element& scroller,
                                  FocusDirection direction,
                                  const Array<SharedPtr<Element>>& targets) noexcept {
    const auto origin = focus.GetGeometry().WindowBounds();
    if (!origin) {
        return {};
    }

    const bool horizontal = direction == FocusDirection::Left || direction == FocusDirection::Right;
    const bool forward = direction == FocusDirection::Right || direction == FocusDirection::Down;
    const auto low = [horizontal](const Box2<float>& box, bool main) noexcept {
        return main == horizontal ? box.min.x : box.min.y;
    };
    const auto high = [horizontal](const Box2<float>& box, bool main) noexcept {
        return main == horizontal ? box.max.x : box.max.y;
    };
    const Box2<float> from = origin.Value();
    SharedPtr<Element> best;
    ClippedCandidate nearest{};
    for (const auto& target : targets) {
        if (target.Get() == &focus || !target->IsWithin(scroller)) {
            continue;
        }

        const Vec2 size = target->GetGeometry().size;
        const auto bounds = target->GetGeometry().WindowBounds();
        if (!bounds || size.x <= 0 || size.y <= 0) {
            continue;
        }

        const Box2<float> box = bounds.Value();
        const float along =
            forward ? low(box, true) - high(from, true) : low(from, true) - high(box, true);
        if (along < -ClippedSearchTolerance) {
            continue;
        }

        const ClippedCandidate candidate{
            low(box, false) + ClippedSearchTolerance < high(from, false) &&
                high(box, false) - ClippedSearchTolerance > low(from, false),
            along, (box.Center() - from.Center()).LengthSquared()};
        if ((!best || candidate.CloserThan(nearest)) &&
            !HiddenByInnerClip(*target, box, scroller)) {
            best = target;
            nearest = candidate;
        }
    }

    return best;
}

} // namespace

Result<bool> Application::Navigate(uint32 userId, FocusDirection direction,
                                   const SharedPtr<Element>& scope, FocusCause cause) noexcept {
    if (direction > FocusDirection::Previous) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    return NavigateInternal(userId, direction, scope ? scope : root_, false, cause);
}

Result<bool> Application::NavigateInternal(uint32 userId, FocusDirection direction,
                                           const SharedPtr<Element>& root, bool wrap,
                                           FocusCause cause) noexcept {
    if (!root || !IsFocusablePath(root.Get())) {
        return Result<bool>::Success(false);
    }

    Array<SharedPtr<Element>> targets(allocator_);
    auto collected = CollectFocusTargets(root, targets);
    if (!collected) {
        return Result<bool>::Failure(collected.Error());
    }

    if (targets.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    auto focus = GetFocus(userId);
    const bool forward = direction != FocusDirection::Previous;
    auto move = [&](const SharedPtr<Element>& target) noexcept -> Result<bool> {
        if (!target || target == focus) {
            return Result<bool>::Success(false);
        }

        if (auto moved = SetFocus(userId, target, cause); !moved) {
            return Result<bool>::Failure(moved.Error());
        }

        // 사용자가 옮긴 초점은 스크롤 영역 안에서 보이게 한다(53.20절). 위임이 있으면 실제로
        // 초점을 받은 요소를 보인다.
        if (cause == FocusCause::Navigation) {
            (void)RevealInAncestors(GetFocus(userId));
        }

        return Result<bool>::Success(true);
    };
    // 비활성이 된 초점 보유자(20.5절)도 출발점이다 — 활성은 보지 않는다.
    if (!focus || !focus->IsInputPathActive(*root, false, false)) {
        return move(targets[forward ? 0 : targets.Size() - 1]);
    }

    // 막힌 부분(맨 위 비활성 요소부터 초점까지)은 OnNavigation을 받지 않는다(UE ProcessReply가
    // 활성 위젯만 부른다 — SlateApplication.cpp 3686행, 20.5절). root는 위에서 활성을 확인했다.
    Element* walkStart = focus.Get();
    for (Element* node = focus.Get(); node && node != root.Get(); node = node->Parent()) {
        if (!node->IsEnabled()) {
            walkStart = node->Parent();
        }
    }

    Element* boundary = root.Get();
    NavigationBoundary policy;
    for (auto* node = walkStart; node; node = node->Parent()) {
        // 초점 경로의 OnNavigation이 경계 규칙을 정한다(UE AttemptNavigation — 20.7절).
        policy = node->OnNavigation(userId, direction);
        if (policy.rule != NavigationRule::Escape) {
            boundary = node;
            break;
        }

        if (node == root.Get()) {
            break;
        }
    }

    auto customOrExplicit = [&]() noexcept -> Result<bool> {
        auto domain = boundary->NavigationDomain();
        const Guid id = policy.rule == NavigationRule::Explicit
                            ? policy.target
                            : boundary->ResolveCustomNavigation(userId, direction);
        if (id == Guid{}) {
            return Result<bool>::Success(false);
        }

        for (const auto& target : targets) {
            if (target->NavigationIdentity() == id && target->NavigationDomain() == domain &&
                target->IsInputPathActive(*root, false)) {
                return move(target);
            }
        }

        return Result<bool>::Success(false);
    };
    // 초점 경로의 요소가 방향을 스스로 처리했다(목록·메뉴) — 그 요소가 초점을 이미 옮겼다.
    if (policy.handled) {
        return Result<bool>::Success(false);
    }

    // Explicit·Custom은 탐색 전에 정한다(UE CalculateDestinationWidget — SlateApplication.cpp
    // 6498행 — 처리했다는 응답 NavigationBoundary::Handled도 여기서 끝난다).
    if (policy.rule == NavigationRule::Custom || policy.rule == NavigationRule::Explicit) {
        return customOrExplicit();
    }

    const bool shouldWrap =
        policy.rule == NavigationRule::Wrap || (policy.rule == NavigationRule::Escape && wrap);
    if (direction == FocusDirection::Next || direction == FocusDirection::Previous) {
        // 탐색 대상이 아닌 초점(비활성 보유자·Tab 멈춤 아님)은 Tab 순서 자리에 끼워 거기서
        // 출발한다(UE ToNextFocusedPath는 초점 위젯 자리에서 출발한다).
        bool listed = false;
        for (const auto& target : targets) {
            if (target == focus) {
                listed = true;
                break;
            }
        }

        if (!listed) {
            usize at = targets.Size();
            for (usize i = 0; i < targets.Size(); ++i) {
                if (PrecedesInTabOrder(*focus, *targets[i])) {
                    at = i;
                    break;
                }
            }

            auto inserted = targets.TryInsert(focus, at);
            if (!inserted) {
                return Result<bool>::Failure(inserted.Error());
            }
        }

        SharedPtr<Element> first;
        bool seen = false;
        for (usize i = 0; i < targets.Size(); ++i) {
            const auto& target = targets[forward ? i : targets.Size() - 1 - i];
            if (!target->IsWithin(*boundary)) {
                continue;
            }

            if (!first) {
                first = target;
            }

            if (seen) {
                return move(target);
            }

            if (target == focus) {
                seen = true;
            }
        }

        if (policy.rule == NavigationRule::CustomBoundary) {
            return customOrExplicit();
        }

        return shouldWrap ? move(first) : Result<bool>::Success(false);
    }

    // 초점이 스크롤 영역 안에 있고 그 방향으로 가려진 내용이 남았으면 그 안을 먼저 찾는다(완전히
    // 잘린 요소는 hit grid에 없다 — 53.20절). 경계 규칙을 정한 요소까지만 올라간다.
    const Element* limit = policy.rule == NavigationRule::Escape ? root.Get() : boundary;
    for (const Element* node = focus.Get(); node && node != limit;) {
        node = node->Parent();
        if (node && node->HasClippedContentToward(direction)) {
            if (const auto found = FindInScroller(*focus, *node, direction, targets)) {
                return move(found);
            }
        }
    }

    // 방향은 hit grid를 훑는다(UE FindFocusableWidget — 20.9절). grid가 없으면(첫 프레임 전) 아래의
    // 거리 비교로 물러난다.
    if (hitGrid_.HasSnapshot()) {
        const SharedPtr<Element> scopeRoot = root;
        const FocusSearchResult found = hitGrid_.FindNextFocusable(
            *focus, direction, shouldWrap ? NavigationRule::Wrap : policy.rule,
            policy.rule == NavigationRule::Escape ? *root : *boundary,
            FocusCandidateFilter::CreateLambda(
                [this, scopeRoot](const Element& candidate) noexcept {
                    // 팝업·modal 범위(scope) 안의 입력 경로만이다(Rocks 팝업은 같은 창 grid에
                    // 있다).
                    return candidate.IsWithin(*scopeRoot) &&
                           candidate.IsInputPathActive(*scopeRoot, false) &&
                           IsFocusablePath(&candidate);
                }));
        switch (found.outcome) {
        case FocusSearchOutcome::Found:
            return move(found.target);
        case FocusSearchOutcome::BeyondBoundary:
        case FocusSearchOutcome::ReachedEdge:
            return customOrExplicit();
        case FocusSearchOutcome::None:
            break;
        }

        return Result<bool>::Success(false);
    }

    auto origin = focus->GetGeometry().WindowBounds();
    if (!origin) {
        return Result<bool>::Failure(origin.Error());
    }

    const bool horizontal = direction == FocusDirection::Left || direction == FocusDirection::Right;
    const double sign =
        direction == FocusDirection::Left || direction == FocusDirection::Up ? -1.0 : 1.0;
    const auto axes = [horizontal](const Box2<float>& box, double& main, double& low,
                                   double& high) noexcept {
        main = horizontal ? (static_cast<double>(box.min.x) + box.max.x) * 0.5
                          : (static_cast<double>(box.min.y) + box.max.y) * 0.5;
        low = horizontal ? box.min.y : box.min.x;
        high = horizontal ? box.max.y : box.max.x;
    };
    double center, start, end;
    axes(origin.Value(), center, start, end);
    SharedPtr<Element> best;
    DirectionalDistance nearest{};
    SharedPtr<Element> opposite;
    DirectionalDistance farthest{};
    for (const auto& candidate : targets) {
        if (candidate.Get() == focus.Get() || !candidate->IsWithin(*boundary)) {
            continue;
        }

        const Geometry& geometry = candidate->GetGeometry();
        if (geometry.size.x <= 0 || geometry.size.y <= 0) {
            continue;
        }

        auto bounds = geometry.WindowBounds();
        if (!bounds) {
            continue;
        }

        double main, low, high;
        axes(bounds.Value(), main, low, high);
        DirectionalDistance distance{low < end && high > start, (main - center) * sign,
                                     (low + high - start - end) * 0.5};
        if (shouldWrap && distance.forward <= 0 &&
            (!opposite ||
             (distance.overlaps != farthest.overlaps
                  ? distance.overlaps
                  : (distance.forward < farthest.forward ||
                     (distance.forward == farthest.forward &&
                      math::Abs(distance.sideways) < math::Abs(farthest.sideways)))))) {
            opposite = candidate;
            farthest = distance;
        }

        if (distance.forward > 0 && (!best || distance.CloserThan(nearest))) {
            best = candidate;
            nearest = distance;
        }
    }

    if (best) {
        return move(best);
    }

    if (policy.rule == NavigationRule::CustomBoundary) {
        return customOrExplicit();
    }

    return shouldWrap ? move(opposite) : Result<bool>::Success(false);
}

} // namespace rocks::ui
