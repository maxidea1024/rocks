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
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCollectionLayout.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumeStoredParameter.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 매개변수 컬렉션 레이아웃 하나의 값이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.3절, UE UNiagaraParameterCollectionInstance의 저장소).
// World 값·시스템 override 사본·만든 값이 모두 이 타입이다. 인스턴스는 SharedPtr로 쥔다 — 값
// 객체가 먼저 지워져도 묶인 인스턴스가 읽는 byte와 포트 실행 객체는 살아 있다.
//
// 값 byte 둘을 갖는다:
// - written: 게임이 Set으로 쓰는 값이다. Get도 이것을 읽는다(반영 전 값도 보인다 — UE Get과 같음).
// - published: 시뮬레이션이 읽는 값이다. Publish가 written을 복사한다.
// byte 꼴은 레이아웃 entry의 offset·size다(PlumeStoredParameter 값 꼴 — position은 World cm
// double 3개). 크기는 만들 때 정하고 바꾸지 않으므로 Published() span은 저장소가 살아 있는 동안
// 유효하다.
//
// 사용 예:
//   auto store = PlumeCollectionStore::Create(allocator, layout);
//   (void)store.Value()->ApplyOverrides(instance.overrides.View(), instance.overrideObjects.View(),
//                                       names);
//   (void)store.Value()->SetFloat("Strength", 2.0f);   // "NPC.<ns>.Strength"
//   if (store.Value()->Publish()) { /* revision이 올랐다 */ }
//
// 오류 규칙(Set·Get): 없는 이름 NotFound, 타입 다름 TypeMismatch이고 이름마다 한 번 Warning을
// 남긴다(PUD537). 값은 바꾸지 않는다. 객체 Set은 없다(컬렉션 안 객체·포트는 자산이 정한다).
// 머티리얼 파라미터 컬렉션에 이어진 항목(레이아웃 IsDriven)의 Set은 Unsupported이고 이름마다 한 번
// Warning이다(PUD520·PUD564 — 값은 머티리얼 쪽에서 바꾼다). 그 값은 WriteDriven으로만 쓴다.
// 스레드: 만든 스레드(World 게임 스레드) 전용이다.
class ROCKS_PLUME_API PlumeCollectionStore {
public:
    // written = published = 레이아웃 기본값, 객체 표 = 레이아웃 객체 표, revision 1로 만든다.
    // 오류: layout이 null이면 InvalidArgument, OutOfMemory.
    static Result<SharedPtr<PlumeCollectionStore>>
    Create(Allocator& allocator, SharedPtr<const PlumeCollectionLayout> layout) noexcept;

    PlumeCollectionStore(Allocator& allocator,
                         SharedPtr<const PlumeCollectionLayout> layout) noexcept;
    ~PlumeCollectionStore() noexcept;

    PlumeCollectionStore(const PlumeCollectionStore&) = delete;
    PlumeCollectionStore& operator=(const PlumeCollectionStore&) = delete;
    PlumeCollectionStore(PlumeCollectionStore&&) = delete;
    PlumeCollectionStore& operator=(PlumeCollectionStore&&) = delete;

    // override 인스턴스의 값을 written과 객체 표에 입히고 dirty를 세운다. 만들 때(포트 실행 객체를
    // 채우기 전)와 자산 새 판의 제자리 갱신 때만 부른다. 이름은 Find 규칙이다. 없는 이름·타입
    // 다름·저장 형식이 잘못된 항목은 Warning 한 줄을 내고 건너뛴다(PUD538). 이름 원문은 names(자산
    // 을 읽은 registry의 pool)에서 읽는다.
    // 오류(아무것도 바꾸지 않음): objects 수가 Object·DataPort override 수와 다르면 CorruptData,
    // 이름 읽기 실패(그 pool의 오류).
    Result<void> ApplyOverrides(Span<const PlumeStoredParameter> overrides,
                                Span<const ObjectHandle> objects, NamePool& names) noexcept;

    // written·객체 표를 layout의 기본값으로 되돌리고 dirty를 세운다(자산 새 판의 제자리 갱신 —
    // 12.12.8절, 게임이 Set한 값은 버린다). layout은 지금 레이아웃과 SameShape여야 하고, 그 뒤로는
    // 새 layout을 쓴다. 포트 실행 객체는 그대로다.
    // 오류: null이거나 모양이 다르면 InvalidArgument(아무것도 바꾸지 않음).
    Result<void> ResetToLayout(SharedPtr<const PlumeCollectionLayout> layout) noexcept;

    // 레이아웃만 바꾼다(머티리얼 연결 표를 다시 만든 같은 모양 레이아웃 — 12.13.6절). 값·객체·
    // dirty는 그대로다. 오류: null이거나 모양이 다르면 InvalidArgument(아무것도 바꾸지 않음).
    Result<void> Relink(SharedPtr<const PlumeCollectionLayout> layout) noexcept;

