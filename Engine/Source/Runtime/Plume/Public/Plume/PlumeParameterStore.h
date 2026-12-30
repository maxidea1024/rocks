#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeLayout.h>

namespace rocks {

struct PlumeParameterStoreOptions {
    // 이름이 없을 때 "User." 접두를 붙여 한 번 더 찾는다(UE FNiagaraUserRedirectionParameterStore).
    // 컴포넌트·Sparks가 쓰는 User 저장소에 켠다.
    bool userRedirection = false;
};

// 매개변수 저장소다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.3·5.8.2절, UE
// FNiagaraParameterStore). 매개변수(이름·타입)마다 값 byte·객체 slot·포트 slot·position 원값을
// 갖고, 다른 저장소로 값을 옮기는 결합을 가진다.
//
// 사용 예(User → 시스템 실행 저장소):
//   PlumeParameterStore user({.userRedirection = true});
//   PlumeParameterStore system;
//   user.AddParameter("User.Rate", PlumeTypes::Float);
//   system.AddParameter("User.Rate", PlumeTypes::Float);
//   user.Bind(system);               // 같은 이름·타입 쌍을 묶고 한 번 복사한다
//   user.SetFloat("Rate", 30.0f);    // redirection으로 "User.Rate"
//   user.Tick();                     // 값 표지가 섰으므로 system에 복사하고 system 표지를 세운다
//
// 이름: ASCII 대소문자를 무시해 비교한다(UE FName). 같은 이름에 다른 타입은 둘 수 없다.
// 오류 규칙: 이름이 없으면 NotFound, 타입이 다르면 TypeMismatch이고 둘 다 경고 로그를 남기며 값은
// 바꾸지 않는다(조용히 버리지 않는다). 이름 조회는 선형이므로 자주 쓰는 값은 FindIndex 결과로
// SetValueAt을 쓴다.
// 객체·포트 slot은 약한 handle이다. 저장소는 객체 수명을 늘리지 않는다.
// 수명: 결합된 저장소가 먼저 없어지면 소멸자가 양쪽 결합을 푼다. 저장소는 옮기거나 복사할 수
// 없다(결합이 주소를 가리킨다).
// 스레드: 한 스레드에서 쓴다. 결합된 저장소들도 같은 스레드에서 Tick한다.
class ROCKS_PLUME_API PlumeParameterStore {
public:
    explicit PlumeParameterStore(PlumeParameterStoreOptions options = {}) noexcept;
    ~PlumeParameterStore() noexcept;

    PlumeParameterStore(const PlumeParameterStore&) = delete;
    PlumeParameterStore& operator=(const PlumeParameterStore&) = delete;
    PlumeParameterStore(PlumeParameterStore&&) = delete;
    PlumeParameterStore& operator=(PlumeParameterStore&&) = delete;

    // 매개변수를 더하고 index를 돌려준다. 값은 0, 객체·포트는 빈 handle이다. layout 판을 올리고
    // 이 저장소가 낀 결합을 다시 만든다(다시 만든 결합은 곧바로 한 번 복사한다).
    // 오류: InvalidArgument(빈 이름·등록되지 않은 타입·그래프 전용 타입), AlreadyExists(같은 이름),
    // OutOfMemory.
    Result<int32> AddParameter(StringView name, PlumeTypeId type) noexcept;

    // 매개변수를 지운다(뒤 index가 앞으로 당겨진다). 결합 재구성이 실패하면 매개변수는 지워진 채
    // 그 결합이 불완전해지고(Error 로그) 첫 오류를 돌려준다. 오류: NotFound, OutOfMemory.
    Result<void> RemoveParameter(StringView name) noexcept;

    int32 Count() const noexcept;

    // 이름의 index다(redirection 포함). 오류: NotFound(로그 없음 — 조회 함수다).
    Result<int32> FindIndex(StringView name) const noexcept;

    // index 접근이다. 전제: 0 ≤ index < Count().
    StringView NameAt(int32 index) const noexcept;
    PlumeTypeId TypeAt(int32 index) const noexcept;

    // 값 byte다(객체·포트는 빈 Span). 전제: 0 ≤ index < Count(). 수명: AddParameter·
    // RemoveParameter가 값 저장소를 다시 잡거나 옮기면 무효다.
    Span<const uint8> ValueAt(int32 index) const noexcept;

    // 객체 매개변수 값이다(Object 등급이 아니면 빈 handle — Docs/Design/Plume/10-Renderers/
    // 10.17-Pu7dMeshPrep.ko.md 10.17.5절, 렌더러 User 객체 읽기). 전제: 0 ≤ index < Count().
    //
    // 사용 예:
    //   const ObjectHandle mesh = users.ObjectAt(index);
    ObjectHandle ObjectAt(int32 index) const noexcept;

