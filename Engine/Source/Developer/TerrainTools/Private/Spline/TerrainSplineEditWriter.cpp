// TerrainSplineEdit이 고친 것을 World에 쓴다(Docs/Design/Terrain 8.12.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainSplineComponentPlacement.h"
#include "TerrainSplineEditWriter.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Collision/BodyCollisionDefaults.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Hash/Fnv1a.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Object/EditObjects.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/ValueCopy.h>
#include <Object/ValueSame.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>
#include <Terrain/Splines/TerrainSplineSegment.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.h>
#include <Terrain/Splines/TerrainSplineSegmentMesh.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainComponentPrepare.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// 한 객체의 편집에 드는 필드 수의 상한이다(점의 필드 수).
constexpr usize SplineMaxFields = 18;

// 새 객체 이름의 앞부분이다(뒤에 번호).
constexpr StringView SplinePointName("TerrainSplinePoint");
constexpr StringView SplineSegmentName("TerrainSplineSegment");

// 점의 필드 하나다: 이름, 같은지, 값을 객체에 넣기.
struct SplinePointField {
    StringView name;
    bool (*isSame)(const TerrainSplinePointValues& a, const TerrainSplinePointValues& b) noexcept;
    Result<void> (*write)(TerrainSplinePoint& point,
                          const TerrainSplinePointValues& values) noexcept;
};

// value를 field에 복사한다. field의 할당기는 그대로다. 오류: 할당 실패(바뀌지 않는다).
template <class T>
Result<void> CopySplineField(T& field, const T& value) noexcept {
    if constexpr (requires { field.collision.profileName; }) {
        return detail::TryCopyValue(field, value, field.collision.profileName.GetAllocator());
    } else if constexpr (requires { field.objectPath; }) {
        return field.TryAssign(value);
    } else {
        return detail::TryCopyValue(field, value, field.GetAllocator());
    }
}

template <auto Field, auto Value>
constexpr SplinePointField MakeSplinePointField(StringView name) noexcept {
    return {name,
            [](const TerrainSplinePointValues& a, const TerrainSplinePointValues& b) noexcept {
                return a.*Value == b.*Value;
            },
            [](TerrainSplinePoint& point, const TerrainSplinePointValues& values) noexcept {
                point.*Field = values.*Value;
                return Result<void>::Success();
            }};
}

// 점의 메시 값 하나다.
template <auto Field, auto Value>
constexpr SplinePointField MakeSplineMeshField(StringView name) noexcept {
    return {name,
            [](const TerrainSplinePointValues& a, const TerrainSplinePointValues& b) noexcept {
                return detail::SameValue(a.mesh.Get().*Value, b.mesh.Get().*Value);
            },
            [](TerrainSplinePoint& point, const TerrainSplinePointValues& values) noexcept {
                return CopySplineField(point.*Field, values.mesh.Get().*Value);
            }};
}

using SplinePoint = TerrainSplinePoint;
using SplineValues = TerrainSplinePointValues;
using SplineMesh = TerrainSplinePointMesh;

