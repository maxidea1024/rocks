using System.Buffers.Binary;
using System.Text;

namespace Rocks.Tooling.Checks;

/// <summary>
/// COFF object의 외부 심볼을 읽는다(일반 형식과 <c>/bigobj</c> 형식). 섹션의 내용은 읽지 않으므로 디버그 정보가 큰 object도 빠르다.
/// </summary>
public static class CoffSymbols
{
    /// <summary>심볼 하나를 받는다.</summary>
    /// <param name="name">심볼 이름의 byte. 호출이 끝나면 쓸 수 없다.</param>
    /// <param name="defined">이 object가 정의하면 참, 다른 object의 것을 쓰면 거짓.</param>
    public delegate void Visitor(ReadOnlySpan<byte> name, bool defined);

    private const int HeaderSize = 20;
    private const int BigHeaderSize = 56;
    private const int SymbolSize = 18;
    private const int BigSymbolSize = 20;
    private const int ShortNameSize = 8;
    private const byte ExternalClass = 2;
    private const ushort MachineX64 = 0x8664;
    private const ushort MachineArm64 = 0xAA64;

    /// <summary>외부 심볼마다 visit을 부른다. 공용(common) 심볼과 절대값 심볼은 건너뛴다.</summary>
    /// <param name="path">object 파일.</param>
    /// <param name="visit">심볼을 받을 함수.</param>
    /// <exception cref="InvalidDataException">COFF object가 아니거나(ThinLTO의 bitcode 등) 손상됐다.</exception>
    /// <exception cref="IOException">읽지 못했다.</exception>
    public static void Read(string path, Visitor visit)
    {
        using FileStream stream = new(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete, bufferSize: 1);
        Span<byte> header = stackalloc byte[BigHeaderSize];
        int read = stream.ReadAtLeast(header, header.Length, throwOnEndOfStream: false);
        if (read < HeaderSize)
        {
            throw Invalid(path);
        }

        bool big = BinaryPrimitives.ReadUInt16LittleEndian(header) == 0 && BinaryPrimitives.ReadUInt16LittleEndian(header[2..]) == 0xFFFF;
        if (big && read < BigHeaderSize)
        {
            throw Invalid(path);
        }

        ushort machine = BinaryPrimitives.ReadUInt16LittleEndian(big ? header[6..] : header);
        if (machine is not (MachineX64 or MachineArm64))
        {
            throw Invalid(path);
        }

        long table = BinaryPrimitives.ReadUInt32LittleEndian(big ? header[48..] : header[8..]);
        long count = BinaryPrimitives.ReadUInt32LittleEndian(big ? header[52..] : header[12..]);
        if (count == 0)
        {
            return;
        }

        int size = big ? BigSymbolSize : SymbolSize;
        long tail = stream.Length - table;
        long symbolBytes = count * size;
        if (table < HeaderSize || tail < symbolBytes + sizeof(uint) || tail > Array.MaxLength)
        {
            throw Invalid(path);
        }

        // 심볼 테이블 바로 뒤가 긴 이름의 문자열 테이블이고, 파일의 끝까지다.
        byte[] bytes = new byte[tail];
        stream.Position = table;
        stream.ReadExactly(bytes);
        ReadOnlySpan<byte> strings = bytes.AsSpan((int)symbolBytes);
        for (long index = 0; index < count; ++index)
        {
            ReadOnlySpan<byte> symbol = bytes.AsSpan((int)(index * size), size);
            index += symbol[size - 1];
            if (symbol[size - 2] != ExternalClass)
            {
                continue;
            }

            uint value = BinaryPrimitives.ReadUInt32LittleEndian(symbol[8..]);
            int section = big ? BinaryPrimitives.ReadInt32LittleEndian(symbol[12..]) : BinaryPrimitives.ReadInt16LittleEndian(symbol[12..]);
            // 섹션 0에 값이 있으면 공용 심볼의 크기다. 음수는 절대값과 디버그 심볼이다.
            if (section < 0 || (section == 0 && value != 0))
            {
                continue;
            }

            visit(Name(path, symbol[..ShortNameSize], strings), section > 0);
        }
    }