    // 객체 매개변수 값의 공간이다(Object 등급이 아니면 Asset — Docs/Design/Plume/09-DataPorts/
    // 09.15-Pu8f4ExportPort.ko.md 9.15.4절, PUD314). 전제: 0 ≤ index < Count().
    PlumeObjectSpace ObjectSpaceAt(int32 index) const noexcept;

    // 값 byte를 쓴다. 크기가 타입 값 크기와 달라야 InvalidArgument, 객체·포트·position은
    // TypeMismatch(전용 함수를 쓴다). 전제: 0 ≤ index < Count().
    Result<void> SetValueAt(int32 index, Span<const uint8> bytes) noexcept;

    Result<void> SetFloat(StringView name, float value) noexcept;
    // half 매개변수에 binary16(round-to-nearest-even)으로 넣는다.
    Result<void> SetHalf(StringView name, float value) noexcept;
    Result<void> SetInt(StringView name, int32 value) noexcept;
    // 참 = −1, 거짓 = 0으로 넣는다(VM·GPU 표현).
    Result<void> SetBool(StringView name, bool value) noexcept;
    Result<void> SetVec2(StringView name, const Vec2& value) noexcept;
    Result<void> SetVec3(StringView name, const Vec3& value) noexcept;
    Result<void> SetVec4(StringView name, const Vec4& value) noexcept;
    Result<void> SetColor(StringView name, const LinearColor& value) noexcept;
    Result<void> SetQuat(StringView name, const Quat& value) noexcept;
    Result<void> SetMatrix(StringView name, const Mat4& value) noexcept;
    // 원값을 두고 float 값 = 원값 − LWC tile 원점으로 쓴다(5.5절).
    Result<void> SetPosition(StringView name, const Vec3d& value) noexcept;
    Result<void> SetDouble(StringView name, double value) noexcept;
    // object·material·staticMesh·texture·renderTarget 매개변수에 쓴다. space는 value가 어느
    // Registry handle인가다(빈 handle도 공간을 가진다 — 빈 World 값은 World 객체 없음, PUD314).
    // World는 object 타입만 받는다(다른 타입이면 TypeMismatch·Warning — PUD315). 오류(값 그대로):
    // 이름 없음 NotFound, Object 등급이 아님 TypeMismatch.
    //
    // 사용 예:
    //   users.SetObject("User.Handler", actor, PlumeObjectSpace::World);
    Result<void> SetObject(StringView name, ObjectHandle value,
                           PlumeObjectSpace space = PlumeObjectSpace::Asset) noexcept;
    Result<void> SetPort(StringView name, ObjectHandle value) noexcept;
    // 그 밖 값 타입(enum·struct·id·randInfo 등)이다. type이 매개변수 타입과 같아야 하고 크기가 값
    // 크기와 같아야 한다(InvalidArgument).
    Result<void> SetValue(StringView name, PlumeTypeId type, Span<const uint8> bytes) noexcept;

    Result<float> GetFloat(StringView name) const noexcept;
    Result<float> GetHalf(StringView name) const noexcept;
    Result<int32> GetInt(StringView name) const noexcept;
    Result<bool> GetBool(StringView name) const noexcept;
    Result<Vec2> GetVec2(StringView name) const noexcept;
    Result<Vec3> GetVec3(StringView name) const noexcept;
    Result<Vec4> GetVec4(StringView name) const noexcept;
    Result<LinearColor> GetColor(StringView name) const noexcept;
    Result<Quat> GetQuat(StringView name) const noexcept;
    Result<Mat4> GetMatrix(StringView name) const noexcept;
    // 원값(double)이다. float 값은 ValueAt으로 읽는다.
    Result<Vec3d> GetPosition(StringView name) const noexcept;
    Result<double> GetDouble(StringView name) const noexcept;
    Result<ObjectHandle> GetObject(StringView name) const noexcept;
    // 객체 값의 공간이다(PUD314). 오류 규칙은 GetObject와 같다.
    Result<PlumeObjectSpace> GetObjectSpace(StringView name) const noexcept;
    Result<ObjectHandle> GetPort(StringView name) const noexcept;
    // out 크기가 값 크기와 같아야 한다(InvalidArgument).
    Result<void> GetValue(StringView name, PlumeTypeId type, Span<uint8> out) const noexcept;