const SplinePointField SplinePointFields[] = {
    MakeSplinePointField<&SplinePoint::location, &SplineValues::location>("location"),
    MakeSplinePointField<&SplinePoint::rotation, &SplineValues::rotation>("rotation"),
    MakeSplinePointField<&SplinePoint::width, &SplineValues::width>("width"),
    MakeSplinePointField<&SplinePoint::layerWidthRatio, &SplineValues::layerWidthRatio>(
        "layerWidthRatio"),
    MakeSplinePointField<&SplinePoint::sideFalloff, &SplineValues::sideFalloff>("sideFalloff"),
    MakeSplinePointField<&SplinePoint::leftSideFalloffFactor, &SplineValues::leftSideFalloffFactor>(
        "leftSideFalloffFactor"),
    MakeSplinePointField<&SplinePoint::rightSideFalloffFactor,
                         &SplineValues::rightSideFalloffFactor>("rightSideFalloffFactor"),
    MakeSplinePointField<&SplinePoint::leftSideLayerFalloffFactor,
                         &SplineValues::leftSideLayerFalloffFactor>("leftSideLayerFalloffFactor"),
    MakeSplinePointField<&SplinePoint::rightSideLayerFalloffFactor,
                         &SplineValues::rightSideLayerFalloffFactor>("rightSideLayerFalloffFactor"),
    MakeSplinePointField<&SplinePoint::endFalloff, &SplineValues::endFalloff>("endFalloff"),
    MakeSplinePointField<&SplinePoint::layerName, &SplineValues::layerName>("layerName"),
    MakeSplinePointField<&SplinePoint::raisesTerrain, &SplineValues::raisesTerrain>(
        "raisesTerrain"),
    MakeSplinePointField<&SplinePoint::lowersTerrain, &SplineValues::lowersTerrain>(
        "lowersTerrain"),
    MakeSplinePointField<&SplinePoint::meshOffset, &SplineValues::meshOffset>("meshOffset"),
    MakeSplinePointField<&SplinePoint::meshScale, &SplineValues::meshScale>("meshScale"),
    MakeSplineMeshField<&SplinePoint::mesh, &SplineMesh::mesh>("mesh"),
    MakeSplineMeshField<&SplinePoint::materialOverrides, &SplineMesh::materialOverrides>(
        "materialOverrides"),
    MakeSplineMeshField<&SplinePoint::rendering, &SplineMesh::rendering>("rendering"),
};

static_assert(sizeof(SplinePointFields) / sizeof(SplinePointFields[0]) == SplineMaxFields);

// 유한하지 않은 값(손상된 자료)은 자기 자신과 다르므로 따로 본다. 묶음이 넣는 값은 늘 유한하다.
bool IsSameSplinePoint(const TerrainSplinePointValues& a,
                       const TerrainSplinePointValues& b) noexcept {
    return a == b || (!a.isMissing && !b.isMissing && !a.IsFinite() && !b.IsFinite());
}

bool IsSameSplineLength(float a, float b) noexcept {
    return a == b || (!math::IsFinite(a) && !math::IsFinite(b));
}

bool IsSameSplineSocket(const TerrainSplineSocket& a, const TerrainSplineSocket& b) noexcept {
    return a == b || (a.name == b.name && !a.IsFinite() && !b.IsFinite());
}

// 길이는 위 규칙으로, 다른 값은 ==로 견준다.
bool IsSameSplineOption(float a, float b) noexcept {
    return IsSameSplineLength(a, b);
}

template <class T>
bool IsSameSplineOption(const T& a, const T& b) noexcept {
    return a == b;
}

bool IsSameSplineSegment(const TerrainSplineSegmentValues& a,
                         const TerrainSplineSegmentValues& b) noexcept {
    return a.startPoint == b.startPoint && a.endPoint == b.endPoint &&
           IsSameSplineLength(a.startTangentLength, b.startTangentLength) &&
           IsSameSplineLength(a.endTangentLength, b.endTangentLength) &&
           IsSameSplineSocket(a.startSocket, b.startSocket) &&
           IsSameSplineSocket(a.endSocket, b.endSocket) && a.layerName == b.layerName &&
           a.raisesTerrain == b.raisesTerrain && a.lowersTerrain == b.lowersTerrain &&
           a.randomSeed == b.randomSeed && a.meshes == b.meshes;
}

bool IsSameSplineList(Span<const ObjectHandle> a, Span<const ObjectHandle> b) noexcept {
    bool isSame = a.Size() == b.Size();
    for (usize index = 0; isSame && index < a.Size(); ++index) {
        isSame = a[index] == b[index];
    }

    return isSame;
}

