#include "ExchangeCollision.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Text/String.h>

// 충돌 덤프 읽기다(Docs/Design/UnrealExchange 5.5절 9번·22.2절).

namespace rocks {

namespace exchange_collision {

using namespace exchange_detail;

// UE ECollisionEnabled 값 이름(CollisionEnabled 순서 — MeshAnimationAssets 4.8절 1)이다.
constexpr StringView CollisionEnabledNames[] = {"NoCollision",     "QueryOnly", "PhysicsOnly",
                                                "QueryAndPhysics", "ProbeOnly", "QueryAndProbe"};
// UE ECollisionResponse 값 이름(CollisionResponse 순서)이다.
constexpr StringView CollisionResponseNames[] = {"ECR_Ignore", "ECR_Overlap", "ECR_Block"};
// UE ECollisionChannel 값 이름의 접두와, 접두를 뗀 이름이 Rocks 열거자 이름인 기본 채널(0–7)이다.
// 그 뒤는 EngineTraceChannel1–6(8–13)과 GameTraceChannel1–(14–)다.
constexpr StringView CollisionChannelPrefix = "ECC_";
constexpr StringView BaseCollisionChannelNames[] = {"WorldStatic", "WorldDynamic", "Pawn",
                                                    "Visibility",  "Camera",       "PhysicsBody",
                                                    "Vehicle",     "Destructible"};
constexpr StringView EngineTraceChannelName = "EngineTraceChannel";
// UE가 실행 때 올리는 상자 반폭 하한(UE_KINDA_SMALL_NUMBER — ChaosInterfaceUtils.cpp:152–154)의
// 전체 크기다. 두께 0 상자(엔진 Plane)를 UE와 같은 유효 형상으로 옮긴다(5.5절 9번).
constexpr double MinBoxHalfExtent = 1.0e-4;
constexpr double MinBoxSize = 2.0 * MinBoxHalfExtent;

// 0 이상이고 하한보다 작은 크기를 하한으로 올린다(음수·NaN은 그대로 — 서비스가 거부한다).
double RaiseBoxSize(double size) noexcept {
    return size >= 0.0 && size < MinBoxSize ? MinBoxSize : size;
}

constexpr StringView GameTraceChannelName = "GameTraceChannel";
constexpr uint32 EngineTraceChannelCount = 6;
constexpr uint32 FirstEngineTraceChannel = 8;
constexpr uint32 FirstGameTraceChannel = FirstEngineTraceChannel + EngineTraceChannelCount;
static_assert(static_cast<uint32>(CollisionChannel::EngineTraceChannel1) ==
                      FirstEngineTraceChannel &&
                  static_cast<uint32>(CollisionChannel::GameTraceChannel1) == FirstGameTraceChannel,
              "CollisionChannel must follow UE ECollisionChannel order");

// name 뒤의 1부터 시작하는 번호(숫자만, 앞 0 없음)가 [1, count]면 그 번호다(아니면 0).
uint32 ChannelNumber(StringView text, StringView name, uint32 count) noexcept {
    if (text.ByteCount() <= name.ByteCount() ||
        !text.StartsWith(name, StringComparison::CaseSensitive)) {
        return 0;
    }

    const StringView digits =
        text.SliceBytes(name.ByteCount(), text.ByteCount() - name.ByteCount());
    uint32 number = 0;
    for (usize index = 0; index < digits.ByteCount(); ++index) {
        const char digit = digits.Data()[index];
        if (digit < '0' || digit > '9' || (index == 0 && digit == '0') || number > count) {
            return 0;
        }

        number = number * 10 + static_cast<uint32>(digit - '0');
    }

    return number <= count ? number : 0;
}

// UE ECollisionChannel 값 이름(ECC_ 접두 — 접두를 뗀 이름이 Rocks 열거자 이름)을 옮긴다. Rocks에
// 없는 값(ECC_OverlapAll_Deprecated·ECC_MAX)·모르는 이름은 거짓이다.
bool ParseCollisionChannel(StringView text, CollisionChannel& out) noexcept {
    if (!text.StartsWith(CollisionChannelPrefix, StringComparison::CaseSensitive)) {
        return false;
    }

    const StringView name = text.SliceBytes(CollisionChannelPrefix.ByteCount(),
                                            text.ByteCount() - CollisionChannelPrefix.ByteCount());
    const usize base = FindName(BaseCollisionChannelNames, name);
    if (base < sizeof(BaseCollisionChannelNames) / sizeof(BaseCollisionChannelNames[0])) {
        out = static_cast<CollisionChannel>(base);
        return true;
    }

    if (const uint32 engine = ChannelNumber(name, EngineTraceChannelName, EngineTraceChannelCount);
        engine != 0) {
        out = static_cast<CollisionChannel>(FirstEngineTraceChannel + engine - 1);
        return true;
    }

    const uint32 gameCount = CollisionChannelCount - FirstGameTraceChannel;
    if (const uint32 game = ChannelNumber(name, GameTraceChannelName, gameCount); game != 0) {
        out = static_cast<CollisionChannel>(FirstGameTraceChannel + game - 1);
        return true;
    }

    return false;
}

// 받지 않는 level set 계열 형상 배열이다(5.5절 9번).
struct UnsupportedShapeKey {
    StringView key;
    UnsupportedCollisionFeature feature;
};

constexpr UnsupportedShapeKey UnsupportedShapes[] = {
    {"LevelSetElems", UnsupportedCollisionFeature::LevelSet},
    {"SkinnedLevelSetElems", UnsupportedCollisionFeature::SkinnedLevelSet},
    {"MLLevelSetElems", UnsupportedCollisionFeature::MLLevelSet},
    {"SkinnedTriangleMeshElems", UnsupportedCollisionFeature::SkinnedTriangleMesh},
};

// 형상 배열들을 collision에 더한다.
struct ShapeReader {
    ExchangeMeshContext& context;
    uint64 owner;
    SimpleCollision& collision;
    Array<ConvexGeometry>& convexes;

