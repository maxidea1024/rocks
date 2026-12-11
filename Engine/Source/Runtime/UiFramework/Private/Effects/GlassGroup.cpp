#include <UiFramework/Effects/GlassGroup.h>
#include <Platform/Atomics.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Effects/GlassSurface.h>

namespace rocks::ui {

namespace {

// 마지막으로 나눠 준 그룹 키다(0은 NoGlassGroup이라 1부터).
uint64 lastGlassGroupKey = 0;

GlassGroupKey NextGlassGroupKey() noexcept {
    return platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&lastGlassGroupKey, 1) + 1;
}

} // namespace

Result<void> GlassGroup::Construct(Args&& args) noexcept {
    auto attached = Result<void>::Success();
    if (args.style) {
        attached = SetStyle(args.style.Value());
    }

    if (attached) {
        attached = args.content.AttachTo(*this);
    }

    return attached;
}

GlassGroup::GlassGroup(Allocator& allocator) noexcept
    : SizeBox(allocator), key_(NextGlassGroupKey()) {
}

Result<void> GlassGroup::SetStyle(const GlassStyle& style) noexcept {
    if (!IsValidGlassStyle(style)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    styleExplicit_ = true;
    if (style_ != style) {
        style_ = style;
        InvalidateMembers();
    }

    return Result<void>::Success();
}

void GlassGroup::UseThemeStyle() noexcept {
    if (styleExplicit_) {
        styleExplicit_ = false;
        // 다음 측정에서 활성 "Glass"를 다시 읽는다.
        InvalidateStyles();
    }
}

bool GlassGroup::IsThemeStyle() const noexcept {
    return !styleExplicit_;
}

const GlassStyle& GlassGroup::GetStyle() const noexcept {
    return style_;
}

GlassGroupKey GlassGroup::GroupKey() const noexcept {
    return key_;
}

Result<void> GlassGroup::Arrange(const Geometry& geometry) noexcept {
    const Geometry previous = GetGeometry();
    auto arranged = SizeBox::Arrange(geometry);
    if (arranged && GetGeometry() != previous) {
        // 멤버의 창 위치가 그대로여도 그룹 공간이 바뀌면 멤버 사각형이 달라진다.
        InvalidateMembers();
    }

    return arranged;
}

void GlassGroup::ApplyStyles(const UiHostServices& host) noexcept {
    SizeBox::ApplyStyles(host);
    if (styleExplicit_) {
        return;
    }

    // 활성 집합에 키가 없으면(등록부 없음 포함) 내장 기본값으로 돌린다.
    const GlassStyle* themed = host.FindStyle<GlassStyle>(GlassStyleName);
    const GlassStyle next = themed ? *themed : GlassStyle{};
    if (style_ != next) {
        style_ = next;
        InvalidateMembers();
    }
}

void GlassGroup::InvalidateMembers() noexcept {
    // 안쪽 그룹의 멤버는 그 그룹 몫이라 내려가지 않는다. 깊이는 위젯 트리 깊이라 작아 재귀한다.
    struct Visitor {
        static void Visit(Element& element) noexcept {
            for (usize i = 0; i < element.ChildCount(); ++i) {
                Element* child = element.ChildAt(i);
                if (child == nullptr || child->IsA<GlassGroup>()) {
                    continue;
                }

                if (child->IsA<GlassSurface>()) {
                    child->InvalidatePaint();
                }

                Visit(*child);
            }
        }
    };
    Visitor::Visit(*this);
}

} // namespace rocks::ui