// 달라진 최상위 필드들과 그 편집 항목이다.
template <class T>
class SplineFieldItems {
public:
    // T의 필드 name을 편집 항목에 넣는다. 오류: 생성 스키마에 없음 InvalidArgument.
    Result<void> Add(StringView name) noexcept {
        for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == name) {
                steps_[count_] = PathStep{field.id};
                items_[count_] = EditItem{PropertyPath{Span<const PathStep>(&steps_[count_], 1)},
                                          EditChangeKind::Committed};
                ++count_;
                return Result<void>::Success();
            }
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 객체 하나를 write로 고친다(출처 Tool).
    Result<void> Edit(World& world, ObjectHandle object, EditWriteFunction write,
                      void* user) const noexcept {
        const EditRequest request{Span<const ObjectHandle>(&object, 1),
                                  Span<const EditItem>(items_, count_), EditOrigin::Tool};
        auto edited = EditObjects(world.Objects(), world.Access(), request, write, user);
        if (!edited) {
            return Result<void>::Failure(edited.Error());
        }

        if (edited.Value().written == 1) {
            return Result<void>::Success();
        }

        const ErrorCode error = edited.Value().firstError;
        return Result<void>::Failure(error == ErrorCode::None ? ErrorCode::InvalidArgument : error);
    }

private:
    PathStep steps_[SplineMaxFields];
    EditItem items_[SplineMaxFields];
    usize count_ = 0;
};

// With의 결과를 쓰기 결과로 바꾼다.
EditWrite SplineWritten(const Result<void>& written, EditWriteState failedState) noexcept {
    return written
               ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
               : EditWrite{failedState, failedState != EditWriteState::NotWritten, written.Error()};
}

// 점 하나의 달라진 필드 쓰기다.
struct SplinePointWrite {
    World& world;
    const TerrainSplinePointValues& before;
    const TerrainSplinePointValues& after;
};

EditWrite WriteSplinePoint(void* user, ObjectHandle object, uint32) noexcept {
    const auto& write = *static_cast<const SplinePointWrite*>(user);
    EditWriteState failedState = EditWriteState::NotWritten;
    auto written = write.world.With<TerrainSplinePoint>(
        object, [&](TerrainSplinePoint& point) noexcept -> Result<void> {
            for (const SplinePointField& field : SplinePointFields) {
                if (field.isSame(write.before, write.after)) {
                    continue;
                }

                if (auto set = field.write(point, write.after); !set) {
                    return set;
                }

                failedState = EditWriteState::Partial;
            }

            return Result<void>::Success();
        });
    return SplineWritten(written, failedState);
}

// segment 하나의 쓰기다. before가 null이면(새 segment) 모두 넣고, 아니면 달라진 것만 넣는다:
// 편집 항목에 없는 필드를 쓰면 undo가 되돌리지 못한다. 목록에 없는 점을 가리키는 끝(손상된 자료)도
// 고치지 않는 한 그대로 남는다.
struct SplineSegmentWrite {
    World& world;
    const TerrainSplineSegmentValues* before;
    const TerrainSplineSegmentValues& values;
    ObjectHandle start;
    ObjectHandle end;
};

// 두 끝의 참조와 값을 넣는다. 둘째 참조가 실패하면 첫째는 이미 바뀌었을 수 있다.
Result<void> FillSplineSegment(const SplineSegmentWrite& write, ObjectHandle object) noexcept {
    return write.world.With<TerrainSplineSegment>(
        object, [&](TerrainSplineSegment& segment) noexcept -> Result<void> {
            ObjectRegistry& objects = write.world.Objects();
            const ObjectAccessContext access = write.world.Access();
            const TerrainSplineSegmentValues* const before = write.before;
            const TerrainSplineSegmentValues& values = write.values;
            if (before == nullptr || before->startPoint != values.startPoint) {
                if (auto set =
                        objects.SetReference(access, object, segment.start.point, write.start);
                    !set) {
                    return set;
                }
            }

            if (before == nullptr || before->endPoint != values.endPoint) {
                if (auto set = objects.SetReference(access, object, segment.end.point, write.end);
                    !set) {
                    return set;
                }
            }

            const auto put = [before, &values](auto& field, auto value) noexcept {
                if (before == nullptr || !IsSameSplineOption(before->*value, values.*value)) {
                    field = values.*value;
                }
            };
            const auto putSocket = [before, &values](TerrainSplineConnection& end,
                                                     auto socket) noexcept {
                if (before == nullptr || !IsSameSplineSocket(before->*socket, values.*socket)) {
                    end.socketName = (values.*socket).name;
                    end.socketLocation = (values.*socket).location;
                    end.socketRotation = (values.*socket).rotation;
                }
            };
            put(segment.start.tangentLength, &TerrainSplineSegmentValues::startTangentLength);
            put(segment.end.tangentLength, &TerrainSplineSegmentValues::endTangentLength);
            putSocket(segment.start, &TerrainSplineSegmentValues::startSocket);
            putSocket(segment.end, &TerrainSplineSegmentValues::endSocket);
            put(segment.layerName, &TerrainSplineSegmentValues::layerName);
            put(segment.raisesTerrain, &TerrainSplineSegmentValues::raisesTerrain);
            put(segment.lowersTerrain, &TerrainSplineSegmentValues::lowersTerrain);
            put(segment.randomSeed, &TerrainSplineSegmentValues::randomSeed);
            const TerrainSplineSegmentMeshes& from =
                before == nullptr ? TerrainSplineSegmentMeshes::Default() : *before->meshes;
            if (!detail::SameValue(from.meshes, values.meshes->meshes)) {
                if (auto copied = CopySplineField(segment.meshes, values.meshes->meshes); !copied) {
                    return copied;
                }
            }

            return detail::SameValue(from.rendering, values.meshes->rendering)
                       ? Result<void>::Success()
                       : CopySplineField(segment.rendering, values.meshes->rendering);
        });
}

