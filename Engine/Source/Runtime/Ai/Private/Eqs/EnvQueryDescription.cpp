#include "EnvQueryDescription.h"

#include <Ai/DataProviders/AiDataProvider.generated.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.generated.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <World/World.h>

namespace rocks::eqs_text {

namespace {

constexpr usize TypeNameBytes = 256;
constexpr StringView ContextPrefix = "EnvQueryContext";

void AppendBinding(const EnvQueryDescribeContext& context,
                   const InstancedStruct<AiDataProvider>& binding,
                   StringBuilderBase& out) noexcept {
    // 파생한 provider(AiDataProviderRandom)는 매개변수의 이름을 쓰지 않는다.
    const auto* const params = binding.Get<AiDataProviderQueryParams>();
    if (params == nullptr) {
        out.Append(ShortTypeName(binding.Type().Name()));
        return;
    }

    if (context.names == nullptr) {
        out.Append("?");
        return;
    }

    const auto name = context.names->Acquire(params->paramName);
    out.Append(name ? name.Value().View() : StringView("?"));
}

} // namespace

void AppendTypeName(World& world, const Guid& type, StringBuilderBase& out) noexcept {
    TypeRegistry& types = world.Objects().Types();
    auto lease = types.AcquireValueType(type, TypeKind::Struct);
    const bool isStruct = lease.IsOk();
    if (!isStruct) {
        lease = types.Acquire(type);
    }

    if (!lease) {
        out.Append("unknown");
        return;
    }

    // 스크립트 클래스는 스크립트 로그와 같은 클래스 이름이다(도구 이름은 모듈 경로까지 있다).
    const TypeSchema& schema = lease.Value().Schema();
    const Span<const char> name =
        isStruct && schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    out.Append(StringView(name.Data(), name.Size()));
}

void AppendContext(const EnvQueryDescribeContext& context, const Guid& type,
                   StringBuilderBase& out) noexcept {
    if (type == Guid{}) {
        out.Append("none");
        return;
    }

    char buffer[TypeNameBytes];
    FixedStringBuilder text(buffer);
    AppendTypeName(context.world, type, text);
    StringView name = ShortTypeName(text.View());
    if (name.StartsWith(ContextPrefix) && name.ByteCount() > ContextPrefix.ByteCount()) {
        name = name.SliceBytes(ContextPrefix.ByteCount(),
                               name.ByteCount() - ContextPrefix.ByteCount());
    }

    out.Append(name);
}

void AppendValue(const EnvQueryDescribeContext& context, const AiDataProviderFloatValue& value,
                 StringBuilderBase& out) noexcept {
    if (value.IsDynamic()) {
        AppendBinding(context, value.binding, out);
    } else {
        out.AppendFormat("{:.2f}", value.defaultValue);
    }
}

void AppendValue(const EnvQueryDescribeContext& context, const AiDataProviderBoolValue& value,
                 StringBuilderBase& out) noexcept {
    if (value.IsDynamic()) {
        AppendBinding(context, value.binding, out);
    } else {
        out.Append(value.defaultValue ? "true" : "false");
    }
}

void AppendFromOrTo(const EnvQueryDescribeContext& context,
                    const AiDataProviderBoolValue& fromContext, const Guid& type,
                    StringBuilderBase& out) noexcept {
    if (!fromContext.IsDynamic()) {
        out.Append(fromContext.defaultValue ? "from " : "to ");
        AppendContext(context, type, out);
        return;
    }

    out.Append("from or to ");
    AppendContext(context, type, out);
    out.Append(" (");
    AppendValue(context, fromContext, out);
    out.Append(")");
}

void AppendDirection(const EnvQueryDescribeContext& context, const EnvDirection& direction,
                     StringBuilderBase& out) noexcept {
    out.Append("[");
    if (direction.mode == EnvDirectionMode::Rotation) {
        AppendContext(context, direction.rotation, out);
        out.Append(" rotation]");
        return;
    }

    AppendContext(context, direction.lineFrom, out);
    out.Append(" to ");
    AppendContext(context, direction.lineTo, out);
    out.Append("]");
}

void AppendTraceTarget(const EnvQueryDescribeContext& context,
                       const eqs_trace::EnvTraceRuntime& trace, StringBuilderBase& out) noexcept {
    switch (trace.mode) {
    case EnvQueryTrace::None:
        out.Append("nothing");
        return;
    case EnvQueryTrace::Navigation:
        out.Append("navmesh");
        return;
    case EnvQueryTrace::NavigationOverLedges:
        out.Append("navmesh over ledges");
        return;
    case EnvQueryTrace::GeometryByChannel:
        out.Append(context.world.CollisionProfiles().ChannelName(trace.channel));
        return;
    case EnvQueryTrace::GeometryByProfile:
        out.AppendFormat("profile {}", trace.profile.View());
        return;
    }
}

void AppendShape(EnvTraceShape shape, const Vec3d& extent, StringBuilderBase& out) noexcept {
    switch (shape) {
    case EnvTraceShape::Line:
        out.Append("line");
        return;
    case EnvTraceShape::Box:
        out.AppendFormat("box (half extent {:.2f} {:.2f} {:.2f})", extent.x, extent.y, extent.z);
        return;
    case EnvTraceShape::Sphere:
        out.AppendFormat("sphere (radius {:.2f})", extent.x);
        return;
    case EnvTraceShape::Capsule:
        out.AppendFormat("capsule (radius {:.2f}, half height {:.2f})", extent.x, extent.z);
        return;
    }
}

} // namespace rocks::eqs_text