    private static ReadOnlySpan<byte> Name(string path, ReadOnlySpan<byte> field, ReadOnlySpan<byte> strings)
    {
        if (BinaryPrimitives.ReadUInt32LittleEndian(field) != 0)
        {
            int end = field.IndexOf((byte)0);
            return end < 0 ? field : field[..end];
        }

        uint offset = BinaryPrimitives.ReadUInt32LittleEndian(field[4..]);
        if (offset < sizeof(uint) || offset >= strings.Length)
        {
            throw Invalid(path);
        }

        ReadOnlySpan<byte> rest = strings[(int)offset..];
        int length = rest.IndexOf((byte)0);
        return length < 0 ? throw Invalid(path) : rest[..length];
    }

    private static InvalidDataException Invalid(string path) =>
        new(path + " is not a COFF object with a symbol table (only Windows Debug and Development objects can be read)");

    /// <summary>
    /// MSVC 이름 규칙의 심볼에서 멤버의 이름을 읽는다. 예: <c>?TryAdd@NetActorDependencies@net@rocks@@QEAA…</c>는 바깥이
    /// <c>rocks::net::NetActorDependencies</c>이고 이름이 <c>TryAdd</c>다. 생성자의 이름은 클래스 이름, 소멸자는 <c>~클래스</c>, 연산자는 모두
    /// <c>operator</c>다.
    /// </summary>
    /// <param name="symbol">심볼 이름.</param>
    /// <returns>네임스페이스에 있는 이름이 아니거나, 템플릿이나 함수 안의 이름이거나, 컴파일러가 만든 심볼이면 null이다.</returns>
    public static (string Scope, string Name)? Member(string symbol)
    {
        if (symbol.Length < 3 || symbol[0] != '?')
        {
            return null;
        }

        // 이름에 나온 조각은 차례로 0–9번이 되고, 뒤에서 그 번호로 다시 가리킨다.
        var seen = new List<string>();
        int at = 1;
        char special = '\0';
        string? name = null;
        if (symbol[1] == '?')
        {
            special = symbol[2];
            if (special is '_' or '$')
            {
                return null;
            }

            at = 3;
        }
        else
        {
            name = Piece(symbol, ref at, seen);
            if (name is null)
            {
                return null;
            }
        }

        var scopes = new List<string>();
        while (at < symbol.Length && symbol[at] != '@')
        {
            string? scope = Piece(symbol, ref at, seen);
            if (scope is null)
            {
                return null;
            }

            scopes.Add(scope);
        }

        if (at >= symbol.Length || scopes.Count == 0)
        {
            return null;
        }

        name ??= special switch
        {
            '0' => scopes[0],
            '1' => "~" + scopes[0],
            _ => "operator"
        };
        scopes.Reverse();
        return (string.Join("::", scopes), name);
    }

    // 이름 한 조각이다. 템플릿, 이름 없는 네임스페이스, 함수 안의 범위는 '?'로 시작하고 null이다.
    private static string? Piece(string symbol, ref int at, List<string> seen)
    {
        char first = symbol[at];
        if (char.IsAsciiDigit(first))
        {
            ++at;
            return first - '0' < seen.Count ? seen[first - '0'] : null;
        }

        int end = symbol.IndexOf('@', at);
        if (first == '?' || end <= at)
        {
            return null;
        }

        string piece = symbol[at..end];
        at = end + 1;
        seen.Add(piece);
        return piece;
    }

    /// <summary>심볼 이름의 64비트 해시(FNV-1a)다. 심볼 수천만 개를 문자열로 만들지 않고 견준다.</summary>
    internal static ulong Hash(ReadOnlySpan<byte> name)
    {
        ulong hash = 14695981039346656037;
        foreach (byte value in name)
        {
            hash = (hash ^ value) * 1099511628211;
        }

        return hash;
    }

    /// <summary>심볼 이름의 글자다.</summary>
    internal static string Text(ReadOnlySpan<byte> name) => Encoding.Latin1.GetString(name);
}