EditWrite WriteSplineSegment(void* user, ObjectHandle object, uint32) noexcept {
    return SplineWritten(FillSplineSegment(*static_cast<const SplineSegmentWrite*>(user), object),
                         EditWriteState::Partial);
}

// 두 목록의 쓰기다.
struct SplineListWrite {
    World& world;
    Span<const ObjectHandle> points;
    Span<const ObjectHandle> segments;
};

EditWrite WriteSplineLists(void* user, ObjectHandle object, uint32) noexcept {
    const auto& write = *static_cast<const SplineListWrite*>(user);
    ObjectRegistry& objects = write.world.Objects();
    const ObjectAccessContext access = write.world.Access();
    EditWriteState failedState = EditWriteState::NotWritten;
    auto written = write.world.With<TerrainSplinesComponent>(
        object, [&](TerrainSplinesComponent& component) noexcept -> Result<void> {
            if (auto points =
                    objects.AssignReferences(access, object, component.points, write.points);
                !points) {
                return points;
            }

            failedState = EditWriteState::Partial;
            return objects.AssignReferences(access, object, component.segments, write.segments);
        });
    return SplineWritten(written, failedState);
}

// 새 segment의 난수 시작이다. 이름에서 정해 같은 조작이 같은 메시를 고른다. 0은 "아직 정하지
// 않음"이라 내지 않는다.
int32 SplineSeedOf(StringView name) noexcept {
    // UE RandomSeed처럼 음수가 아닌 값이다.
    const uint32 seed = Fnv1a32(name) & static_cast<uint32>(NumericLimits<int32>::Max());
    return seed == 0 ? 1 : static_cast<int32>(seed);
}

// outer 아래 비어 있는 이름을 고르며 하위 객체를 만든다. 번호는 firstNumber부터 하나씩 올라가 많은
// 객체를 만들어도 이름을 처음부터 다시 찾지 않는다.
class SplineObjectMaker {
public:
    SplineObjectMaker(World& world, TerrainChangeSink& sink, ObjectHandle outer, TypeId type,
                      StringView name, usize firstNumber) noexcept
        : world_(world), sink_(sink), outer_(outer), type_(type), name_(name),
          number_(firstNumber) {
    }