    // LWC tile 원점(cm)을 바꾸고 모든 position의 float 값을 다시 계산한다(값 표지가 선다).
    void SetLwcTileOrigin(const Vec3d& origin) noexcept;
    Vec3d LwcTileOrigin() const noexcept;

    // 변경 표지다. Tick이 결합 대상에 옮긴 뒤 지운다.
    bool ValuesDirty() const noexcept;
    bool ObjectsDirty() const noexcept;
    bool PortsDirty() const noexcept;
    bool PositionsDirty() const noexcept;

    // 매개변수를 더하거나 지울 때마다 오른다.
    uint32 LayoutVersion() const noexcept;

    // destination으로 옮기는 결합을 만든다(이미 있으면 다시 만든다). 이름·타입이 같은 쌍만 옮기고
    // 만든 뒤 한 번 복사한다. 오류: InvalidArgument(자기 자신), OutOfMemory.
    Result<void> Bind(PlumeParameterStore& destination) noexcept;

    // 결합을 푼다. 없으면 아무것도 하지 않는다.
    void Unbind(PlumeParameterStore& destination) noexcept;

    // 이 저장소가 원본인 결합을 모두 푼다.
    void UnbindAll() noexcept;

    // 이 저장소가 원본인 결합 수다.
    int32 BindingCount() const noexcept;

    // 이 저장소가 대상인 결합 수다(이 저장소로 옮기는 원본 수).
    int32 SourceCount() const noexcept;

    // 표지가 선 종류만 모든 결합 대상에 옮기고 대상의 같은 표지를 세운 뒤 자기 표지를 지운다.
    // 사슬은 원본부터 Tick해야 한 번에 끝까지 간다.
    void Tick() noexcept;

private:
    struct Parameter {
        explicit Parameter(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        PlumeTypeId type;
        PlumeTypeClass typeClass = PlumeTypeClass::Numeric;
        uint32 offset = 0; // 값 byte offset
        uint32 bytes = 0;  // 값 크기
        int32 slot = -1;   // 객체·포트·position 배열 index(그 밖은 −1)
    };

    struct ValueCopy {
        uint32 source = 0;
        uint32 destination = 0;
        uint32 bytes = 0;
    };

    struct SlotCopy {
        int32 source = 0;
        int32 destination = 0; // position은 대상 매개변수 index(float 값을 대상 원점으로 다시 계산)
    };

    struct Binding {
        explicit Binding(Allocator& allocator) noexcept
            : values(allocator), objects(allocator), ports(allocator), positions(allocator) {
        }

        PlumeParameterStore* destination = nullptr;
        Array<ValueCopy> values;
        Array<SlotCopy> objects;
        Array<SlotCopy> ports;
        Array<SlotCopy> positions;
    };

    Result<int32> Lookup(StringView name) const noexcept;
    Result<int32> LookupChecked(StringView name, PlumeTypeId type,
                                const char* operation) const noexcept;
    Result<int32> LookupClass(StringView name, PlumeTypeClass typeClass,
                              const char* operation) const noexcept;
    Result<void> WriteValue(StringView name, PlumeTypeId type, const void* bytes,
                            usize size) noexcept;
    Result<void> ReadValue(StringView name, PlumeTypeId type, void* bytes,
                           usize size) const noexcept;
    Result<void> Relayout(int32 removedIndex) noexcept;
    Result<void> RebuildBindings() noexcept;
    Result<void> BuildBinding(Binding& binding) noexcept;
    void CopyAll(const Binding& binding) noexcept;
    void CopyDirty(const Binding& binding) noexcept;
    void RecomputePosition(int32 index) noexcept;
    void RemoveSource(PlumeParameterStore& source) noexcept;
    uint8* ValueData() noexcept;
    const uint8* ValueData() const noexcept;

    PlumeParameterStoreOptions options_;
    Array<Parameter> parameters_;
    Array<uint64> values_; // 8 byte 정렬 값 저장소(byte로 본다)
    uint32 valueBytes_ = 0;
    Array<ObjectHandle> objects_;
    // objects_와 같은 차례의 공간이다(PUD314).
    Array<PlumeObjectSpace> objectSpaces_;
    Array<ObjectHandle> ports_;
    Array<Vec3d> positions_;
    Vec3d tileOrigin_;
    Array<Binding> bindings_;
    Array<PlumeParameterStore*> sources_;
    uint32 layoutVersion_ = 0;
    bool valuesDirty_ = false;
    bool objectsDirty_ = false;
    bool portsDirty_ = false;
    bool positionsDirty_ = false;
};

} // namespace rocks
