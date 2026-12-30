#pragma once

#include <AudioAssets/SoundClip.h>
#include <AudioAssets/WaveTableBank.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 저장하는 SoundGraph 파라미터의 타입이다(Docs/Design/AudioSystem 3.63.15절, UE
// EAudioParameterType). Trigger는 저장할 값이 없어 빠진다.
ROCKS_ENUM()
enum class SoundGraphParameterType : uint8 {
    Float = 0,
    Int = 1,
    Bool = 2,
    Time = 3,
    String = 4,
    Clip = 5,
    WaveTableBank = 6,
    FloatArray = 7,
    IntArray = 8,
    BoolArray = 9,
    TimeArray = 10,
    StringArray = 11,
    ClipArray = 12,
    WaveTableBankArray = 13,
};

// 컴포넌트가 저장하는 SoundGraph 파라미터 하나다(3.63.15절, UE FAudioParameter). 그래프의 입력
// name에 type의 값 필드를 보낸다. 다른 타입의 값 필드는 쓰지 않는다. 배열은 MaxSoundGraphArray개
// 이하다.
ROCKS_STRUCT()
struct ROCKS_ENGINEAUDIO_API SoundGraphParameter {
    ROCKS_GENERATED_BODY()

    explicit SoundGraphParameter(Allocator& allocator) noexcept
        : name(allocator), stringValue(allocator), clipValue(allocator), bankValue(allocator),
          floatArray(allocator), intArray(allocator), boolArray(allocator), timeArray(allocator),
          stringArray(allocator), clipArray(allocator), bankArray(allocator) {
    }

    // allocator로 깊이 복사한다. 오류: 할당 실패.
    Result<SoundGraphParameter> TryClone(Allocator& allocator) const noexcept;

    ROCKS_PROPERTY(Edit, Category = "Parameter", Help = "Name of the graph input.")
    String name;
    ROCKS_PROPERTY(Edit, Category = "Parameter", Help = "Type of the graph input.")
    SoundGraphParameterType type = SoundGraphParameterType::Float;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Value",
                   ShowIf = "type == SoundGraphParameterType::Float")
    float floatValue = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Value",
                   ShowIf = "type == SoundGraphParameterType::Int")
    int32 intValue = 0;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Value",
                   ShowIf = "type == SoundGraphParameterType::Bool")
    bool boolValue = false;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Value", Units = "Seconds",
                   ShowIf = "type == SoundGraphParameterType::Time")
    double timeValue = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Value",
                   ShowIf = "type == SoundGraphParameterType::String")
    String stringValue;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Value",
                   ShowIf = "type == SoundGraphParameterType::Clip")
    SoftObjectRef<SoundClip> clipValue;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Value",
                   ShowIf = "type == SoundGraphParameterType::WaveTableBank")
    SoftObjectRef<WaveTableBank> bankValue;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Values", MaxElements = 256,
                   ShowIf = "type == SoundGraphParameterType::FloatArray")
    Array<float> floatArray;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Values", MaxElements = 256,
                   ShowIf = "type == SoundGraphParameterType::IntArray")
    Array<int32> intArray;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Values", MaxElements = 256,
                   ShowIf = "type == SoundGraphParameterType::BoolArray")
    Array<bool> boolArray;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Values", MaxElements = 256,
                   Units = "Seconds", ShowIf = "type == SoundGraphParameterType::TimeArray")
    Array<double> timeArray;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Values", MaxElements = 256,
                   ShowIf = "type == SoundGraphParameterType::StringArray")
    Array<String> stringArray;
    // 에셋 참조는 한 컴포넌트의 모든 파라미터를 합쳐 32개까지 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Values", MaxElements = 32,
                   ShowIf = "type == SoundGraphParameterType::ClipArray")
    Array<SoftObjectRef<SoundClip>> clipArray;
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Values", MaxElements = 32,
                   ShowIf = "type == SoundGraphParameterType::WaveTableBankArray")
    Array<SoftObjectRef<WaveTableBank>> bankArray;
};

} // namespace rocks