    // seed가 있으면 이름에서 구한 난수 시작을 거기 적는다.
    Result<ObjectHandle> Make(int32* seed = nullptr) noexcept {
        for (;; ++number_) {
            auto name = TryFormat(TerrainAllocator(), "{}_{}", name_, static_cast<uint64>(number_));
            if (!name) {
                return Result<ObjectHandle>::Failure(name.Error());
            }

            auto taken = world_.Objects().IsNameTaken(world_.Access(), outer_, name.Value().View());
            if (!taken) {
                return Result<ObjectHandle>::Failure(taken.Error());
            }

            if (!taken.Value()) {
                if (seed != nullptr) {
                    *seed = SplineSeedOf(name.Value().View());
                }

                ++number_;
                return sink_.CreateSubobject(world_, outer_, type_, name.Value().View());
            }
        }
    }

private:
    World& world_;
    TerrainChangeSink& sink_;
    ObjectHandle outer_;
    TypeId type_;
    StringView name_;
    usize number_;
};

// 등록 전에 spline component를 root의 정한 자리에 붙인다.
class SplineComponentPrepare final : public TerrainComponentPrepare {
public:
    explicit SplineComponentPrepare(const TerrainSplineComponentPlacement& placement) noexcept
        : placement_(placement) {
    }

    Result<void> Prepare(World& world, ObjectHandle component) noexcept override {
        return world.With<TerrainSplinesComponent>(
            component, [this](TerrainSplinesComponent& value) noexcept -> Result<void> {
                if (auto attached = value.AttachTo(placement_.root); !attached) {
                    return attached;
                }

                return value.SetRelativeTransform(placement_.relative);
            });
    }

private:
    const TerrainSplineComponentPlacement& placement_;
};

} // namespace

TerrainSplineEditWriter::TerrainSplineEditWriter(TerrainSplineEdit& edit,
                                                 TerrainChangeSink& sink) noexcept
    : edit_(edit), sink_(sink), world_(*edit.world_), made_(TerrainAllocator()) {
}

Result<bool> TerrainSplineEditWriter::Run() noexcept {
    if (!HasChanges()) {
        return Result<bool>::Success(false);
    }

    auto terrain = world_.With<Terrain>(edit_.terrain_,
                                        [](Terrain& owner) noexcept { return owner.terrainGuid; });
    if (terrain) {
        terrainGuid_ = terrain.Value();
    }

    if (auto valid = CheckValues(); !valid) {
        return Result<bool>::Failure(valid.Error());
    }

    if (auto unchanged = CheckUnchanged(); !unchanged) {
        return Result<bool>::Failure(unchanged.Error());
    }

    if (auto entered = world_.Objects().CheckEditEntry(world_.Access()); !entered) {
        return Result<bool>::Failure(Failed("start the edit", entered.Error()).Error());
    }

    if (auto written = Write(); !written) {
        DiscardMade();
        return Result<bool>::Failure(written.Error());
    }

    return Result<bool>::Success(true);
}

bool TerrainSplineEditWriter::ChangesLists() const noexcept {
    bool changes = !edit_.removed_.IsEmpty();
    for (uint32 index = 0; !changes && index < edit_.points_.Size(); ++index) {
        changes = edit_.points_[index].IsNull() && edit_.HasPoint(index);
    }

    for (uint32 index = 0; !changes && index < edit_.segments_.Size(); ++index) {
        changes = edit_.segments_[index].IsNull() && edit_.HasSegment(index);
    }

    return changes;
}

bool TerrainSplineEditWriter::HasChanges() const noexcept {
    bool changes = ChangesLists();
    for (usize index = 0; !changes && index < edit_.points_.Size(); ++index) {
        changes = !edit_.points_[index].IsNull() &&
                  !IsSameSplinePoint(edit_.network_.points[index], edit_.original_.points[index]);
    }

    for (usize index = 0; !changes && index < edit_.segments_.Size(); ++index) {
        changes = !edit_.segments_[index].IsNull() &&
                  !IsSameSplineSegment(edit_.network_.segments[index],
                                       edit_.original_.segments[edit_.segmentOrigins_[index]]);
    }

    return changes;
}