    // 형상 index의 오류 detail이다(주인 번호가 있으면 그것).
    uint64 DetailOf(uint64 index) const noexcept {
        return owner == CollisionShapeDetail ? index : owner;
    }

    // 형상 공통 필드(UE FKShapeElem)다.
    template <class Shape>
    Result<void> ReadShapeCommon(JsonValue item, Shape& shape, uint64 detail) noexcept {
        StringView name;
        if (!item.IsObject() || !OptString(Member(item, "Name"), name) ||
            !OptBool(Member(item, "bContributeToMass"), shape.contributeToMass) ||
            !OptCollisionEnabled(Member(item, "CollisionEnabled"), shape.collisionEnabled) ||
            !OptFloat(Member(item, "RestOffset"), shape.restOffset)) {
            return context.Corrupt(detail);
        }

        auto interned = context.names.TryIntern(WithoutNone(name));
        if (!interned) {
            return Result<void>::Failure(interned.Error());
        }

        shape.name = interned.Value();
        return Result<void>::Success();
    }

    Result<void> ReadSpheres(JsonValue items) noexcept {
        for (usize index = 0; index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            CollisionSphere shape;
            if (auto read = ReadShapeCommon(item, shape, DetailOf(index)); !read) {
                return read;
            }

            if (!OptVector(Member(item, "Center"), shape.center) ||
                !OptFloat(Member(item, "Radius"), shape.radius)) {
                return context.Corrupt(DetailOf(index));
            }

            if (auto pushed = collision.spheres.TryPushBack(shape); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadBoxes(JsonValue items) noexcept {
        for (usize index = 0; index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            CollisionBox shape;
            if (auto read = ReadShapeCommon(item, shape, DetailOf(index)); !read) {
                return read;
            }

            if (!OptVector(Member(item, "Center"), shape.center) ||
                !OptRotator(Member(item, "Rotation"), shape.rotation) ||
                !OptNumber(Member(item, "X"), shape.size.x) ||
                !OptNumber(Member(item, "Y"), shape.size.y) ||
                !OptNumber(Member(item, "Z"), shape.size.z)) {
                return context.Corrupt(DetailOf(index));
            }

            shape.size.x = RaiseBoxSize(shape.size.x);
            shape.size.y = RaiseBoxSize(shape.size.y);
            shape.size.z = RaiseBoxSize(shape.size.z);

            if (auto pushed = collision.boxes.TryPushBack(shape); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadCapsules(JsonValue items) noexcept {
        for (usize index = 0; index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            CollisionCapsule shape;
            if (auto read = ReadShapeCommon(item, shape, DetailOf(index)); !read) {
                return read;
            }

            if (!OptVector(Member(item, "Center"), shape.center) ||
                !OptRotator(Member(item, "Rotation"), shape.rotation) ||
                !OptFloat(Member(item, "Radius"), shape.radius) ||
                !OptFloat(Member(item, "Length"), shape.length)) {
                return context.Corrupt(DetailOf(index));
            }

            if (auto pushed = collision.capsules.TryPushBack(shape); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 테이퍼드 캡슐이다. Width ≠ 0·bOneSidedCollision은 Rocks 필드가 없어 센다(MeshAnimationAssets
    // 4.8절 6).
    Result<void> ReadTaperedCapsules(JsonValue items, uint64& widths, uint64& oneSided) noexcept {
        for (usize index = 0; index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            CollisionTaperedCapsule shape;
            if (auto read = ReadShapeCommon(item, shape, DetailOf(index)); !read) {
                return read;
            }

            double width = 0.0;
            bool sided = false;
            if (!OptVector(Member(item, "Center"), shape.center) ||
                !OptRotator(Member(item, "Rotation"), shape.rotation) ||
                !OptFloat(Member(item, "Radius0"), shape.radius0) ||
                !OptFloat(Member(item, "Radius1"), shape.radius1) ||
                !OptFloat(Member(item, "Length"), shape.length) ||
                !OptNumber(Member(item, "Width"), width) ||
                !OptBool(Member(item, "bOneSidedCollision"), sided)) {
                return context.Corrupt(DetailOf(index));
            }

            widths += width != 0.0 ? 1 : 0;
            oneSided += sided ? 1 : 0;
            if (auto pushed = collision.taperedCapsules.TryPushBack(shape); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 볼록 형상이다(점·index는 ConvexGeometry, transform은 UE FTransform 덤프).
    Result<void> ReadConvexes(JsonValue items) noexcept {
        for (usize index = 0; index < items.Size(); ++index) {
            const JsonValue item = items.At(index);
            CollisionConvex shape;
            if (auto read = ReadShapeCommon(item, shape, DetailOf(index)); !read) {
                return read;
            }

            const JsonValue vertices = Member(item, "VertexData");
            const JsonValue indices = Member(item, "IndexData");
            const JsonValue transform = Member(item, "Transform");
            if (!OptArray(vertices) || !OptArray(indices) ||
                (transform.IsValid() && !transform.IsObject()) ||
                !OptQuat(Member(transform, "Rotation"), shape.transform.rotation) ||
                !OptVector(Member(transform, "Translation"), shape.transform.translation) ||
                !OptVector(Member(transform, "Scale3D"), shape.transform.scale)) {
                return context.Corrupt(DetailOf(index));
            }

            auto geometry = convexes.TryEmplaceBack(context.allocator);
            if (!geometry) {
                return Result<void>::Failure(geometry.Error());
            }

            for (usize point = 0; point < vertices.Size(); ++point) {
                Vec3d value;
                if (!vertices.At(point).IsValid() || !OptVector(vertices.At(point), value)) {
                    return context.Corrupt(DetailOf(index));
                }

                if (auto pushed = geometry.Value()->vertices.TryPushBack(value); !pushed) {
                    return pushed;
                }
            }

            for (usize at = 0; at < indices.Size(); ++at) {
                uint64 value = 0;
                if (!ReadUInt(indices.At(at), value) || value > NumericLimits<uint32>::Max()) {
                    return context.Corrupt(DetailOf(index));
                }

                if (auto pushed = geometry.Value()->indices.TryPushBack(static_cast<uint32>(value));
                    !pushed) {
                    return pushed;
                }
            }

            if (auto pushed = collision.convexes.TryPushBack(shape); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Read(JsonValue geometry) noexcept {
        const JsonValue spheres = Member(geometry, "SphereElems");
        const JsonValue boxes = Member(geometry, "BoxElems");
        const JsonValue capsules = Member(geometry, "SphylElems");
        const JsonValue tapered = Member(geometry, "TaperedCapsuleElems");
        const JsonValue convexItems = Member(geometry, "ConvexElems");
        if (!geometry.IsObject() || !OptArray(spheres) || !OptArray(boxes) || !OptArray(capsules) ||
            !OptArray(tapered) || !OptArray(convexItems)) {
            return context.Corrupt(DetailOf(0));
        }

        uint64 widths = 0;
        uint64 oneSided = 0;
        if (auto read = ReadSpheres(spheres); !read) {
            return read;
        }

        if (auto read = ReadBoxes(boxes); !read) {
            return read;
        }

        if (auto read = ReadCapsules(capsules); !read) {
            return read;
        }

        if (auto read = ReadTaperedCapsules(tapered, widths, oneSided); !read) {
            return read;
        }

        if (auto read = ReadConvexes(convexItems); !read) {
            return read;
        }

        for (const UnsupportedShapeKey& shape : UnsupportedShapes) {
            const JsonValue items = Member(geometry, shape.key);
            if (!OptArray(items)) {
                return context.Corrupt(DetailOf(0));
            }

            if (items.Size() != 0) {
                if (auto warned = context.Warn(AssetDiagnosticCode::UnsupportedCollisionShape,
                                               static_cast<uint64>(shape.feature), shape.key);
                    !warned) {
                    return warned;
                }
            }
        }

        if (widths != 0) {
            if (auto warned = context.Warn(
                    AssetDiagnosticCode::UnsupportedCollisionShape,
                    static_cast<uint64>(UnsupportedCollisionFeature::TaperedCapsuleWidth), "Width");
                !warned) {
                return warned;
            }
        }

        if (oneSided != 0) {
            if (auto warned = context.Warn(
                    AssetDiagnosticCode::UnsupportedCollisionShape,
                    static_cast<uint64>(UnsupportedCollisionFeature::TaperedCapsuleOneSided),
                    "bOneSidedCollision");
                !warned) {
                return warned;
            }
        }

        return Result<void>::Success();
    }
};

} // namespace exchange_collision

namespace exchange_detail {

bool OptCollisionEnabled(JsonValue value, CollisionEnabled& out) noexcept {
    using namespace exchange_collision;
    if (!value.IsValid()) {
        return true;
    }

    const usize index = value.IsString()
                            ? FindName(CollisionEnabledNames, value.GetString())
                            : sizeof(CollisionEnabledNames) / sizeof(CollisionEnabledNames[0]);
    if (index == sizeof(CollisionEnabledNames) / sizeof(CollisionEnabledNames[0])) {
        return false;
    }

    out = static_cast<CollisionEnabled>(index);
    return true;
}

bool OptCollisionChannel(JsonValue value, CollisionChannel& out) noexcept {
    return !value.IsValid() ||
           (value.IsString() && exchange_collision::ParseCollisionChannel(value.GetString(), out));
}

Result<void> ReadChannelResponses(ExchangeMeshContext& context, JsonValue set, uint64 owner,
                                  Array<ChannelResponse>& out) noexcept {
    using namespace exchange_collision;
    const JsonValue responses = Member(set, "ResponseArray");
    if ((set.IsValid() && !set.IsObject()) || !OptArray(responses)) {
        return context.Corrupt(owner == CollisionShapeDetail ? 0 : owner);
    }

    const usize count = responses.IsValid() ? responses.Size() : 0;
    for (usize index = 0; index < count; ++index) {
        const JsonValue item = responses.At(index);
        const uint64 detail = owner == CollisionShapeDetail ? index : owner;
        StringView channel;
        StringView response;
        if (!item.IsObject() || !OptString(Member(item, "Channel"), channel) ||
            !OptString(Member(item, "Response"), response) || channel.IsEmpty()) {
            return context.Corrupt(detail);
        }

        const usize responseIndex = FindName(CollisionResponseNames, response);
        if (responseIndex == sizeof(CollisionResponseNames) / sizeof(CollisionResponseNames[0])) {
            return context.Corrupt(detail);
        }

        ChannelResponse entry(context.allocator);
        entry.response = static_cast<CollisionResponse>(responseIndex);
        if (auto assigned = entry.channel.TryAssign(channel); !assigned) {
            return assigned;
        }

        if (auto pushed = out.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadCollisionShapes(ExchangeMeshContext& context, JsonValue geometry, uint64 owner,
                                 SimpleCollision& out, Array<ConvexGeometry>& convexes) noexcept {
    exchange_collision::ShapeReader reader{context, owner, out, convexes};
    return reader.Read(geometry);
}

} // namespace exchange_detail

} // namespace rocks
