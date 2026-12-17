// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Reader and writer for [MS-NRBF] (.NET Remoting Binary Format, public Microsoft
// specification). The reader only builds a data tree – no types are instantiated.
// Hard limits on depth, object count and lengths protect against damaged files.

#include <zen/io/FileType.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace zen::io::nrbf {

/// Primitive types (PrimitiveTypeEnumeration).
enum class Primitive : std::uint8_t {
    Boolean = 1,
    Byte = 2,
    Char = 3,
    Decimal = 5,
    Double = 6,
    Int16 = 7,
    Int32 = 8,
    Int64 = 9,
    SByte = 10,
    Single = 11,
    TimeSpan = 12,
    DateTime = 13,
    UInt16 = 14,
    UInt32 = 15,
    UInt64 = 16,
    Null = 17,
    String = 18,
};

/// Kind of a member (BinaryTypeEnumeration).
enum class BinaryType : std::uint8_t {
    Primitive = 0,
    String = 1,
    Object = 2,
    SystemClass = 3,
    Class = 4,
    ObjectArray = 5,
    StringArray = 6,
    PrimitiveArray = 7,
};

struct Object;

/// Value of a member or array element.
struct Value {
    enum class Kind : std::uint8_t { Null, Bool, Int, UInt, Double, String, Reference, Inline };
    Kind kind = Kind::Null;
    bool boolean = false;
    std::int64_t integer = 0;
    std::uint64_t unsignedInteger = 0;
    double real = 0;
    std::string text;               ///< String (also Char/Decimal as text)
    std::int32_t reference = 0;     ///< Reference: object ID; String/Inline: own ID
    std::shared_ptr<Object> object; ///< Inline (value types, e.g. enums, structs)

    [[nodiscard]] bool isNull() const { return kind == Kind::Null; }
    [[nodiscard]] std::int64_t asInt() const;
    [[nodiscard]] bool asBool() const;
};

struct Object {
    std::int32_t id = 0;
    std::string className;   ///< empty for arrays
    std::int32_t libraryId = 0; ///< 0 = System
    std::vector<std::string> memberNames;
    std::vector<Value> members;
    bool isArray = false;
    std::vector<Value> elements;             ///< object and string arrays
    Primitive elementType = Primitive::Null; ///< for arrays of primitive elements
    std::vector<std::uint8_t> primitiveData; ///< their raw data (little endian)

    /// Member by name; nullptr if it does not exist.
    [[nodiscard]] const Value* member(std::string_view name) const;
};

/// Parsed data stream.
struct Stream {
    std::int32_t rootId = 0;
    std::map<std::int32_t, std::shared_ptr<Object>> objects;
    std::map<std::int32_t, std::string> libraries;
    std::map<std::int32_t, std::string> strings;
    std::vector<std::int32_t> objectOrder; ///< order in which objects appear in the stream
    std::size_t end = 0;                   ///< position after MessageEnd

    [[nodiscard]] const Object* object(std::int32_t id) const;
    /// Follows a reference or returns an inline object.
    [[nodiscard]] const Object* resolve(const Value* value) const;
    /// Text of a string value or of a reference to a string.
    [[nodiscard]] std::string string(const Value* value) const;
    [[nodiscard]] const Object* root() const { return object(rootId); }
};

/// Reads an NRBF stream starting at `offset`. Throws FormatError on damaged data.
[[nodiscard]] Stream read(ByteSpan data, std::size_t offset);

// --- Writer -------------------------------------------------------------------------------------

/// Description of a member for ClassWithMembersAndTypes.
struct MemberDef {
    std::string name;
    BinaryType type = BinaryType::Primitive;
    Primitive primitive = Primitive::Null; ///< for Primitive / PrimitiveArray
    std::string className;                 ///< for SystemClass / Class
    std::string library;                   ///< for Class: library of the member type
};

struct ClassDef {
    std::string name;
    std::string library; ///< empty = system class (mscorlib)
    std::vector<MemberDef> members;
};

/// Writes records in sequence. The caller decides the order (the object first, references
/// later), as BinaryFormatter does.
class Writer {
public:
    Writer();

    void header(std::int32_t rootId);
    /// Begins a class object; exactly as many member values as in `def` follow.
    /// On first occurrence the type information is written, afterwards only a reference.
    void beginClass(std::int32_t id, const ClassDef& def);
    void primitive(bool v);
    void primitive(std::int32_t v);
    void primitive(std::int64_t v);
    void primitive(std::uint8_t v);
    void string(std::int32_t id, std::string_view text);
    void reference(std::int32_t id);
    void null();
    void nullMultiple(std::int32_t count);
    void arraySingleObject(std::int32_t id, std::int32_t length);
    /// One-dimensional array of system class elements (BinaryArray, Single).
    void binaryArrayOfSystemClass(std::int32_t id, std::int32_t length, std::string_view elementClass);
    void messageEnd();

    [[nodiscard]] Bytes take() { return std::move(m_out); }
    /// First ID for BinaryLibrary records (they share the space with the object IDs).
    void setFirstLibraryId(std::int32_t id) { m_nextLibraryId = id; }

private:
    void u8(std::uint8_t v) { m_out.push_back(v); }
    void i32(std::int32_t v);
    void lps(std::string_view s);
    std::int32_t libraryId(const std::string& name);

    Bytes m_out;
    std::map<std::string, std::int32_t> m_libraries;
    std::map<std::string, std::int32_t> m_classIds; ///< class name → ID of the first definition
    std::int32_t m_nextLibraryId = 0x7fff0000;
};

} // namespace zen::io::nrbf