    // 머티리얼에 이어진 항목의 값을 written에 쓴다(Set 거절을 넘는다 — 12.13.6절). bytes가 지금
    // 값과 비트까지 같으면 dirty를 세우지 않고 거짓, 바꿨으면 참이다.
    // 오류: 항목 번호가 범위 밖이거나 bytes 크기가 항목 크기와 다르면 InvalidArgument.
    Result<bool> WriteDriven(usize entry, Span<const uint8> bytes) noexcept;

    // DataPort 매개변수 객체 slot의 포트 실행 객체를 둔다(만든 쪽이 만들 때 한 번 — 그 뒤 바꾸지
    // 않는다). 저장소가 살아 있는 동안 살고, 이 저장소를 읽는 인스턴스들이 함께 쓴다.
    // 오류: slot이 DataPort entry의 것이 아니거나 이미 있으면 InvalidArgument, runtime이 null이면
    // InvalidArgument.
    Result<void> SetPortRuntime(int32 slot, UniquePtr<PlumePortRuntime> runtime) noexcept;

    Result<void> SetFloat(StringView name, float value) noexcept;
    // half 매개변수에 binary16(round-to-nearest-even)으로 넣는다.
    Result<void> SetHalf(StringView name, float value) noexcept;
    Result<void> SetInt(StringView name, int32 value) noexcept;
    // 참 = −1, 거짓 = 0으로 넣는다(VM 표현).
    Result<void> SetBool(StringView name, bool value) noexcept;
    Result<void> SetVec2(StringView name, const Vec2& value) noexcept;
    Result<void> SetVec3(StringView name, const Vec3& value) noexcept;
    Result<void> SetVec4(StringView name, const Vec4& value) noexcept;
    Result<void> SetColor(StringView name, const LinearColor& value) noexcept;
    Result<void> SetQuat(StringView name, const Quat& value) noexcept;
    Result<void> SetMatrix(StringView name, const Mat4& value) noexcept;
    // World cm 원값이다. 읽는 인스턴스가 자기 tile 원점으로 푼다(PUD541).
    Result<void> SetPosition(StringView name, const Vec3d& value) noexcept;
    // double은 Set·Get만 된다(스크립트는 읽지 못한다).
    Result<void> SetDouble(StringView name, double value) noexcept;
    // 그 밖 값 타입(enum·struct 등)이다. type이 매개변수 타입과 같아야 하고(TypeMismatch) 크기가
    // 값 크기와 같아야 한다(InvalidArgument).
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
    Result<Vec3d> GetPosition(StringView name) const noexcept;
    Result<double> GetDouble(StringView name) const noexcept;
    // out 크기가 값 크기와 같아야 한다(InvalidArgument).
    Result<void> GetValue(StringView name, PlumeTypeId type, Span<uint8> out) const noexcept;

    // dirty면 written을 published로 복사하고 revision을 1 올리고 dirty를 내린 뒤 참이다. 아니면
    // 아무것도 하지 않고 거짓이다.
    bool Publish() noexcept;

    bool IsDirty() const noexcept;
    Span<const uint8> Published() const noexcept;
    Span<const uint8> Written() const noexcept;
    const PlumeCollectionLayout& Layout() const noexcept;
    const SharedPtr<const PlumeCollectionLayout>& LayoutRef() const noexcept;
    // 객체 표의 slot 값이다(약한 handle). 전제: 0 ≤ slot < 객체 수.
    ObjectHandle ObjectAt(int32 slot) const noexcept;
    // DataPort slot의 포트 실행 객체다(없으면 null). 전제: 0 ≤ slot < 객체 수.
    PlumePortRuntime* PortRuntimeAt(int32 slot) const noexcept;
    // Publish가 값을 바꿀 때마다 1씩 는다(처음 1).
    uint64 Revision() const noexcept;

private:
    Result<int32> Lookup(StringView name, PlumeTypeId type, bool write) const noexcept;
    Result<void> Write(StringView name, PlumeTypeId type, const void* bytes, usize size) noexcept;
    Result<void> Read(StringView name, PlumeTypeId type, void* bytes, usize size) const noexcept;
    void WarnOnce(StringView name, StringView message, PlumeTypeId actual,
                  PlumeTypeId requested) const noexcept;
    // warned에 name이 처음이면 기억하고 참이다(이름마다 한 번 — PUD537).
    bool FirstWarning(Array<String>& warned, StringView name) const noexcept;
    void WarnDrivenOnce(StringView name) const noexcept;

    Allocator* allocator_;
    SharedPtr<const PlumeCollectionLayout> layout_;
    Array<uint8> written_;
    Array<uint8> published_;
    Array<ObjectHandle> objects_;
    Array<UniquePtr<PlumePortRuntime>> ports_;
    // 경고를 낸 이름이다(이름마다 한 번 — PUD537).
    mutable Array<String> warned_;
    // 연결된 이름 Set 경고를 낸 이름이다(타입 경고와 따로 — PUD564).
    mutable Array<String> warnedDriven_;
    uint64 revision_ = 1;
    bool dirty_ = false;
};

} // namespace rocks