Result<void> TerrainSplineEditWriter::CheckValues() noexcept {
    const usize originalPoints = edit_.original_.points.Size();
    for (uint32 index = 0; index < edit_.points_.Size(); ++index) {
        const TerrainSplinePointValues& values = edit_.network_.points[index];
        const bool isWritten =
            edit_.HasPoint(index) &&
            (index >= originalPoints || !IsSameSplinePoint(values, edit_.original_.points[index]));
        if (isWritten && !values.IsFinite()) {
            return Failed("use a control point that is not finite", ErrorCode::InvalidArgument);
        }
    }

    for (uint32 index = 0; index < edit_.segments_.Size(); ++index) {
        const TerrainSplineSegmentValues& values = edit_.network_.segments[index];
        const uint32 origin = edit_.segmentOrigins_[index];
        if (!edit_.HasSegment(index) ||
            (origin != TerrainSplineEdit::NoIndex &&
             IsSameSplineSegment(values, edit_.original_.segments[origin]))) {
            continue;
        }

        if (!values.IsFinite()) {
            return Failed("use a tangent length or a socket that is not finite",
                          ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainSplineEditWriter::CheckUnchanged() noexcept {
    constexpr StringView Changed("write its changes because the splines changed after they were "
                                 "opened");
    if (TerrainSplinesComponent::Find(world_, edit_.terrain_) != edit_.component_) {
        return Failed(Changed, ErrorCode::StaleHandle);
    }

    if (edit_.component_.IsNull()) {
        return Result<void>::Success();
    }

    TerrainSplineNetwork now;
    bool isSame = false;
    auto read = world_.With<TerrainSplinesComponent>(
        edit_.component_, [&](TerrainSplinesComponent& component) noexcept {
            isSame = IsSameSplineList(component.points.View(), edit_.originalPoints_.View()) &&
                     IsSameSplineList(component.segments.View(), edit_.originalSegments_.View());
            return component.CopyNetwork(now);
        });
    if (!read) {
        return Failed("read the splines again", read.Error());
    }

    for (usize index = 0; isSame && index < now.points.Size(); ++index) {
        isSame = IsSameSplinePoint(now.points[index], edit_.original_.points[index]);
    }

    for (usize index = 0; isSame && index < now.segments.Size(); ++index) {
        isSame = IsSameSplineSegment(now.segments[index], edit_.original_.segments[index]);
    }

    return isSame ? Result<void>::Success() : Failed(Changed, ErrorCode::StaleHandle);
}

Result<void> TerrainSplineEditWriter::Write() noexcept {
    const bool changesLists = ChangesLists();
    using Step = Result<void> (TerrainSplineEditWriter::*)() noexcept;
    for (const Step step :
         {&TerrainSplineEditWriter::MakeComponent, &TerrainSplineEditWriter::MakePoints,
          &TerrainSplineEditWriter::MakeSegments, &TerrainSplineEditWriter::WritePoints}) {
        if (auto done = (this->*step)(); !done) {
            return done;
        }
    }

    // 여기부터 있던 segment와 목록이 새 객체를 가리킬 수 있다. 뒤의 실패가 새 객체를 없애면 끊어진
    // 참조가 남으므로 그대로 둔다: Transaction의 취소가 함께 되돌리고, 기록이 없으면 아무도 쥐지
    // 않은 객체를 수거가 치운다. 새 component는 목록을 쓸 때까지 비어 있으므로 없앤다.
    made_.Clear();
    if (auto written = WriteSegments(); !written) {
        return written;
    }

    if (!changesLists) {
        return Result<void>::Success();
    }

    if (auto listed = WriteLists(); !listed) {
        return listed;
    }

    madeComponent_ = false;
    if (edit_.removed_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto destroyed = sink_.DestroySubobjects(world_, edit_.removed_.View()); !destroyed) {
        return Failed("destroy the removed objects", destroyed.Error());
    }

    return Result<void>::Success();
}

Result<void> TerrainSplineEditWriter::MakeComponent() noexcept {
    if (!edit_.component_.IsNull()) {
        return Result<void>::Success();
    }

    auto placement =
        edit_.placedLike_.IsNull()
            ? TerrainSplineComponentPlacement::Find(world_, edit_.terrain_)
            : TerrainSplineComponentPlacement::FindLike(world_, edit_.terrain_, edit_.placedLike_);
    if (!placement) {
        return Failed("place its spline component", placement.Error());
    }

    SplineComponentPrepare prepare(placement.Value());
    auto made = sink_.AddComponent(world_, edit_.terrain_,
                                   ObjectTypeIdOf<TerrainSplinesComponent>(), prepare);
    if (!made) {
        return Failed("create its spline component", made.Error());
    }

    edit_.component_ = made.Value();
    madeComponent_ = true;
    return Result<void>::Success();
}

Result<void> TerrainSplineEditWriter::MakePoints() noexcept {
    SplineObjectMaker maker(world_, sink_, edit_.component_, ObjectTypeIdOf<TerrainSplinePoint>(),
                            SplinePointName, edit_.originalPoints_.Size());
    for (uint32 index = 0; index < edit_.points_.Size(); ++index) {
        if (!edit_.points_[index].IsNull() || !edit_.HasPoint(index)) {
            continue;
        }

        if (auto reserved = made_.TryEnsureCapacity(made_.Size() + 1); !reserved) {
            return Failed("create a control point", reserved.Error());
        }

        auto made = maker.Make();
        if (!made) {
            return Failed("create a control point", made.Error());
        }

        (void)made_.TryPushBack(made.Value());
        edit_.points_[index] = made.Value();
        // 첫 값은 편집 밖 직접 쓰기다(아직 어디에도 이어지지 않았다).
        auto filled =
            world_.With<TerrainSplinePoint>(made.Value(), [&](TerrainSplinePoint& point) noexcept {
                return point.SetValues(edit_.network_.points[index]);
            });
        if (!filled) {
            return Failed("set up a control point", filled.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainSplineEditWriter::MakeSegments() noexcept {
    SplineObjectMaker maker(world_, sink_, edit_.component_, ObjectTypeIdOf<TerrainSplineSegment>(),
                            SplineSegmentName, edit_.originalSegments_.Size());
    for (uint32 index = 0; index < edit_.segments_.Size(); ++index) {
        if (!edit_.segments_[index].IsNull() || !edit_.HasSegment(index)) {
            continue;
        }

        if (auto reserved = made_.TryEnsureCapacity(made_.Size() + 1); !reserved) {
            return Failed("create a segment", reserved.Error());
        }

        int32 seed = 0;
        auto made = maker.Make(&seed);
        if (!made) {
            return Failed("create a segment", made.Error());
        }

        (void)made_.TryPushBack(made.Value());
        edit_.segments_[index] = made.Value();
        TerrainSplineSegmentValues& values = edit_.network_.segments[index];
        values.randomSeed = values.randomSeed == 0 ? seed : values.randomSeed;
        const SplineSegmentWrite write{world_, nullptr, values, edit_.PointAt(values.startPoint),
                                       edit_.PointAt(values.endPoint)};
        if (auto filled = FillSplineSegment(write, made.Value()); !filled) {
            return Failed("set up a segment", filled.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainSplineEditWriter::WritePoints() noexcept {
    for (usize index = 0; index < edit_.original_.points.Size(); ++index) {
        const TerrainSplinePointValues& before = edit_.original_.points[index];
        const TerrainSplinePointValues& after = edit_.network_.points[index];
        if (edit_.points_[index].IsNull() || IsSameSplinePoint(before, after)) {
            continue;
        }

        SplineFieldItems<TerrainSplinePoint> fields;
        for (const SplinePointField& field : SplinePointFields) {
            if (field.isSame(before, after)) {
                continue;
            }

            if (auto added = fields.Add(field.name); !added) {
                return Failed("find a control point field", added.Error());
            }
        }

        SplinePointWrite write{world_, before, after};
        if (auto edited = fields.Edit(world_, edit_.points_[index], &WriteSplinePoint, &write);
            !edited) {
            return Failed("change a control point", edited.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainSplineEditWriter::WriteSegments() noexcept {
    for (usize index = 0; index < edit_.segments_.Size(); ++index) {
        const uint32 origin = edit_.segmentOrigins_[index];
        if (origin == TerrainSplineEdit::NoIndex || edit_.segments_[index].IsNull()) {
            continue;
        }

        const TerrainSplineSegmentValues& before = edit_.original_.segments[origin];
        const TerrainSplineSegmentValues& after = edit_.network_.segments[index];
        if (IsSameSplineSegment(before, after)) {
            continue;
        }

        struct Change {
            StringView name;
            bool isChanged;
        };
        const Change changes[] = {
            {"start",
             before.startPoint != after.startPoint ||
                 !IsSameSplineLength(before.startTangentLength, after.startTangentLength) ||
                 !IsSameSplineSocket(before.startSocket, after.startSocket)},
            {"end", before.endPoint != after.endPoint ||
                        !IsSameSplineLength(before.endTangentLength, after.endTangentLength) ||
                        !IsSameSplineSocket(before.endSocket, after.endSocket)},
            {"layerName", before.layerName != after.layerName},
            {"raisesTerrain", before.raisesTerrain != after.raisesTerrain},
            {"lowersTerrain", before.lowersTerrain != after.lowersTerrain},
            {"randomSeed", before.randomSeed != after.randomSeed},
            {"meshes", !detail::SameValue(before.meshes->meshes, after.meshes->meshes)},
            {"rendering", !detail::SameValue(before.meshes->rendering, after.meshes->rendering)},
        };
        SplineFieldItems<TerrainSplineSegment> fields;
        for (const Change& change : changes) {
            if (!change.isChanged) {
                continue;
            }

            if (auto added = fields.Add(change.name); !added) {
                return Failed("find a segment field", added.Error());
            }
        }

        SplineSegmentWrite write{world_, &before, after, edit_.PointAt(after.startPoint),
                                 edit_.PointAt(after.endPoint)};
        if (auto edited = fields.Edit(world_, edit_.segments_[index], &WriteSplineSegment, &write);
            !edited) {
            return Failed("change a segment", edited.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainSplineEditWriter::WriteLists() noexcept {
    // 지운 것과 빈 자리를 뺀 목록이다. 순서는 그대로다.
    Array<ObjectHandle> points(TerrainAllocator());
    Array<ObjectHandle> segments(TerrainAllocator());
    const auto compact = [](Span<const ObjectHandle> from, Array<ObjectHandle>& to) noexcept {
        for (const ObjectHandle object : from) {
            if (object.IsNull()) {
                continue;
            }

            if (auto added = to.TryPushBack(object); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };
    auto listed = compact(edit_.points_.View(), points);
    if (listed) {
        listed = compact(edit_.segments_.View(), segments);
    }

    SplineFieldItems<TerrainSplinesComponent> fields;
    for (const StringView name : {StringView("points"), StringView("segments")}) {
        if (listed) {
            listed = fields.Add(name);
        }
    }

    if (listed) {
        SplineListWrite write{world_, points.View(), segments.View()};
        listed = fields.Edit(world_, edit_.component_, &WriteSplineLists, &write);
    }

    return listed ? Result<void>::Success() : Failed("change its spline lists", listed.Error());
}

void TerrainSplineEditWriter::DiscardMade() noexcept {
    if (!made_.IsEmpty()) {
        if (auto destroyed = sink_.DestroySubobjects(world_, made_.View()); !destroyed) {
            (void)Failed("destroy the objects it created", destroyed.Error());
        }

        for (ObjectHandle& object : edit_.points_) {
            object = made_.Contains(object) ? ObjectHandle{} : object;
        }

        for (ObjectHandle& object : edit_.segments_) {
            object = made_.Contains(object) ? ObjectHandle{} : object;
        }

        made_.Clear();
    }

    if (madeComponent_) {
        const ObjectHandle components[] = {edit_.component_};
        if (auto destroyed = sink_.DestroyComponents(world_, components); !destroyed) {
            (void)Failed("destroy the spline component it created", destroyed.Error());
        }

        edit_.component_ = ObjectHandle{};
        madeComponent_ = false;
    }
}

Result<void> TerrainSplineEditWriter::Failed(StringView what, ErrorCode error) const noexcept {
    Log::Error(LogTerrainTools, "Terrain {Terrain} spline edit could not {What}: {Error}",
               terrainGuid_, what, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
